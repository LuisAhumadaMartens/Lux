#ifndef ANTUMBRA_ANDROID_JNI_RUNTIME_H_
#define ANTUMBRA_ANDROID_JNI_RUNTIME_H_

#include <jni.h>

#include <cstddef>
#include <cstdint>
#include <string>

#include "umbra/c_api/abi.h"

namespace antumbra::android {

bool InitialiseRuntime(JavaVM* vm, JNIEnv* env);

JNIEnv* CurrentEnv();

jmethodID RunnableRunMethod();

void ThrowStatus(JNIEnv* env, lux_status status);

bool Check(JNIEnv* env, lux_status status);

jobject NewTrackedGlobalRef(JNIEnv* env, jobject object);

void DeleteTrackedGlobalRef(JNIEnv* env, jobject object);

int64_t LiveGlobalReferences();

bool CopyBytes(JNIEnv* env, jbyteArray array, std::string* output);

jbyteArray NewBytes(JNIEnv* env, const char* data, std::size_t size);

bool CheckArrayLength(JNIEnv* env, jarray array, jsize minimum);

bool RegisterPlayerBindings(JNIEnv* env);

}

#endif
