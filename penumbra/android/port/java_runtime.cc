#include "penumbra/android/java_runtime.h"

#include <jni.h>

#include <atomic>

namespace penumbra::android {
namespace {

std::atomic<JavaVM*> g_java_vm{nullptr};

}

void InstallJavaVm(JavaVM* vm) { g_java_vm.store(vm); }

JavaVM* InstalledJavaVm() { return g_java_vm.load(); }

}
