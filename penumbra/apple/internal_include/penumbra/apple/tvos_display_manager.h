#ifndef PENUMBRA_APPLE_TVOS_DISPLAY_MANAGER_H_
#define PENUMBRA_APPLE_TVOS_DISPLAY_MANAGER_H_

#import <TargetConditionals.h>

#if TARGET_OS_TV

#import <AVKit/AVKit.h>

#include <memory>

#include "penumbra/apple/display_criteria.h"

namespace penumbra::apple {

std::shared_ptr<DisplayManager> MakeTvosDisplayManager(
    AVDisplayManager* manager);

}

#endif

#endif
