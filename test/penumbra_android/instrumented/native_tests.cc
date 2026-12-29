#include <android/api-level.h>
#include <android/log.h>
#include <jni.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/time/time.h"
#include "device.h"
#include "gtest/gtest.h"
#include "http_test_server.h"
#include "penumbra/android/android_http_transport.h"
#include "penumbra/android/jni_http_stack.h"
#include "penumbra/interface/http_transport.h"

namespace penumbra::android::test {
namespace {

using desktop::test::HttpTestServer;
using desktop::test::SendResponse;
using desktop::test::ServerConnection;
using desktop::test::ServerRequest;

constexpr const char* kTag = "lux_network_tests";
constexpr std::chrono::seconds kFetchTimeout{60};
constexpr int kHttpEngineApiLevel = 34;

class Outcome;

struct Device {
  JavaVM* vm = nullptr;
  jobject context = nullptr;
  std::unique_ptr<HttpTestServer> server;
  std::shared_ptr<std::atomic<bool>> release;
  std::shared_ptr<HttpTransport> transport;
  std::unique_ptr<HttpRequestHandle> stalled;
  std::shared_ptr<Outcome> outcome;
};

Device& State() {
  static Device* const device = new Device();
  return *device;
}

void Log(const std::string& message) {
  __android_log_write(ANDROID_LOG_INFO, kTag, message.c_str());
}

jstring ToJava(JNIEnv* env, const std::string& text) {
  std::string ascii = text;
  for (char& letter : ascii) {
    if (static_cast<unsigned char>(letter) >= 0x80) {
      letter = '?';
    }
  }
  return env->NewStringUTF(ascii.c_str());
}

std::string FromJava(JNIEnv* env, jstring text) {
  const char* characters = env->GetStringUTFChars(text, nullptr);
  if (characters == nullptr) {
    return {};
  }
  std::string copy(characters);
  env->ReleaseStringUTFChars(text, characters);
  return copy;
}

class Listener final : public ::testing::EmptyTestEventListener {
 public:
  void OnTestStart(const ::testing::TestInfo& info) override {
    current_ = absl::StrCat(info.test_suite_name(), ".", info.name());
    Log(absl::StrCat("start ", current_));
  }

  void OnTestPartResult(const ::testing::TestPartResult& result) override {
    if (!result.failed()) {
      return;
    }
    const std::string failure = absl::StrCat(
        current_, " at ", result.file_name() ? result.file_name() : "?", ":",
        result.line_number(), ": ", result.message(), "\n");
    Log(failure);
    absl::StrAppend(&failures_, failure);
  }

  [[nodiscard]] const std::string& Failures() const { return failures_; }

 private:
  std::string current_;
  std::string failures_;
};

std::string RunAll() {
  char name[] = "lux_android_network_tests";
  char* arguments[] = {name, nullptr};
  int count = 1;
  ::testing::InitGoogleTest(&count, arguments);
  auto* listener = new Listener();
  ::testing::UnitTest::GetInstance()->listeners().Append(listener);
  const int result = RUN_ALL_TESTS();
  const ::testing::UnitTest& unit = *::testing::UnitTest::GetInstance();
  int failed = unit.failed_test_count();
  if (result != 0 && failed == 0) {
    failed = 1;
  }
  return absl::StrCat(
      "failed=", failed, " passed=", unit.successful_test_count(),
      " skipped=", unit.skipped_test_count(), "\n", listener->Failures());
}

class Outcome final : public HttpTransportCallbacks {
 public:
  absl::Status OnResponse(HttpResponseHead head) override {
    const std::scoped_lock lock(mutex_);
    status_ = head.status;
    return absl::OkStatus();
  }

  absl::Status OnChunk(HttpChunk chunk) override {
    const std::scoped_lock lock(mutex_);
    const auto view = chunk.data.span();
    body_.append(view.begin(), view.end());
    done_.notify_all();
    return absl::OkStatus();
  }

  bool WaitForBody() {
    std::unique_lock lock(mutex_);
    return done_.wait_for(lock, kFetchTimeout,
                          [this] { return !body_.empty(); });
  }

  absl::Status OnComplete(HttpMetrics) override {
    const std::scoped_lock lock(mutex_);
    Finish(absl::StrCat(status_, " ", body_));
    return absl::OkStatus();
  }

  absl::Status OnError(absl::Status status) override {
    const std::scoped_lock lock(mutex_);
    Finish(absl::StrCat(absl::StatusCodeToString(status.code()), " ",
                        status.message()));
    return absl::OkStatus();
  }

  std::string Wait() {
    std::unique_lock lock(mutex_);
    if (!done_.wait_for(lock, kFetchTimeout,
                        [this] { return result_.has_value(); })) {
      return "TIMEOUT";
    }
    return *result_;
  }

 private:
  void Finish(std::string result) {
    result_ = std::move(result);
    done_.notify_all();
  }

  std::mutex mutex_;
  std::condition_variable done_;
  int status_ = 0;
  std::string body_;
  std::optional<std::string> result_;
};

std::string FetchOn(HttpTransport& transport, std::string url,
                    std::vector<HttpHeader> headers) {
  auto outcome = std::make_shared<Outcome>();
  HttpRequest request;
  request.url = std::move(url);
  request.headers = std::move(headers);
  request.connect_timeout = absl::Seconds(30);
  auto handle = transport.Start(std::move(request), outcome);
  if (!handle.ok()) {
    return absl::StrCat(absl::StatusCodeToString(handle.status().code()), " ",
                        handle.status().message());
  }
  const std::string result = outcome->Wait();
  (*handle)->Cancel();
  return result;
}

std::string Fetch(HttpStackKind kind, std::string url,
                  std::vector<HttpHeader> headers = {}) {
  const std::shared_ptr<HttpTransport> transport = MakeDeviceTransport(kind);
  if (transport == nullptr) {
    return "NO_TRANSPORT";
  }
  return FetchOn(*transport, std::move(url), std::move(headers));
}

std::string FetchTwice(HttpStackKind kind, const std::string& url) {
  const std::shared_ptr<HttpTransport> transport = MakeDeviceTransport(kind);
  if (transport == nullptr) {
    return "NO_TRANSPORT";
  }
  const std::string first = FetchOn(*transport, url, {});
  return absl::StrCat(first, "\n", FetchOn(*transport, url, {}));
}

std::string StartStalled(HttpStackKind kind) {
  State().release = std::make_shared<std::atomic<bool>>(false);
  auto server = HttpTestServer::Start(false, [release = State().release](
                                                 ServerConnection& connection,
                                                 const ServerRequest&) {
    if (!desktop::test::SendHead(
            connection, 200, {{.name = "Content-Length", .value = "1000"}})) {
      return;
    }
    connection.Write("partial");
    while (!release->load()) {
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
  });
  if (!server.ok()) {
    return std::string(server.status().message());
  }
  State().server = *std::move(server);
  State().transport = MakeDeviceTransport(kind);
  if (State().transport == nullptr) {
    return "NO_TRANSPORT";
  }
  State().outcome = std::make_shared<Outcome>();
  HttpRequest request;
  request.url =
      absl::StrCat("http://localhost:", State().server->Port(), "/stalled");
  auto handle = State().transport->Start(std::move(request), State().outcome);
  if (!handle.ok()) {
    return std::string(handle.status().message());
  }
  State().stalled = *std::move(handle);
  return State().outcome->WaitForBody() ? "" : "NO_BODY";
}

std::string AwaitStalled() {
  if (State().outcome == nullptr) {
    return "NOT_STARTED";
  }
  const std::string result = State().outcome->Wait();
  State().stalled.reset();
  State().outcome.reset();
  State().transport.reset();
  return result;
}

}

std::vector<HttpStackKind> DeviceStacks() {
  if (android_get_device_api_level() < kHttpEngineApiLevel) {
    return {HttpStackKind::kOkHttp};
  }
  return {HttpStackKind::kHttpEngine, HttpStackKind::kOkHttp};
}

std::shared_ptr<HttpTransport> MakeDeviceTransport(HttpStackKind kind) {
  JNIEnv* env = nullptr;
  if (State().vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) !=
      JNI_OK) {
    ADD_FAILURE() << "a transport must be made on a Java thread";
    return nullptr;
  }
  auto stack = CreateJniHttpStack(env, State().context, kind);
  if (!stack.ok()) {
    ADD_FAILURE() << stack.status();
    return nullptr;
  }
  auto transport = AndroidHttpTransport::Create(*std::move(stack));
  if (!transport.ok()) {
    ADD_FAILURE() << transport.status();
    return nullptr;
  }
  return *std::move(transport);
}

}

namespace android_tests = penumbra::android::test;

extern "C" JNIEXPORT void JNICALL
Java_cat_lux_penumbra_nettests_NativeTests_initialise(JNIEnv* env, jclass,
                                                      jobject context) {
  env->GetJavaVM(&android_tests::State().vm);
  if (android_tests::State().context == nullptr) {
    android_tests::State().context = env->NewGlobalRef(context);
  }
}

extern "C" JNIEXPORT jstring JNICALL
Java_cat_lux_penumbra_nettests_NativeTests_runNativeTests(JNIEnv* env, jclass) {
  return android_tests::ToJava(env, android_tests::RunAll());
}

extern "C" JNIEXPORT jint JNICALL
Java_cat_lux_penumbra_nettests_NativeTests_startServer(JNIEnv*, jclass) {
  auto server = android_tests::HttpTestServer::Start(
      false, [](android_tests::ServerConnection& connection,
                const android_tests::ServerRequest&) {
        android_tests::SendResponse(connection, 200, {}, "through the proxy");
      });
  if (!server.ok()) {
    android_tests::Log(std::string(server.status().message()));
    return 0;
  }
  android_tests::State().server = *std::move(server);
  return android_tests::State().server->Port();
}

extern "C" JNIEXPORT jstring JNICALL
Java_cat_lux_penumbra_nettests_NativeTests_serverTargets(JNIEnv* env, jclass) {
  std::vector<std::string> targets;
  if (android_tests::State().server != nullptr) {
    for (const auto& request : android_tests::State().server->Requests()) {
      targets.push_back(request.target);
    }
  }
  return android_tests::ToJava(env, absl::StrJoin(targets, "\n"));
}

extern "C" JNIEXPORT void JNICALL
Java_cat_lux_penumbra_nettests_NativeTests_stopServer(JNIEnv*, jclass) {
  if (android_tests::State().release != nullptr) {
    android_tests::State().release->store(true);
  }
  android_tests::State().server.reset();
}

extern "C" JNIEXPORT jstring JNICALL
Java_cat_lux_penumbra_nettests_NativeTests_fetch(JNIEnv* env, jclass,
                                                 jint stack, jstring url) {
  return android_tests::ToJava(
      env,
      android_tests::Fetch(static_cast<penumbra::android::HttpStackKind>(stack),
                           android_tests::FromJava(env, url)));
}

extern "C" JNIEXPORT jstring JNICALL
Java_cat_lux_penumbra_nettests_NativeTests_fetchTwice(JNIEnv* env, jclass,
                                                      jint stack, jstring url) {
  return android_tests::ToJava(
      env, android_tests::FetchTwice(
               static_cast<penumbra::android::HttpStackKind>(stack),
               android_tests::FromJava(env, url)));
}

extern "C" JNIEXPORT jstring JNICALL
Java_cat_lux_penumbra_nettests_NativeTests_fetchWithCookie(JNIEnv* env, jclass,
                                                           jint stack,
                                                           jstring url,
                                                           jstring cookie) {
  return android_tests::ToJava(
      env,
      android_tests::Fetch(
          static_cast<penumbra::android::HttpStackKind>(stack),
          android_tests::FromJava(env, url),
          {{.name = "Cookie", .value = android_tests::FromJava(env, cookie)}}));
}

extern "C" JNIEXPORT jstring JNICALL
Java_cat_lux_penumbra_nettests_NativeTests_startStalledFetch(JNIEnv* env,
                                                             jclass,
                                                             jint stack) {
  return android_tests::ToJava(
      env, android_tests::StartStalled(
               static_cast<penumbra::android::HttpStackKind>(stack)));
}

extern "C" JNIEXPORT jstring JNICALL
Java_cat_lux_penumbra_nettests_NativeTests_awaitStalledFetch(JNIEnv* env,
                                                             jclass) {
  return android_tests::ToJava(env, android_tests::AwaitStalled());
}
