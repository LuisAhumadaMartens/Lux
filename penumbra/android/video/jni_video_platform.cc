#include "penumbra/android/jni_video_platform.h"

#include <android/native_window.h>
#include <android/native_window_jni.h>
#include <jni.h>

#include <array>
#include <cstdint>
#include <ctime>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/android/codec_platform.h"
#include "penumbra/android/video_sink.h"

namespace penumbra::android {

struct JniVideoPlatform::Bindings {
  JavaVM* vm = nullptr;
  jclass codec = nullptr;
  jclass placeholder = nullptr;
  jclass vsync = nullptr;
  jclass surface = nullptr;
  jclass byte_array = nullptr;
  jmethodID codec_create = nullptr;
  jmethodID codec_start = nullptr;
  jmethodID codec_queue_input = nullptr;
  jmethodID codec_release_output = nullptr;
  jmethodID codec_set_surface = nullptr;
  jmethodID codec_flush = nullptr;
  jmethodID codec_release = nullptr;
  jmethodID codec_adaptive = nullptr;
  jmethodID codec_max_width = nullptr;
  jmethodID codec_max_height = nullptr;
  jmethodID placeholder_new = nullptr;
  jmethodID placeholder_surface = nullptr;
  jmethodID placeholder_release = nullptr;
  jmethodID vsync_new = nullptr;
  jmethodID vsync_start = nullptr;
  jmethodID vsync_stop = nullptr;
  jmethodID surface_release = nullptr;

  Bindings() = default;
  Bindings(const Bindings&) = delete;
  Bindings& operator=(const Bindings&) = delete;
  ~Bindings();
};

namespace {

constexpr jint kLocalReferences = 16;
constexpr jint kOk = 0;
constexpr jint kTransient = 1;
constexpr int64_t kNanosecondsPerSecond = 1'000'000'000;

struct ThreadAttachment {
  JavaVM* vm = nullptr;

  ThreadAttachment() = default;
  ThreadAttachment(const ThreadAttachment&) = delete;
  ThreadAttachment& operator=(const ThreadAttachment&) = delete;
  ~ThreadAttachment() {
    if (vm != nullptr) {
      vm->DetachCurrentThread();
    }
  }
};

JNIEnv* AttachedEnv(JavaVM* vm) {
  void* current = nullptr;
  if (vm->GetEnv(&current, JNI_VERSION_1_6) == JNI_OK) {
    return static_cast<JNIEnv*>(current);
  }
  thread_local ThreadAttachment attachment;
  JNIEnv* env = nullptr;
  if (vm->AttachCurrentThreadAsDaemon(&env, nullptr) != JNI_OK) {
    return nullptr;
  }
  attachment.vm = vm;
  return env;
}

class LocalFrame {
 public:
  explicit LocalFrame(JavaVM* vm) : env_(AttachedEnv(vm)) {
    if (env_ != nullptr && env_->PushLocalFrame(kLocalReferences) != JNI_OK) {
      env_->ExceptionClear();
      env_ = nullptr;
    }
  }
  LocalFrame(const LocalFrame&) = delete;
  LocalFrame& operator=(const LocalFrame&) = delete;
  ~LocalFrame() {
    if (env_ != nullptr) {
      env_->PopLocalFrame(nullptr);
    }
  }

  [[nodiscard]] JNIEnv* env() const { return env_; }

 private:
  JNIEnv* env_;
};

absl::Status Detached() {
  return absl::InternalError("cannot attach the thread to the Java VM");
}

bool Threw(JNIEnv* env) {
  if (env->ExceptionCheck() == JNI_FALSE) {
    return false;
  }
  env->ExceptionDescribe();
  env->ExceptionClear();
  return true;
}

absl::Status CodecStatus(JNIEnv* env, jint result, std::string_view call) {
  if (!Threw(env) && result == kOk) {
    return absl::OkStatus();
  }
  const std::string text = "MediaCodec " + std::string(call) + " failed";
  return result == kTransient ? absl::UnavailableError(text)
                              : absl::InternalError(text);
}

struct ListenerBox {
  std::weak_ptr<CodecListener> listener;
};

std::shared_ptr<CodecListener> ListenerOf(jlong handle) {
  return reinterpret_cast<ListenerBox*>(static_cast<uintptr_t>(handle))
      ->listener.lock();
}

jlong HandleOf(const void* pointer) {
  return static_cast<jlong>(reinterpret_cast<uintptr_t>(pointer));
}

void OnInput(JNIEnv*, jobject, jlong handle, jlong epoch, jint index) {
  if (const auto listener = ListenerOf(handle)) {
    listener->OnInputAvailable(static_cast<uint64_t>(epoch), index);
  }
}

void OnOutput(JNIEnv*, jobject, jlong handle, jlong epoch, jint index,
              jlong presentation_us, jboolean has_picture,
              jboolean end_of_stream) {
  if (const auto listener = ListenerOf(handle)) {
    listener->OnOutputAvailable(
        static_cast<uint64_t>(epoch),
        CodecOutput{.index = index,
                    .presentation_us = presentation_us,
                    .has_picture = has_picture == JNI_TRUE,
                    .end_of_stream = end_of_stream == JNI_TRUE});
  }
}

void OnSize(JNIEnv*, jobject, jlong handle, jint width, jint height) {
  if (const auto listener = ListenerOf(handle)) {
    listener->OnOutputSize(width, height);
  }
}

void OnError(JNIEnv*, jobject, jlong handle, jboolean transient) {
  if (const auto listener = ListenerOf(handle)) {
    listener->OnCodecError(absl::InternalError("MediaCodec reported an error"),
                           transient == JNI_TRUE);
  }
}

class JniSurface final : public VideoSurface {
 public:
  JniSurface(std::shared_ptr<const JniVideoPlatform::Bindings> bindings,
             jobject surface, jobject placeholder, ANativeWindow* window)
      : bindings_(std::move(bindings)),
        surface_(surface),
        placeholder_(placeholder),
        window_(window) {}
  JniSurface(const JniSurface&) = delete;
  JniSurface& operator=(const JniSurface&) = delete;
  ~JniSurface() override {
    const LocalFrame frame(bindings_->vm);
    if (JNIEnv* env = frame.env(); env != nullptr) {
      if (placeholder_ != nullptr) {
        env->CallVoidMethod(placeholder_, bindings_->placeholder_release);
        env->DeleteGlobalRef(placeholder_);
      } else {
        env->CallVoidMethod(surface_, bindings_->surface_release);
      }
      (void)Threw(env);
      env->DeleteGlobalRef(surface_);
    }
    if (window_ != nullptr) {
      ANativeWindow_release(window_);
    }
  }

  [[nodiscard]] jobject object() const { return surface_; }

 private:
  const std::shared_ptr<const JniVideoPlatform::Bindings> bindings_;
  const jobject surface_;
  const jobject placeholder_;
  ANativeWindow* const window_;
};

jobject SurfaceObject(const VideoSurface& surface) {
  return static_cast<const JniSurface&>(surface).object();
}

class JniVideoCodec final : public VideoCodec {
 public:
  JniVideoCodec(std::shared_ptr<const JniVideoPlatform::Bindings> bindings,
                jobject codec, std::unique_ptr<ListenerBox> listener,
                CodecLimits limits)
      : bindings_(std::move(bindings)),
        codec_(codec),
        listener_(std::move(listener)),
        limits_(limits) {}
  JniVideoCodec(const JniVideoCodec&) = delete;
  JniVideoCodec& operator=(const JniVideoCodec&) = delete;
  ~JniVideoCodec() override {
    const LocalFrame frame(bindings_->vm);
    if (JNIEnv* env = frame.env(); env != nullptr) {
      env->CallVoidMethod(codec_, bindings_->codec_release);
      (void)Threw(env);
      env->DeleteGlobalRef(codec_);
    }
  }

  [[nodiscard]] CodecLimits Limits() const override { return limits_; }

  absl::Status Start() override {
    return Call("start", [this](JNIEnv* env) {
      return env->CallIntMethod(codec_, bindings_->codec_start);
    });
  }

  absl::Status QueueInput(int32_t index, std::span<const uint8_t> data,
                          int64_t presentation_us,
                          bool end_of_stream) override {
    return Call("queueInputBuffer", [&](JNIEnv* env) {
      jobject buffer = nullptr;
      if (!data.empty()) {
        buffer = env->NewDirectByteBuffer(const_cast<uint8_t*>(data.data()),
                                          static_cast<jlong>(data.size()));
      }
      return env->CallIntMethod(
          codec_, bindings_->codec_queue_input, static_cast<jint>(index),
          buffer, static_cast<jlong>(presentation_us),
          static_cast<jboolean>(end_of_stream ? JNI_TRUE : JNI_FALSE));
    });
  }

  absl::Status ReleaseOutput(int32_t index,
                             std::optional<int64_t> render_time_ns) override {
    return Call("releaseOutputBuffer", [&](JNIEnv* env) {
      return env->CallIntMethod(
          codec_, bindings_->codec_release_output, static_cast<jint>(index),
          static_cast<jlong>(render_time_ns.value_or(-1)));
    });
  }

  absl::Status SetSurface(const VideoSurface& surface) override {
    return Call("setOutputSurface", [&](JNIEnv* env) {
      return env->CallIntMethod(codec_, bindings_->codec_set_surface,
                                SurfaceObject(surface));
    });
  }

  absl::Status Flush(uint64_t epoch) override {
    return Call("flush", [&](JNIEnv* env) {
      return env->CallIntMethod(codec_, bindings_->codec_flush,
                                static_cast<jlong>(epoch));
    });
  }

 private:
  template <typename Invoke>
  absl::Status Call(std::string_view name, const Invoke& invoke) {
    const LocalFrame frame(bindings_->vm);
    JNIEnv* env = frame.env();
    if (env == nullptr) {
      return Detached();
    }
    const jint result = invoke(env);
    return CodecStatus(env, result, name);
  }

  const std::shared_ptr<const JniVideoPlatform::Bindings> bindings_;
  const jobject codec_;
  const std::unique_ptr<ListenerBox> listener_;
  const CodecLimits limits_;
};

class JniVsyncSource final : public VsyncSource {
 public:
  explicit JniVsyncSource(
      std::shared_ptr<const JniVideoPlatform::Bindings> bindings)
      : bindings_(std::move(bindings)) {}
  JniVsyncSource(const JniVsyncSource&) = delete;
  JniVsyncSource& operator=(const JniVsyncSource&) = delete;
  ~JniVsyncSource() override { JniVsyncSource::Stop(); }

  absl::Status Start(Callback callback) override {
    const LocalFrame frame(bindings_->vm);
    JNIEnv* env = frame.env();
    if (env == nullptr) {
      return Detached();
    }
    if (vsync_ != nullptr) {
      return absl::FailedPreconditionError("vsync already runs");
    }
    callback_ = std::move(callback);
    jobject created =
        env->NewObject(bindings_->vsync, bindings_->vsync_new, HandleOf(this));
    if (Threw(env) || created == nullptr) {
      return absl::InternalError("cannot create the vsync listener");
    }
    vsync_ = env->NewGlobalRef(created);
    env->CallVoidMethod(vsync_, bindings_->vsync_start);
    if (Threw(env)) {
      Stop();
      return absl::InternalError("cannot start the vsync listener");
    }
    return absl::OkStatus();
  }

  void Stop() override {
    if (vsync_ == nullptr) {
      return;
    }
    const LocalFrame frame(bindings_->vm);
    if (JNIEnv* env = frame.env(); env != nullptr) {
      env->CallVoidMethod(vsync_, bindings_->vsync_stop);
      (void)Threw(env);
      env->DeleteGlobalRef(vsync_);
      vsync_ = nullptr;
    }
  }

  [[nodiscard]] int64_t NowNanoseconds() const override {
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC, &now);
    return static_cast<int64_t>(now.tv_sec) * kNanosecondsPerSecond +
           now.tv_nsec;
  }

  void Signal(int64_t frame_time_ns) { callback_(frame_time_ns); }

 private:
  const std::shared_ptr<const JniVideoPlatform::Bindings> bindings_;
  Callback callback_;
  jobject vsync_ = nullptr;
};

void OnVsync(JNIEnv*, jobject, jlong handle, jlong frame_time_ns) {
  reinterpret_cast<JniVsyncSource*>(static_cast<uintptr_t>(handle))
      ->Signal(frame_time_ns);
}

jclass GlobalClass(JNIEnv* env, const char* name) {
  jclass local = env->FindClass(name);
  if (Threw(env) || local == nullptr) {
    return nullptr;
  }
  auto* global = static_cast<jclass>(env->NewGlobalRef(local));
  env->DeleteLocalRef(local);
  return global;
}

JNINativeMethod Native(const char* name, const char* signature,
                       void* function) {
  return {.name = name, .signature = signature, .fnPtr = function};
}

bool Register(JNIEnv* env, const JniVideoPlatform::Bindings& bindings) {
  const std::array codec_natives{
      Native("nativeOnInput", "(JJI)V", reinterpret_cast<void*>(&OnInput)),
      Native("nativeOnOutput", "(JJIJZZ)V", reinterpret_cast<void*>(&OnOutput)),
      Native("nativeOnSize", "(JII)V", reinterpret_cast<void*>(&OnSize)),
      Native("nativeOnError", "(JZ)V", reinterpret_cast<void*>(&OnError))};
  const std::array vsync_natives{
      Native("nativeOnVsync", "(JJ)V", reinterpret_cast<void*>(&OnVsync))};
  const bool registered =
      env->RegisterNatives(bindings.codec, codec_natives.data(),
                           static_cast<jint>(codec_natives.size())) == JNI_OK &&
      env->RegisterNatives(bindings.vsync, vsync_natives.data(),
                           static_cast<jint>(vsync_natives.size())) == JNI_OK;
  return !Threw(env) && registered;
}

bool Resolve(JNIEnv* env, JniVideoPlatform::Bindings& bindings) {
  bindings.codec = GlobalClass(env, "cat/lux/port/LuxVideoCodec");
  bindings.placeholder = GlobalClass(env, "cat/lux/port/LuxPlaceholderSurface");
  bindings.vsync = GlobalClass(env, "cat/lux/port/LuxVsync");
  bindings.surface = GlobalClass(env, "android/view/Surface");
  bindings.byte_array = GlobalClass(env, "[B");
  if (bindings.codec == nullptr || bindings.placeholder == nullptr ||
      bindings.vsync == nullptr || bindings.surface == nullptr ||
      bindings.byte_array == nullptr) {
    return false;
  }
  const auto method = [env](jclass type, const char* name,
                            const char* signature) -> jmethodID {
    jmethodID id = env->GetMethodID(type, name, signature);
    return Threw(env) ? nullptr : id;
  };
  bindings.codec_create = env->GetStaticMethodID(
      bindings.codec, "create",
      "(Ljava/lang/String;Ljava/lang/String;II[[BLandroid/view/Surface;J)"
      "Lcat/lux/port/LuxVideoCodec;");
  if (Threw(env)) {
    return false;
  }
  bindings.codec_start = method(bindings.codec, "start", "()I");
  bindings.codec_queue_input =
      method(bindings.codec, "queueInput", "(ILjava/nio/ByteBuffer;JZ)I");
  bindings.codec_release_output =
      method(bindings.codec, "releaseOutput", "(IJ)I");
  bindings.codec_set_surface =
      method(bindings.codec, "setSurface", "(Landroid/view/Surface;)I");
  bindings.codec_flush = method(bindings.codec, "flush", "(J)I");
  bindings.codec_release = method(bindings.codec, "release", "()V");
  bindings.codec_adaptive = method(bindings.codec, "getAdaptive", "()Z");
  bindings.codec_max_width = method(bindings.codec, "getMaxWidth", "()I");
  bindings.codec_max_height = method(bindings.codec, "getMaxHeight", "()I");
  bindings.placeholder_new = method(bindings.placeholder, "<init>", "()V");
  bindings.placeholder_surface =
      method(bindings.placeholder, "getSurface", "()Landroid/view/Surface;");
  bindings.placeholder_release = method(bindings.placeholder, "release", "()V");
  bindings.vsync_new = method(bindings.vsync, "<init>", "(J)V");
  bindings.vsync_start = method(bindings.vsync, "start", "()V");
  bindings.vsync_stop = method(bindings.vsync, "stop", "()V");
  bindings.surface_release = method(bindings.surface, "release", "()V");
  for (jmethodID id :
       {bindings.codec_create, bindings.codec_start, bindings.codec_queue_input,
        bindings.codec_release_output, bindings.codec_set_surface,
        bindings.codec_flush, bindings.codec_release, bindings.codec_adaptive,
        bindings.codec_max_width, bindings.codec_max_height,
        bindings.placeholder_new, bindings.placeholder_surface,
        bindings.placeholder_release, bindings.vsync_new, bindings.vsync_start,
        bindings.vsync_stop, bindings.surface_release}) {
    if (id == nullptr) {
      return false;
    }
  }
  return Register(env, bindings);
}

jobjectArray ToArrays(JNIEnv* env, jclass byte_array,
                      const std::vector<std::vector<uint8_t>>& data) {
  jobjectArray arrays =
      env->NewObjectArray(static_cast<jsize>(data.size()), byte_array, nullptr);
  if (arrays == nullptr) {
    return nullptr;
  }
  for (size_t index = 0; index < data.size(); ++index) {
    const auto size = static_cast<jsize>(data[index].size());
    jbyteArray bytes = env->NewByteArray(size);
    if (bytes == nullptr) {
      return nullptr;
    }
    env->SetByteArrayRegion(bytes, 0, size,
                            reinterpret_cast<const jbyte*>(data[index].data()));
    env->SetObjectArrayElement(arrays, static_cast<jsize>(index), bytes);
    env->DeleteLocalRef(bytes);
  }
  return arrays;
}

}

JniVideoPlatform::Bindings::~Bindings() {
  if (vm == nullptr) {
    return;
  }
  const LocalFrame frame(vm);
  if (JNIEnv* env = frame.env(); env != nullptr) {
    for (jclass type : {codec, placeholder, vsync, surface, byte_array}) {
      if (type != nullptr) {
        env->DeleteGlobalRef(type);
      }
    }
  }
}

absl::StatusOr<std::shared_ptr<JniVideoPlatform>> JniVideoPlatform::Create(
    JNIEnv* env) {
  auto bindings = std::make_shared<Bindings>();
  if (env->GetJavaVM(&bindings->vm) != JNI_OK || !Resolve(env, *bindings)) {
    return absl::UnavailableError(
        "the Android video classes are not available");
  }
  return std::shared_ptr<JniVideoPlatform>(
      new JniVideoPlatform(std::move(bindings)));
}

JniVideoPlatform::JniVideoPlatform(std::shared_ptr<const Bindings> bindings)
    : bindings_(std::move(bindings)) {}

absl::StatusOr<std::unique_ptr<VideoCodec>> JniVideoPlatform::CreateCodec(
    const CodecSetup& setup, const VideoSurface& surface,
    std::weak_ptr<CodecListener> listener) {
  const LocalFrame frame(bindings_->vm);
  JNIEnv* env = frame.env();
  if (env == nullptr) {
    return Detached();
  }
  auto box = std::make_unique<ListenerBox>(ListenerBox{std::move(listener)});
  jstring name = env->NewStringUTF(setup.decoder_name.c_str());
  jstring mime = env->NewStringUTF(setup.mime.c_str());
  jobjectArray data =
      ToArrays(env, bindings_->byte_array, setup.codec_specific_data);
  if (Threw(env) || name == nullptr || mime == nullptr || data == nullptr) {
    return absl::ResourceExhaustedError("cannot describe the codec to Java");
  }
  jobject created = env->CallStaticObjectMethod(
      bindings_->codec, bindings_->codec_create, name, mime,
      static_cast<jint>(setup.width), static_cast<jint>(setup.height), data,
      SurfaceObject(surface), HandleOf(box.get()));
  if (Threw(env) || created == nullptr) {
    return absl::InternalError("cannot configure " + setup.decoder_name);
  }
  const CodecLimits limits{
      .adaptive = env->CallBooleanMethod(created, bindings_->codec_adaptive) ==
                  JNI_TRUE,
      .max_width = env->CallIntMethod(created, bindings_->codec_max_width),
      .max_height = env->CallIntMethod(created, bindings_->codec_max_height)};
  return std::make_unique<JniVideoCodec>(bindings_, env->NewGlobalRef(created),
                                         std::move(box), limits);
}

absl::StatusOr<std::shared_ptr<const VideoSurface>>
JniVideoPlatform::WindowSurface(void* native_window) {
  const LocalFrame frame(bindings_->vm);
  JNIEnv* env = frame.env();
  if (env == nullptr) {
    return Detached();
  }
  auto* window = static_cast<ANativeWindow*>(native_window);
  ANativeWindow_acquire(window);
  jobject surface = ANativeWindow_toSurface(env, window);
  if (Threw(env) || surface == nullptr) {
    ANativeWindow_release(window);
    return absl::InternalError("cannot wrap the native window");
  }
  return std::make_shared<const JniSurface>(
      bindings_, env->NewGlobalRef(surface), nullptr, window);
}

absl::StatusOr<std::shared_ptr<const VideoSurface>>
JniVideoPlatform::PlaceholderSurface() {
  const LocalFrame frame(bindings_->vm);
  JNIEnv* env = frame.env();
  if (env == nullptr) {
    return Detached();
  }
  jobject holder =
      env->NewObject(bindings_->placeholder, bindings_->placeholder_new);
  if (Threw(env) || holder == nullptr) {
    return absl::InternalError("cannot create a placeholder surface");
  }
  jobject surface =
      env->CallObjectMethod(holder, bindings_->placeholder_surface);
  if (Threw(env) || surface == nullptr) {
    return absl::InternalError("the placeholder has no surface");
  }
  return std::make_shared<const JniSurface>(bindings_,
                                            env->NewGlobalRef(surface),
                                            env->NewGlobalRef(holder), nullptr);
}

absl::StatusOr<std::unique_ptr<VsyncSource>>
JniVideoPlatform::CreateVsyncSource() {
  return std::make_unique<JniVsyncSource>(bindings_);
}

}
