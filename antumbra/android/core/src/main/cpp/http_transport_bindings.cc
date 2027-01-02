#include <jni.h>

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "jni_runtime.h"
#include "umbra/c_api/abi.h"
#include "umbra/c_api/c_api.h"

namespace antumbra::android {

namespace {

constexpr jint kStartLocalReferences = 16;
constexpr jint kFlagRange = 1;
constexpr jint kFlagRangeLength = 2;
constexpr jint kFlagCredentials = 4;
constexpr jint kFlagDowngrade = 8;

struct Transport {
  jobject adapter = nullptr;
  jmethodID start = nullptr;
  jmethodID cancel = nullptr;
  jmethodID pause = nullptr;
  jmethodID resume = nullptr;
};

jobjectArray NewHeaders(JNIEnv* env, const lux_http_header* headers,
                        std::size_t count) {
  jclass bytes = env->FindClass("[B");
  if (bytes == nullptr) {
    return nullptr;
  }
  jobjectArray array =
      env->NewObjectArray(static_cast<jsize>(count * 2), bytes, nullptr);
  env->DeleteLocalRef(bytes);
  if (array == nullptr) {
    return nullptr;
  }
  for (std::size_t index = 0; index < count * 2; ++index) {
    const lux_http_header& header = headers[index / 2];
    const bool is_name = index % 2 == 0;
    jbyteArray text = NewBytes(env, is_name ? header.name : header.value,
                               is_name ? header.name_size : header.value_size);
    if (text == nullptr) {
      return nullptr;
    }
    env->SetObjectArrayElement(array, static_cast<jsize>(index), text);
    env->DeleteLocalRef(text);
  }
  return array;
}

bool Deliver(JNIEnv* env, const Transport& transport, lux_http_handle request,
             const lux_http_request& description) {
  jbyteArray url = NewBytes(env, description.url, description.url_size);
  if (url == nullptr) {
    return false;
  }
  jobjectArray headers =
      NewHeaders(env, description.headers, description.header_count);
  if (headers == nullptr) {
    return false;
  }
  jbyteArray body =
      NewBytes(env, reinterpret_cast<const char*>(description.body),
               description.body_size);
  if (body == nullptr) {
    return false;
  }
  const jint flags =
      (description.has_range != 0 ? kFlagRange : 0) |
      (description.has_range_length != 0 ? kFlagRangeLength : 0) |
      (description.include_credentials != 0 ? kFlagCredentials : 0) |
      (description.allow_https_downgrade != 0 ? kFlagDowngrade : 0);
  env->CallVoidMethod(transport.adapter, transport.start,
                      static_cast<jlong>(request),
                      static_cast<jint>(description.method),
                      static_cast<jint>(description.request_class),
                      static_cast<jint>(description.priority), url, headers,
                      body, static_cast<jlong>(description.range_offset),
                      static_cast<jlong>(description.range_length), flags,
                      static_cast<jint>(description.max_redirects),
                      static_cast<jlong>(description.connect_timeout_ms));
  return env->ExceptionCheck() == JNI_FALSE;
}

void Start(void* user_data, lux_http_handle request,
           const lux_http_request* description) {
  const auto* transport = static_cast<const Transport*>(user_data);
  JNIEnv* env = CurrentEnv();
  if (env == nullptr || env->PushLocalFrame(kStartLocalReferences) != JNI_OK) {
    if (env != nullptr) {
      ClearPendingException(env);
    }
    static_cast<void>(
        lux_http_request_fail(request, LUX_HTTP_FAILURE_CONNECTION));
    return;
  }
  const bool delivered = Deliver(env, *transport, request, *description);
  ClearPendingException(env);
  env->PopLocalFrame(nullptr);
  if (!delivered) {
    static_cast<void>(
        lux_http_request_fail(request, LUX_HTTP_FAILURE_CONNECTION));
  }
}

void Forward(void* user_data, jmethodID Transport::* method,
             lux_http_handle request) {
  const auto* transport = static_cast<const Transport*>(user_data);
  JNIEnv* env = CurrentEnv();
  if (env == nullptr) {
    return;
  }
  env->CallVoidMethod(transport->adapter, transport->*method,
                      static_cast<jlong>(request));
  ClearPendingException(env);
}

void Cancel(void* user_data, lux_http_handle request) {
  Forward(user_data, &Transport::cancel, request);
}

void Pause(void* user_data, lux_http_handle request) {
  Forward(user_data, &Transport::pause, request);
}

void Resume(void* user_data, lux_http_handle request) {
  Forward(user_data, &Transport::resume, request);
}

void Release(void* user_data) {
  const std::unique_ptr<Transport> transport(
      static_cast<Transport*>(user_data));
  if (JNIEnv* env = CurrentEnv(); env != nullptr) {
    DeleteTrackedGlobalRef(env, transport->adapter);
  }
}

bool FindMethods(JNIEnv* env, jobject adapter, Transport* transport) {
  jclass type = env->GetObjectClass(adapter);
  transport->start = env->GetMethodID(type, "start", "(JIII[B[[B[BJJIIJ)V");
  if (transport->start != nullptr) {
    transport->cancel = env->GetMethodID(type, "cancel", "(J)V");
  }
  if (transport->cancel != nullptr) {
    transport->pause = env->GetMethodID(type, "pause", "(J)V");
  }
  if (transport->pause != nullptr) {
    transport->resume = env->GetMethodID(type, "resume", "(J)V");
  }
  env->DeleteLocalRef(type);
  return transport->resume != nullptr;
}

bool CopyHeaders(JNIEnv* env, jobjectArray array,
                 std::vector<std::string>* strings) {
  if (array == nullptr) {
    ThrowStatus(env, LUX_STATUS_INVALID_ARGUMENT);
    return false;
  }
  const jsize length = env->GetArrayLength(array);
  strings->resize(static_cast<std::size_t>(length));
  for (jsize index = 0; index < length; ++index) {
    auto* element =
        static_cast<jbyteArray>(env->GetObjectArrayElement(array, index));
    const bool copied =
        CopyBytes(env, element, &(*strings)[static_cast<std::size_t>(index)]);
    env->DeleteLocalRef(element);
    if (!copied) {
      return false;
    }
  }
  return true;
}

jint Respond(JNIEnv* env, jclass, jlong request, jint status, jint protocol,
             jboolean buffered, jbyteArray final_url, jobjectArray headers) {
  std::string url;
  std::vector<std::string> strings;
  if (!CopyBytes(env, final_url, &url) ||
      !CopyHeaders(env, headers, &strings)) {
    return LUX_STATUS_INVALID_ARGUMENT;
  }
  std::vector<lux_http_header> fields;
  fields.reserve(strings.size() / 2);
  for (std::size_t index = 0; index + 1 < strings.size(); index += 2) {
    fields.push_back({.name = strings[index].data(),
                      .name_size = strings[index].size(),
                      .value = strings[index + 1].data(),
                      .value_size = strings[index + 1].size()});
  }
  lux_http_response response{};
  response.struct_size = sizeof(response);
  response.status = static_cast<uint32_t>(status);
  response.protocol = static_cast<uint32_t>(protocol);
  response.buffered = buffered == JNI_TRUE ? 1U : 0U;
  response.final_url = url.data();
  response.final_url_size = url.size();
  response.headers = fields.data();
  response.header_count = fields.size();
  return static_cast<jint>(lux_http_request_respond(
      static_cast<lux_http_handle>(request), &response));
}

jint Receive(JNIEnv* env, jclass, jlong request, jbyteArray data, jint offset,
             jint length) {
  if (data == nullptr || offset < 0 || length < 0 ||
      length > env->GetArrayLength(data) - offset) {
    return LUX_STATUS_INVALID_ARGUMENT;
  }
  std::vector<uint8_t> bytes(static_cast<std::size_t>(length));
  if (length > 0) {
    env->GetByteArrayRegion(data, offset, length,
                            reinterpret_cast<jbyte*>(bytes.data()));
  }
  return static_cast<jint>(lux_http_request_receive(
      static_cast<lux_http_handle>(request), bytes.data(), bytes.size()));
}

jint Finish(JNIEnv*, jclass, jlong request) {
  return static_cast<jint>(
      lux_http_request_finish(static_cast<lux_http_handle>(request)));
}

jint Fail(JNIEnv*, jclass, jlong request, jint failure) {
  return static_cast<jint>(lux_http_request_fail(
      static_cast<lux_http_handle>(request), static_cast<uint32_t>(failure)));
}

}

bool NewHostTransport(JNIEnv* env, jobject adapter, lux_http_transport* table) {
  auto transport = std::make_unique<Transport>();
  if (!FindMethods(env, adapter, transport.get())) {
    return false;
  }
  transport->adapter = NewTrackedGlobalRef(env, adapter);
  if (transport->adapter == nullptr) {
    return false;
  }
  *table = lux_http_transport{};
  table->struct_size = sizeof(*table);
  table->user_data = transport.release();
  table->start = &Start;
  table->cancel = &Cancel;
  table->pause = &Pause;
  table->resume = &Resume;
  table->release = &Release;
  return true;
}

void DiscardHostTransport(const lux_http_transport& table) {
  Release(table.user_data);
}

bool RegisterHttpTransportBindings(JNIEnv* env) {
  jclass bindings = env->FindClass("cat/lux/core/LuxNative");
  if (bindings == nullptr) {
    return false;
  }
  const JNINativeMethod methods[] = {
      {"httpRespond", "(JIIZ[B[[B)I", reinterpret_cast<void*>(&Respond)},
      {"httpReceive", "(J[BII)I", reinterpret_cast<void*>(&Receive)},
      {"httpFinish", "(J)I", reinterpret_cast<void*>(&Finish)},
      {"httpFail", "(JI)I", reinterpret_cast<void*>(&Fail)},
  };
  const jint result = env->RegisterNatives(
      bindings, methods, static_cast<jint>(std::size(methods)));
  env->DeleteLocalRef(bindings);
  return result == JNI_OK;
}

}
