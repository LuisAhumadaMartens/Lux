#include "penumbra/android/jni_http_stack.h"

#include <jni.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/time/time.h"
#include "penumbra/android/android_http_transport.h"
#include "penumbra/android/http_stack.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/shared_bytes.h"

namespace penumbra::android {
namespace {

constexpr jint kJniVersion = JNI_VERSION_1_6;
constexpr const char* kBridgeClass = "cat/lux/penumbra/net/HttpBridge";
constexpr const char* kEventsClass = "cat/lux/penumbra/net/HttpEvents";
constexpr const char* kExchangeClass = "cat/lux/penumbra/net/HttpExchange";

class Registry {
 public:
  static Registry& Instance() {
    static auto* const registry = new Registry();
    return *registry;
  }

  jlong Add(std::shared_ptr<StackExchangeEvents> events) {
    const std::scoped_lock lock(mutex_);
    const jlong id = ++next_;
    events_.emplace(id, std::move(events));
    return id;
  }

  std::shared_ptr<StackExchangeEvents> Find(jlong id) {
    const std::scoped_lock lock(mutex_);
    const auto found = events_.find(id);
    return found == events_.end() ? nullptr : found->second;
  }

  void Remove(jlong id) {
    std::shared_ptr<StackExchangeEvents> released;
    const std::scoped_lock lock(mutex_);
    if (const auto found = events_.find(id); found != events_.end()) {
      released = std::move(found->second);
      events_.erase(found);
    }
  }

 private:
  std::mutex mutex_;
  std::unordered_map<jlong, std::shared_ptr<StackExchangeEvents>> events_;
  jlong next_ = 0;
};

class ScopedEnv {
 public:
  explicit ScopedEnv(JavaVM* vm) : vm_(vm) {
    void* env = nullptr;
    if (vm_->GetEnv(&env, kJniVersion) == JNI_OK) {
      env_ = static_cast<JNIEnv*>(env);
    } else if (vm_->AttachCurrentThread(&env_, nullptr) == JNI_OK) {
      attached_ = true;
    } else {
      env_ = nullptr;
    }
  }
  ScopedEnv(const ScopedEnv&) = delete;
  ScopedEnv& operator=(const ScopedEnv&) = delete;
  ~ScopedEnv() {
    if (attached_) {
      vm_->DetachCurrentThread();
    }
  }

  [[nodiscard]] JNIEnv* get() const { return env_; }

 private:
  JavaVM* vm_;
  JNIEnv* env_ = nullptr;
  bool attached_ = false;
};

class LocalFrame {
 public:
  LocalFrame(JNIEnv* env, jint capacity)
      : env_(env), pushed_(env->PushLocalFrame(capacity) == JNI_OK) {}
  LocalFrame(const LocalFrame&) = delete;
  LocalFrame& operator=(const LocalFrame&) = delete;
  ~LocalFrame() {
    if (pushed_) {
      env_->PopLocalFrame(nullptr);
    }
  }

  [[nodiscard]] bool ok() const { return pushed_; }

 private:
  JNIEnv* env_;
  bool pushed_;
};

bool ClearException(JNIEnv* env) {
  if (env->ExceptionCheck() == JNI_FALSE) {
    return false;
  }
  env->ExceptionDescribe();
  env->ExceptionClear();
  return true;
}

jbyteArray ToBytes(JNIEnv* env, std::string_view text) {
  const auto size = static_cast<jsize>(text.size());
  const jbyteArray array = env->NewByteArray(size);
  if (array != nullptr && size > 0) {
    env->SetByteArrayRegion(array, 0, size,
                            reinterpret_cast<const jbyte*>(text.data()));
  }
  return array;
}

std::string ToString(JNIEnv* env, jbyteArray array) {
  if (array == nullptr) {
    return {};
  }
  const jsize size = env->GetArrayLength(array);
  std::string text(static_cast<size_t>(size), '\0');
  if (size > 0) {
    env->GetByteArrayRegion(array, 0, size,
                            reinterpret_cast<jbyte*>(text.data()));
  }
  return text;
}

void OnResponse(JNIEnv* env, jclass, jlong id, jint status, jbyteArray protocol,
                jobjectArray headers, jbyteArray redirect_url) {
  const auto events = Registry::Instance().Find(id);
  if (events == nullptr) {
    return;
  }
  StackResponse response;
  response.status = status;
  response.protocol = ProtocolFromName(ToString(env, protocol));
  response.redirect_url = ToString(env, redirect_url);
  const jsize count = env->GetArrayLength(headers);
  for (jsize i = 0; i + 1 < count; i += 2) {
    const auto name =
        static_cast<jbyteArray>(env->GetObjectArrayElement(headers, i));
    const auto value =
        static_cast<jbyteArray>(env->GetObjectArrayElement(headers, i + 1));
    response.headers.push_back(
        {.name = ToString(env, name), .value = ToString(env, value)});
    env->DeleteLocalRef(name);
    env->DeleteLocalRef(value);
  }
  events->OnResponse(std::move(response));
}

void OnArray(JNIEnv* env, jclass, jlong id, jbyteArray data, jint length) {
  const auto events = Registry::Instance().Find(id);
  if (events == nullptr || length <= 0) {
    return;
  }
  std::vector<uint8_t> bytes(static_cast<size_t>(length));
  env->GetByteArrayRegion(data, 0, length,
                          reinterpret_cast<jbyte*>(bytes.data()));
  if (!ClearException(env)) {
    events->OnData(SharedBytes::Adopt(std::move(bytes)));
  }
}

void OnBuffer(JNIEnv* env, jclass, jlong id, jobject buffer, jint length) {
  const auto events = Registry::Instance().Find(id);
  if (events == nullptr || length <= 0) {
    return;
  }
  const auto* data =
      static_cast<const uint8_t*>(env->GetDirectBufferAddress(buffer));
  if (data == nullptr) {
    events->OnFailed(StackFailure::kOther, "the read buffer is not direct");
    return;
  }
  events->OnData(SharedBytes::Copy({data, static_cast<size_t>(length)}));
}

void OnFinished(JNIEnv*, jclass, jlong id) {
  if (const auto events = Registry::Instance().Find(id)) {
    events->OnFinished();
  }
}

void OnFailed(JNIEnv* env, jclass, jlong id, jint failure, jbyteArray detail) {
  if (const auto events = Registry::Instance().Find(id)) {
    events->OnFailed(static_cast<StackFailure>(failure), ToString(env, detail));
  }
}

struct Bindings {
  JavaVM* vm = nullptr;
  jobject bridge = nullptr;
  jmethodID cleartext = nullptr;
  jmethodID open = nullptr;
  jmethodID close = nullptr;
  jmethodID cancel = nullptr;
  jmethodID pause = nullptr;
  jmethodID resume = nullptr;
  jclass byte_array = nullptr;

  Bindings() = default;
  Bindings(const Bindings&) = delete;
  Bindings& operator=(const Bindings&) = delete;
  ~Bindings() {
    if (vm == nullptr) {
      return;
    }
    const ScopedEnv scoped(vm);
    JNIEnv* const env = scoped.get();
    if (env == nullptr) {
      return;
    }
    if (bridge != nullptr) {
      env->CallVoidMethod(bridge, close);
      ClearException(env);
      env->DeleteGlobalRef(bridge);
    }
    if (byte_array != nullptr) {
      env->DeleteGlobalRef(byte_array);
    }
  }
};

class JniExchange final : public StackExchange {
 public:
  JniExchange(std::shared_ptr<const Bindings> bindings, jobject exchange,
              jlong id)
      : bindings_(std::move(bindings)), exchange_(exchange), id_(id) {}
  JniExchange(const JniExchange&) = delete;
  JniExchange& operator=(const JniExchange&) = delete;
  ~JniExchange() override {
    Registry::Instance().Remove(id_);
    const ScopedEnv scoped(bindings_->vm);
    if (scoped.get() != nullptr) {
      scoped.get()->DeleteGlobalRef(exchange_);
    }
  }

  void Cancel() override { Call(bindings_->cancel); }
  void Pause() override { Call(bindings_->pause); }
  void Resume() override { Call(bindings_->resume); }

 private:
  void Call(jmethodID method) {
    const ScopedEnv scoped(bindings_->vm);
    JNIEnv* const env = scoped.get();
    if (env != nullptr) {
      env->CallVoidMethod(exchange_, method);
      ClearException(env);
    }
  }

  std::shared_ptr<const Bindings> bindings_;
  jobject exchange_;
  jlong id_;
};

jint PriorityOf(RequestPriority priority) {
  switch (priority) {
    case RequestPriority::kLow:
      return 0;
    case RequestPriority::kNormal:
      return 1;
    case RequestPriority::kHigh:
      return 2;
  }
  return 1;
}

const char* MethodName(HttpMethod method) {
  switch (method) {
    case HttpMethod::kGet:
      return "GET";
    case HttpMethod::kHead:
      return "HEAD";
    case HttpMethod::kPost:
      return "POST";
  }
  return "GET";
}

class JniHttpStack final : public HttpStack {
 public:
  explicit JniHttpStack(std::shared_ptr<const Bindings> bindings)
      : bindings_(std::move(bindings)) {}

  bool CleartextPermitted(std::string_view host) override {
    const ScopedEnv scoped(bindings_->vm);
    JNIEnv* const env = scoped.get();
    if (env == nullptr) {
      return false;
    }
    const LocalFrame frame(env, 4);
    if (!frame.ok()) {
      ClearException(env);
      return false;
    }
    const jbyteArray name = ToBytes(env, host);
    if (ClearException(env)) {
      return false;
    }
    const jboolean permitted =
        env->CallBooleanMethod(bindings_->bridge, bindings_->cleartext, name);
    return !ClearException(env) && permitted == JNI_TRUE;
  }

  absl::StatusOr<std::unique_ptr<StackExchange>> Open(
      StackRequest request,
      std::shared_ptr<StackExchangeEvents> events) override {
    const ScopedEnv scoped(bindings_->vm);
    JNIEnv* const env = scoped.get();
    if (env == nullptr) {
      return absl::InternalError("cannot attach to the Java VM");
    }
    const auto count = static_cast<jsize>(request.headers.size() * 2);
    const LocalFrame frame(env, count + 8);
    if (!frame.ok()) {
      ClearException(env);
      return absl::ResourceExhaustedError("no room for JNI references");
    }
    const jbyteArray url = ToBytes(env, request.url);
    const jbyteArray method = ToBytes(env, MethodName(request.method));
    const jobjectArray headers =
        env->NewObjectArray(count, bindings_->byte_array, nullptr);
    if (ClearException(env) || headers == nullptr) {
      return absl::ResourceExhaustedError("cannot copy the request");
    }
    jsize index = 0;
    for (const HttpHeader& header : request.headers) {
      env->SetObjectArrayElement(headers, index++, ToBytes(env, header.name));
      env->SetObjectArrayElement(headers, index++, ToBytes(env, header.value));
    }
    jbyteArray body = nullptr;
    if (request.method == HttpMethod::kPost) {
      const auto span = request.body.span();
      body = ToBytes(env,
                     {reinterpret_cast<const char*>(span.data()), span.size()});
    }
    if (ClearException(env)) {
      return absl::ResourceExhaustedError("cannot copy the request");
    }
    const auto timeout = static_cast<jint>(std::clamp<int64_t>(
        absl::ToInt64Milliseconds(request.connect_timeout), 1, INT32_MAX));
    const jlong id = Registry::Instance().Add(std::move(events));
    const jobject exchange = env->CallObjectMethod(
        bindings_->bridge, bindings_->open, id, url, method, headers, body,
        timeout, PriorityOf(request.priority),
        static_cast<jboolean>(request.paused));
    if (ClearException(env) || exchange == nullptr) {
      Registry::Instance().Remove(id);
      return absl::UnavailableError(
          "the Android HTTP stack could not start the request");
    }
    const jobject global = env->NewGlobalRef(exchange);
    if (global == nullptr) {
      env->CallVoidMethod(exchange, bindings_->cancel);
      ClearException(env);
      Registry::Instance().Remove(id);
      return absl::ResourceExhaustedError("no room for a global reference");
    }
    return std::make_unique<JniExchange>(bindings_, global, id);
  }

 private:
  std::shared_ptr<const Bindings> bindings_;
};

absl::Status Missing(JNIEnv* env, std::string_view what) {
  ClearException(env);
  return absl::FailedPreconditionError(
      absl::StrCat("the Android HTTP classes are incomplete: ", what));
}

template <typename Function>
JNINativeMethod Native(const char* name, const char* signature,
                       Function* function) {
  return {const_cast<char*>(name), const_cast<char*>(signature),
          reinterpret_cast<void*>(function)};
}

}

absl::StatusOr<std::shared_ptr<HttpStack>> CreateJniHttpStack(
    JNIEnv* env, jobject context, HttpStackKind kind) {
  if (env == nullptr || context == nullptr) {
    return absl::InvalidArgumentError("an Android context is required");
  }
  const LocalFrame frame(env, 16);
  if (!frame.ok()) {
    return Missing(env, "local references");
  }
  auto bindings = std::make_shared<Bindings>();
  if (env->GetJavaVM(&bindings->vm) != JNI_OK) {
    return Missing(env, "the Java VM");
  }
  const jclass events = env->FindClass(kEventsClass);
  if (events == nullptr) {
    return Missing(env, kEventsClass);
  }
  const std::array natives = {
      Native("onResponse", "(JI[B[[B[B)V", &OnResponse),
      Native("onArray", "(J[BI)V", &OnArray),
      Native("onBuffer", "(JLjava/nio/ByteBuffer;I)V", &OnBuffer),
      Native("onFinished", "(J)V", &OnFinished),
      Native("onFailed", "(JI[B)V", &OnFailed)};
  if (env->RegisterNatives(events, natives.data(),
                           static_cast<jint>(natives.size())) != JNI_OK) {
    return Missing(env, "the native callbacks");
  }
  const jclass exchange = env->FindClass(kExchangeClass);
  if (exchange == nullptr) {
    return Missing(env, kExchangeClass);
  }
  bindings->cancel = env->GetMethodID(exchange, "cancel", "()V");
  bindings->pause = env->GetMethodID(exchange, "pause", "()V");
  bindings->resume = env->GetMethodID(exchange, "resume", "()V");
  if (env->ExceptionCheck() == JNI_TRUE) {
    return Missing(env, "the exchange methods");
  }
  const jclass bridge = env->FindClass(kBridgeClass);
  if (bridge == nullptr) {
    return Missing(env, kBridgeClass);
  }
  const jmethodID constructor =
      env->GetMethodID(bridge, "<init>", "(Landroid/content/Context;I)V");
  if (constructor == nullptr) {
    return Missing(env, "the bridge constructor");
  }
  bindings->cleartext = env->GetMethodID(bridge, "cleartextPermitted", "([B)Z");
  if (bindings->cleartext == nullptr) {
    return Missing(env, "cleartextPermitted");
  }
  bindings->open = env->GetMethodID(
      bridge, "open", "(J[B[B[[B[BIIZ)Lcat/lux/penumbra/net/HttpExchange;");
  if (bindings->open == nullptr) {
    return Missing(env, "open");
  }
  bindings->close = env->GetMethodID(bridge, "close", "()V");
  if (bindings->close == nullptr) {
    return Missing(env, "close");
  }
  const jclass byte_array = env->FindClass("[B");
  if (byte_array == nullptr) {
    return Missing(env, "byte arrays");
  }
  bindings->byte_array = static_cast<jclass>(env->NewGlobalRef(byte_array));
  const jobject instance =
      env->NewObject(bridge, constructor, context, static_cast<jint>(kind));
  if (env->ExceptionCheck() == JNI_TRUE || instance == nullptr) {
    ClearException(env);
    return absl::UnavailableError(
        "the requested Android HTTP stack is not available on this device");
  }
  bindings->bridge = env->NewGlobalRef(instance);
  if (bindings->bridge == nullptr || bindings->byte_array == nullptr) {
    return Missing(env, "global references");
  }
  return std::make_shared<JniHttpStack>(std::move(bindings));
}

}
