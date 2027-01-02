#ifndef UMBRA_THEME_CONTRACT_H_
#define UMBRA_THEME_CONTRACT_H_

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"

namespace umbra::theme {

struct FilterParameter {
  bool is_colour = false;
  double minimum = 0;
  double maximum = 0;
};

struct FilterOperation {
  bool first_only = false;
  std::map<std::string, FilterParameter> parameters;
};

struct ContrastPair {
  std::string foreground;
  std::string background;
  std::string backdrop;
  std::string role;
  std::string font_size;
  std::string font_weight;
};

struct AnimationSlot {
  bool is_loop = false;
  bool allows_reduced = true;
  bool allows_tv = true;
  std::string direction;
  std::vector<std::string> icons;
  std::set<std::string> targets;
};

struct Contract {
  int64_t version = 0;
  int64_t format = 0;
  std::set<std::string> schemes;
  std::set<std::string> settings_menu_styles;
  std::string default_settings_menu;
  std::set<std::string> card_styles;
  std::set<std::string> statistics_surfaces;
  std::map<std::string, std::string> semantic_tokens;
  std::map<std::string, std::string> component_tokens;
  std::map<std::string, std::string> component_defaults;
  std::vector<ContrastPair> contrast_pairs;
  std::map<std::string, std::set<std::string>> token_contexts;
  std::set<std::string> replaceable_icons;
  std::map<std::string, int64_t> icon_introduction;
  std::set<std::string> route_icons;
  std::set<std::string> route_properties;
  std::set<std::string> placeable_controls;
  std::set<std::string> unplaceable_controls;
  std::set<std::string> layout_classes;
  std::vector<std::string> layout_slots;
  std::set<std::string> layout_regions;
  std::set<std::string> layout_items;
  std::set<std::string> growing_items;
  int64_t max_layouts = 0;
  int64_t max_rows = 0;
  int64_t max_items_per_row = 0;
  int64_t max_controls_per_slot = 0;
  std::map<std::string, bool> themeable_settings;
  std::map<std::string, std::string> member_settings;
  std::set<std::string> never_themeable_settings;
  std::map<std::string, FilterOperation> filter_operations;
  int64_t max_filter_operations = 0;
  int64_t max_effect_fallback_operations = 0;
  int64_t max_transition_ms = 0;
  int64_t max_delay_ms = 0;
  int64_t loop_min_ms = 0;
  int64_t loop_max_ms = 0;
  int64_t tv_animation_contract = 0;
  int64_t reduced_transition_ms = 0;
  int64_t reduced_loop_min_ms = 0;
  int64_t max_keyframes = 0;
  int64_t max_tracks = 0;
  int64_t max_stagger_ms = 0;
  std::set<std::string> animation_properties;
  std::set<std::string> reduced_animation_properties;
  std::map<std::string, AnimationSlot> animation_slots;
};

[[nodiscard]] absl::StatusOr<Contract> ParseContract(std::string_view json);

[[nodiscard]] const Contract& EmbeddedContract();

}

#endif
