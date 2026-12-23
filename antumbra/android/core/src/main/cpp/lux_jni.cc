#include <jni.h>

#include "umbra/c_api/c_api.h"

extern "C" JNIEXPORT jint JNICALL
Java_cat_lux_core_Lux_nativeApiVersion(JNIEnv*, jclass) {
  return static_cast<jint>(lux_c_api_version());
}
