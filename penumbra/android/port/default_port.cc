#include "penumbra/interface/default_port.h"

#include <android/log.h>
#include <bits/sysconf.h>
#include <jni.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/android/android_http_transport.h"
#include "penumbra/android/android_port.h"
#include "penumbra/android/java_runtime.h"
#include "penumbra/android/jni_audio_platform.h"
#include "penumbra/android/jni_caption_settings_source.h"
#include "penumbra/android/jni_http_stack.h"
#include "penumbra/android/jni_platform_probe.h"
#include "penumbra/android/jni_support.h"
#include "penumbra/android/jni_video_platform.h"
#include "penumbra/android/platform_probe.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/port.h"
#include "penumbra/interface/port_types.h"

namespace penumbra {
namespace {

void WriteLog(LogLevel level, std::string_view message) {
  int priority = ANDROID_LOG_DEBUG;
  switch (level) {
    case LogLevel::kError:
      priority = ANDROID_LOG_ERROR;
      break;
    case LogLevel::kWarning:
      priority = ANDROID_LOG_WARN;
      break;
    case LogLevel::kInfo:
      priority = ANDROID_LOG_INFO;
      break;
    default:
      break;
  }
  const std::string text(message);
  __android_log_write(priority, "Lux", text.c_str());
}

DeviceMemorySignals ReadMemorySignals() {
  DeviceMemorySignals memory;
  const std::int64_t pages = sysconf(_SC_PHYS_PAGES);
  const std::int64_t page_size = sysconf(_SC_PAGE_SIZE);
  if (pages > 0 && page_size > 0) {
    memory.total_memory_bytes = static_cast<std::uint64_t>(pages) *
                                static_cast<std::uint64_t>(page_size);
  }
  return memory;
}

absl::StatusOr<jobject> ApplicationContext(JNIEnv* env) {
  jclass runtime = env->FindClass("cat/lux/port/LuxRuntime");
  if (android::jni::Threw(env) || runtime == nullptr) {
    return absl::UnavailableError("the Lux Android classes are not available");
  }
  auto* const method = env->GetStaticMethodID(runtime, "applicationContext",
                                              "()Landroid/content/Context;");
  if (android::jni::Threw(env) || method == nullptr) {
    return absl::UnavailableError("the Lux Android classes do not match");
  }
  jobject context = env->CallStaticObjectMethodA(runtime, method, nullptr);
  if (android::jni::Threw(env) || context == nullptr) {
    return absl::FailedPreconditionError(
        "no application context: the Lux content provider did not run in this "
        "process");
  }
  return context;
}

absl::StatusOr<std::shared_ptr<android::PlatformProbe>> CreateProbe(
    JNIEnv* env, jobject context) {
  jclass type = env->FindClass("cat/lux/port/LuxCapabilityProbe");
  if (android::jni::Threw(env) || type == nullptr) {
    return absl::UnavailableError("the capability probe is not available");
  }
  auto* const constructor =
      env->GetMethodID(type, "<init>", "(Landroid/content/Context;)V");
  if (android::jni::Threw(env) || constructor == nullptr) {
    return absl::UnavailableError("the capability probe does not match");
  }
  const jvalue argument{.l = context};
  jobject probe = env->NewObjectA(type, constructor, &argument);
  if (android::jni::Threw(env) || probe == nullptr) {
    return absl::InternalError("cannot create the capability probe");
  }
  auto created = android::JniPlatformProbe::Create(env, probe);
  if (!created.ok()) {
    return created.status();
  }
  return std::shared_ptr<android::PlatformProbe>(*std::move(created));
}

absl::StatusOr<std::shared_ptr<android::JniCaptionSettingsSource>>
CreateCaptionSource(JNIEnv* env, jobject context) {
  jclass type = env->FindClass("cat/lux/port/LuxCaptionProbe");
  if (android::jni::Threw(env) || type == nullptr) {
    return absl::UnavailableError("the caption probe is not available");
  }
  const jmethodID constructor =
      env->GetMethodID(type, "<init>", "(Landroid/content/Context;)V");
  if (android::jni::Threw(env) || constructor == nullptr) {
    return absl::UnavailableError("the caption probe does not match");
  }
  jobject probe = env->NewObject(type, constructor, context);
  if (android::jni::Threw(env) || probe == nullptr) {
    return absl::UnavailableError("cannot create the caption probe");
  }
  return android::JniCaptionSettingsSource::Create(env, probe);
}

absl::StatusOr<std::unique_ptr<Port>> CreateSystemPort(
    JNIEnv* env, std::shared_ptr<HttpTransport> transport) {
  auto context = ApplicationContext(env);
  if (!context.ok()) {
    return context.status();
  }
  auto probe = CreateProbe(env, *context);
  if (!probe.ok()) {
    return probe.status();
  }
  auto video = android::JniVideoPlatform::Create(env);
  if (!video.ok()) {
    return video.status();
  }
  auto audio = android::JniAudioPlatform::Create(env);
  if (!audio.ok()) {
    return audio.status();
  }
  if (transport == nullptr) {
    auto stack = android::CreateJniHttpStack(env, *context,
                                             android::HttpStackKind::kAuto);
    if (!stack.ok()) {
      return stack.status();
    }
    auto created = android::AndroidHttpTransport::Create(*std::move(stack));
    if (!created.ok()) {
      return created.status();
    }
    transport = *std::move(created);
  }
  android::AndroidPortDependencies dependencies;
  dependencies.probe = *std::move(probe);
  if (auto captions = CreateCaptionSource(env, *context); captions.ok()) {
    dependencies.caption_settings = *std::move(captions);
  } else {
    WriteLog(LogLevel::kWarning,
             "the system caption preference is unavailable");
  }
  dependencies.video_codecs = *video;
  dependencies.audio_codecs = *audio;
  dependencies.audio_tracks = *audio;
  dependencies.transport = std::move(transport);
  dependencies.vsync = [platform = *video] {
    return platform->CreateVsyncSource();
  };
  dependencies.log = &WriteLog;
  dependencies.memory = ReadMemorySignals();
  return android::CreateAndroidPort(std::move(dependencies));
}

}

absl::StatusOr<std::unique_ptr<Port>> CreateDefaultPort(
    bool headless, const std::optional<std::string>& ca_bundle_path,
    DisplayBox headless_display, PortServices services) {
  static_cast<void>(headless);
  static_cast<void>(headless_display);
  if (ca_bundle_path.has_value()) {
    return absl::InvalidArgumentError(
        "the system owns the certificate store on Android");
  }
  JavaVM* const vm = android::InstalledJavaVm();
  if (vm == nullptr) {
    return absl::FailedPreconditionError("no Java VM was installed");
  }
  const android::jni::LocalFrame frame(vm);
  if (frame.env() == nullptr) {
    return android::jni::Detached();
  }
  return CreateSystemPort(frame.env(), std::move(services.http_transport));
}

}
