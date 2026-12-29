#include "penumbra/android/java_runtime.h"

#include <jni.h>

#include <atomic>

namespace penumbra::android {
namespace {

std::atomic<JavaVM*>& JavaVmSlot() {
  static std::atomic<JavaVM*> slot{nullptr};
  return slot;
}

}

void InstallJavaVm(JavaVM* vm) { JavaVmSlot().store(vm); }

JavaVM* InstalledJavaVm() { return JavaVmSlot().load(); }

}
