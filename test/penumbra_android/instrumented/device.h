#ifndef TEST_PENUMBRA_ANDROID_INSTRUMENTED_DEVICE_H_
#define TEST_PENUMBRA_ANDROID_INSTRUMENTED_DEVICE_H_

#include <memory>
#include <vector>

#include "penumbra/android/jni_http_stack.h"
#include "penumbra/interface/http_transport.h"

namespace penumbra::android::test {

std::shared_ptr<HttpTransport> MakeDeviceTransport(HttpStackKind kind);

std::vector<HttpStackKind> DeviceStacks();

}

#endif
