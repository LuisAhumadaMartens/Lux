#include "lux/desktop_ui/accessibility_bridge_mac.h"

#import <AppKit/AppKit.h>
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_video.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "lux/desktop_ui/accessibility_bridge.h"
#include "lux/desktop_ui/accessibility_tree.h"
#include "lux/desktop_ui/accessibility_update.h"
#include "lux/desktop_ui/geometry.h"
#include "umbra/ui/types.h"

namespace lux::desktop_ui {
class ViewAccessibilityBridge;
}

@interface LuxAccessibilityElement : NSAccessibilityElement
- (instancetype)initWithNode:(std::uint32_t)nodeId
                      bridge:(lux::desktop_ui::ViewAccessibilityBridge*)bridge
                        view:(NSView*)view;
- (void)applyNode:(const lux::desktop_ui::AccessibleNode&)node;
- (void)detach;
@property(nonatomic, readonly) std::uint32_t nodeId;
@end

namespace lux::desktop_ui {
namespace {

NSString* Text(const std::string& text) {
  if (text.empty()) {
    return nil;
  }
  return [[NSString alloc] initWithBytes:text.data()
                                  length:text.size()
                                encoding:NSUTF8StringEncoding];
}

NSAccessibilityRole RoleOf(AccessibleRole role) {
  switch (role) {
    case AccessibleRole::kButton:
      return NSAccessibilityButtonRole;
    case AccessibleRole::kToggleButton:
    case AccessibleRole::kMenuItemCheckbox:
      return NSAccessibilityCheckBoxRole;
    case AccessibleRole::kSlider:
      return NSAccessibilitySliderRole;
    case AccessibleRole::kMenuButton:
      return NSAccessibilityMenuButtonRole;
    case AccessibleRole::kMenu:
      return NSAccessibilityMenuRole;
    case AccessibleRole::kMenuItem:
      return NSAccessibilityMenuItemRole;
    case AccessibleRole::kMenuItemRadio:
      return NSAccessibilityRadioButtonRole;
    case AccessibleRole::kStatus:
      return NSAccessibilityStaticTextRole;
    case AccessibleRole::kGroup:
    case AccessibleRole::kAlert:
      break;
  }
  return NSAccessibilityGroupRole;
}

NSAccessibilitySubrole SubroleOf(AccessibleRole role) {
  return role == AccessibleRole::kToggleButton ? NSAccessibilityToggleSubrole : nil;
}

id ValueOf(const AccessibleNode& node) {
  switch (node.role) {
    case AccessibleRole::kSlider:
      return node.value_now.has_value() ? @(*node.value_now) : nil;
    case AccessibleRole::kToggleButton:
      return node.pressed.has_value() ? @(*node.pressed ? 1 : 0) : nil;
    case AccessibleRole::kMenuItemCheckbox:
    case AccessibleRole::kMenuItemRadio:
      return node.checked.has_value() ? @(*node.checked ? 1 : 0) : nil;
    case AccessibleRole::kStatus:
      return Text(node.value_text);
    default:
      return nil;
  }
}

NSAccessibilityPriorityLevel PriorityOf(umbra::ui::Politeness politeness) {
  return politeness == umbra::ui::Politeness::kAssertive ? NSAccessibilityPriorityHigh
                                                         : NSAccessibilityPriorityMedium;
}

}

class ViewAccessibilityBridge final : public AccessibilityBridge {
 public:
  ViewAccessibilityBridge(NSView* view, AccessibilityRequestSink sink)
      : view_(view), original_children_(view.accessibilityChildren), sink_(std::move(sink)) {}

  ViewAccessibilityBridge(const ViewAccessibilityBridge&) = delete;
  ViewAccessibilityBridge& operator=(const ViewAccessibilityBridge&) = delete;

  ~ViewAccessibilityBridge() override {
    @autoreleasepool {
      for (auto& [id, element] : elements_) {
        [element detach];
      }
      elements_.clear();
      NSView* const view = view_;
      if (view != nil && published_) {
        [view setAccessibilityChildren:original_children_];
        NSAccessibilityPostNotification(view, NSAccessibilityLayoutChangedNotification);
      }
    }
  }

  void Apply(const AccessibilityTree& tree, const AccessibilityUpdate& update) override {
    @autoreleasepool {
      NSView* const view = view_;
      if (view == nil) {
        return;
      }
      for (const std::uint32_t id : update.removed) {
        Drop(id);
      }
      std::vector<std::uint32_t> stale;
      for (const auto& [id, element] : elements_) {
        if (tree.Find(id) == nullptr) {
          stale.push_back(id);
        }
      }
      for (const std::uint32_t id : stale) {
        Drop(id);
      }
      for (const AccessibleNode& node : tree.nodes) {
        LuxAccessibilityElement* __strong& element = elements_[node.id];
        if (element == nil) {
          element = [[LuxAccessibilityElement alloc] initWithNode:node.id bridge:this view:view];
        }
        [element applyNode:node];
      }
      for (const AccessibleNode& node : tree.nodes) {
        LuxAccessibilityElement* const parent = Element(node.id);
        NSMutableArray* const children = [NSMutableArray arrayWithCapacity:node.children.size()];
        for (const std::uint32_t child : node.children) {
          if (LuxAccessibilityElement* const element = Element(child); element != nil) {
            [element setAccessibilityParent:parent];
            [children addObject:element];
          }
        }
        [parent setAccessibilityChildren:children];
      }
      if (LuxAccessibilityElement* const root = Element(kAccessibleRootId); root != nil) {
        [root setAccessibilityParent:view];
        NSArray* const original = original_children_;
        [view setAccessibilityChildren:original == nil ? @[ root ]
                                                       : [original arrayByAddingObject:root]];
        published_ = true;
      }
      Notify(view, update);
    }
  }

  void Request(const AccessibilityRequest& request) const {
    if (sink_) {
      sink_(request);
    }
  }

 private:
  [[nodiscard]] LuxAccessibilityElement* Element(std::uint32_t id) const {
    const auto found = elements_.find(id);
    return found == elements_.end() ? nil : found->second;
  }

  void Drop(std::uint32_t id) {
    const auto found = elements_.find(id);
    if (found != elements_.end()) {
      [found->second detach];
      elements_.erase(found);
    }
  }

  void Notify(NSView* view, const AccessibilityUpdate& update) const {
    if (!update.added.empty() || !update.removed.empty()) {
      NSAccessibilityPostNotification(view, NSAccessibilityLayoutChangedNotification);
    }
    for (const AccessibleNodeChange& change : update.changed) {
      LuxAccessibilityElement* const element = Element(change.id);
      if (element == nil) {
        continue;
      }
      if (change.Has(AccessibleChange::kName)) {
        NSAccessibilityPostNotification(element, NSAccessibilityTitleChangedNotification);
      }
      if (change.Has(AccessibleChange::kValue) || change.Has(AccessibleChange::kState)) {
        NSAccessibilityPostNotification(element, NSAccessibilityValueChangedNotification);
      }
    }
    if (update.focus_changed && update.focus.has_value()) {
      if (LuxAccessibilityElement* const element = Element(*update.focus); element != nil) {
        NSAccessibilityPostNotification(element,
                                        NSAccessibilityFocusedUIElementChangedNotification);
      }
    }
    id announcer = view.window;
    if (announcer == nil) {
      announcer = view;
    }
    for (const AccessibleAnnouncement& announcement : update.announcements) {
      NSString* const text = Text(announcement.text);
      if (text == nil) {
        continue;
      }
      NSAccessibilityPostNotificationWithUserInfo(
          announcer, NSAccessibilityAnnouncementRequestedNotification, @{
            NSAccessibilityAnnouncementKey : text,
            NSAccessibilityPriorityKey : @(PriorityOf(announcement.politeness))
          });
    }
  }

  __weak NSView* view_;
  NSArray* original_children_;
  AccessibilityRequestSink sink_;
  std::unordered_map<std::uint32_t, LuxAccessibilityElement*> elements_;
  bool published_ = false;
};

std::unique_ptr<AccessibilityBridge> CreateViewAccessibilityBridge(NSView* view,
                                                                   AccessibilityRequestSink sink) {
  if (view == nil) {
    return nullptr;
  }
  return std::make_unique<ViewAccessibilityBridge>(view, std::move(sink));
}

std::unique_ptr<AccessibilityBridge> CreatePlatformAccessibilityBridge(
    SDL_Window* window, AccessibilityRequestSink sink) {
  if (window == nullptr) {
    return nullptr;
  }
  @autoreleasepool {
    auto* const native = (__bridge NSWindow*)SDL_GetPointerProperty(
        SDL_GetWindowProperties(window), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, nullptr);
    return CreateViewAccessibilityBridge(native.contentView, std::move(sink));
  }
}

}

@implementation LuxAccessibilityElement {
  lux::desktop_ui::ViewAccessibilityBridge* _bridge;
  __weak NSView* _view;
  std::uint8_t _actions;
  lux::desktop_ui::Rect _bounds;
}

- (instancetype)initWithNode:(std::uint32_t)nodeId
                      bridge:(lux::desktop_ui::ViewAccessibilityBridge*)bridge
                        view:(NSView*)view {
  self = [super init];
  if (self != nil) {
    _nodeId = nodeId;
    _bridge = bridge;
    _view = view;
    _actions = 0;
  }
  return self;
}

- (void)applyNode:(const lux::desktop_ui::AccessibleNode&)node {
  _actions = node.actions;
  _bounds = node.bounds;
  [super setAccessibilityRole:lux::desktop_ui::RoleOf(node.role)];
  [super setAccessibilitySubrole:lux::desktop_ui::SubroleOf(node.role)];
  [super setAccessibilityLabel:lux::desktop_ui::Text(node.name)];
  [super setAccessibilityHelp:lux::desktop_ui::Text(node.description)];
  [super setAccessibilityValue:lux::desktop_ui::ValueOf(node)];
  [super setAccessibilityValueDescription:node.role == lux::desktop_ui::AccessibleRole::kSlider
                                              ? lux::desktop_ui::Text(node.value_text)
                                              : nil];
  [super setAccessibilityMinValue:node.value_min.has_value() ? @(*node.value_min) : nil];
  [super setAccessibilityMaxValue:node.value_max.has_value() ? @(*node.value_max) : nil];
  [super setAccessibilityEnabled:node.enabled];
  [super setAccessibilityExpanded:node.expanded.value_or(false)];
  [super setAccessibilityFocused:node.focused];
}

- (void)detach {
  _bridge = nullptr;
  _view = nil;
  [super setAccessibilityParent:nil];
  [super setAccessibilityChildren:nil];
}

- (BOOL)allows:(lux::desktop_ui::AccessibleAction)action {
  return _bridge != nullptr && (_actions & static_cast<std::uint8_t>(action)) != 0;
}

- (BOOL)request:(lux::desktop_ui::AccessibleAction)action value:(std::optional<double>)value {
  if (![self allows:action]) {
    return NO;
  }
  _bridge->Request({.id = _nodeId, .action = action, .value = value});
  return YES;
}

- (NSRect)accessibilityFrame {
  NSView* const view = _view;
  if (view == nil) {
    return NSZeroRect;
  }
  const NSRect area = view.bounds;
  const CGFloat y =
      view.isFlipped ? NSMinY(area) + _bounds.y : NSMaxY(area) - _bounds.y - _bounds.height;
  const NSRect local = NSMakeRect(NSMinX(area) + _bounds.x, y, _bounds.width, _bounds.height);
  const NSRect in_window = [view convertRect:local toView:nil];
  NSWindow* const window = view.window;
  return window == nil ? in_window : [window convertRectToScreen:in_window];
}

- (BOOL)isAccessibilitySelectorAllowed:(SEL)selector {
  using lux::desktop_ui::AccessibleAction;
  if (selector == @selector(accessibilityPerformPress)) {
    return [self allows:AccessibleAction::kPress];
  }
  if (selector == @selector(accessibilityPerformIncrement)) {
    return [self allows:AccessibleAction::kIncrement];
  }
  if (selector == @selector(accessibilityPerformDecrement)) {
    return [self allows:AccessibleAction::kDecrement];
  }
  if (selector == @selector(setAccessibilityValue:)) {
    return [self allows:AccessibleAction::kSetValue];
  }
  if (selector == @selector(setAccessibilityFocused:)) {
    return [self allows:AccessibleAction::kFocus];
  }
  return [super isAccessibilitySelectorAllowed:selector];
}

- (BOOL)accessibilityPerformPress {
  return [self request:lux::desktop_ui::AccessibleAction::kPress value:std::nullopt];
}

- (BOOL)accessibilityPerformIncrement {
  return [self request:lux::desktop_ui::AccessibleAction::kIncrement value:std::nullopt];
}

- (BOOL)accessibilityPerformDecrement {
  return [self request:lux::desktop_ui::AccessibleAction::kDecrement value:std::nullopt];
}

- (void)setAccessibilityValue:(id)value {
  if ([value isKindOfClass:[NSNumber class]]) {
    [self request:lux::desktop_ui::AccessibleAction::kSetValue value:[value doubleValue]];
  }
}

- (void)setAccessibilityFocused:(BOOL)focused {
  if (focused) {
    [self request:lux::desktop_ui::AccessibleAction::kFocus value:std::nullopt];
  }
}

@end
