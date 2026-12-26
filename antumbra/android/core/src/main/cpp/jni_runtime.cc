#include "jni_runtime.h"

#include <pthread.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>

#include "umbra/c_api/abi.h"

namespace antumbra::android {

namespace {

struct Runtime {
  JavaVM* vm = nullptr;
  jclass exception_class = nullptr;
  jmethodID exception_constructor = nullptr;
  jmethodID runnable_run = nullptr;
  pthread_key_t detach_key = 0;
};

Runtime g_runtime;
std::atomic<int64_t> g_global_references{0};

void DetachThread(void* env) {
  if (env != nullptr && g_runtime.vm != nullptr) {
    g_runtime.vm->DetachCurrentThread();
  }
}

}

bool InitialiseRuntime(JavaVM* vm, JNIEnv* env) {
  g_runtime.vm = vm;
  if (pthread_key_create(&g_runtime.detach_key, &DetachThread) != 0) {
    return false;
  }
  jclass exception = env->FindClass("cat/lux/core/LuxException");
  if (exception == nullptr) {
    return false;
  }
  g_runtime.exception_class = static_cast<jclass>(env->NewGlobalRef(exception));
  env->DeleteLocalRef(exception);
  if (g_runtime.exception_class == nullptr) {
    return false;
  }
  g_runtime.exception_constructor =
      env->GetMethodID(g_runtime.exception_class, "<init>", "(I)V");
  jclass runnable = env->FindClass("java/lang/Runnable");
  if (runnable == nullptr) {
    return false;
  }
  g_runtime.runnable_run = env->GetMethodID(runnable, "run", "()V");
  env->DeleteLocalRef(runnable);
  return g_runtime.exception_constructor != nullptr &&
         g_runtime.runnable_run != nullptr;
}

JNIEnv* CurrentEnv() {
  if (g_runtime.vm == nullptr) {
    return nullptr;
  }
  JNIEnv* env = nullptr;
  const jint result =
      g_runtime.vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
  if (result == JNI_OK) {
    return env;
  }
  if (result != JNI_EDETACHED) {
    return nullptr;
  }
  JavaVMAttachArgs arguments{};
  arguments.version = JNI_VERSION_1_6;
  arguments.name = const_cast<char*>("lux-native");
  arguments.group = nullptr;
  if (g_runtime.vm->AttachCurrentThread(&env, &arguments) != JNI_OK) {
    return nullptr;
  }
  pthread_setspecific(g_runtime.detach_key, env);
  return env;
}

jmethodID RunnableRunMethod() { return g_runtime.runnable_run; }

void ThrowStatus(JNIEnv* env, lux_status status) {
  if (env->ExceptionCheck()) {
    return;
  }
  jobject exception =
      env->NewObject(g_runtime.exception_class, g_runtime.exception_constructor,
                     static_cast<jint>(status));
  if (exception == nullptr) {
    return;
  }
  env->Throw(static_cast<jthrowable>(exception));
  env->DeleteLocalRef(exception);
}

bool Check(JNIEnv* env, lux_status status) {
  if (status == LUX_STATUS_OK) {
    return true;
  }
  ThrowStatus(env, status);
  return false;
}

bool ClearPendingException(JNIEnv* env) {
  if (env->ExceptionCheck() == JNI_FALSE) {
    return false;
  }
  env->ExceptionDescribe();
  env->ExceptionClear();
  return true;
}

jobject NewTrackedGlobalRef(JNIEnv* env, jobject object) {
  jobject reference = env->NewGlobalRef(object);
  if (reference != nullptr) {
    g_global_references.fetch_add(1, std::memory_order_relaxed);
  }
  return reference;
}

void DeleteTrackedGlobalRef(JNIEnv* env, jobject object) {
  env->DeleteGlobalRef(object);
  g_global_references.fetch_sub(1, std::memory_order_relaxed);
}

int64_t LiveGlobalReferences() {
  return g_global_references.load(std::memory_order_relaxed);
}

bool CopyBytes(JNIEnv* env, jbyteArray array, std::string* output) {
  if (array == nullptr) {
    ThrowStatus(env, LUX_STATUS_INVALID_ARGUMENT);
    return false;
  }
  const jsize length = env->GetArrayLength(array);
  output->assign(static_cast<std::size_t>(length), '\0');
  if (length > 0) {
    env->GetByteArrayRegion(array, 0, length,
                            reinterpret_cast<jbyte*>(output->data()));
  }
  return !env->ExceptionCheck();
}

jbyteArray NewBytes(JNIEnv* env, const char* data, std::size_t size) {
  if (size > static_cast<std::size_t>(std::numeric_limits<jsize>::max())) {
    ThrowStatus(env, LUX_STATUS_INVALID_ARGUMENT);
    return nullptr;
  }
  jbyteArray array = env->NewByteArray(static_cast<jsize>(size));
  if (array == nullptr) {
    return nullptr;
  }
  if (size > 0) {
    env->SetByteArrayRegion(array, 0, static_cast<jsize>(size),
                            reinterpret_cast<const jbyte*>(data));
  }
  return array;
}

bool CheckArrayLength(JNIEnv* env, jarray array, jsize minimum) {
  if (array == nullptr || env->GetArrayLength(array) < minimum) {
    ThrowStatus(env, LUX_STATUS_INVALID_ARGUMENT);
    return false;
  }
  return true;
}

}
