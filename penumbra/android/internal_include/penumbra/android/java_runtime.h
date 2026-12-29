#ifndef PENUMBRA_ANDROID_JAVA_RUNTIME_H_
#define PENUMBRA_ANDROID_JAVA_RUNTIME_H_

#include <jni.h>

namespace penumbra::android {

void InstallJavaVm(JavaVM* vm);

[[nodiscard]] JavaVM* InstalledJavaVm();

}

#endif
