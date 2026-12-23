#include "lottie_import.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "umbra/base/json.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/theme_files.h"

namespace lux::theme_tool {
namespace {

namespace base = umbra::base;
namespace theme = umbra::theme;

using Json = base::JsonValue;
using Curve = std::array<double, 4>;

constexpr double kEpsilon = 1e-6;
constexpr Curve kLinear = {0, 0, 1, 1};
constexpr size_t kMaxNameLength = 32;

std::string FormatNumber(double value, size_t decimals) {
  double scale = 1;
  for (size_t index = 0; index < decimals; ++index) {
    scale *= 10;
  }
  const auto scaled =
      static_cast<int64_t>(std::llround(std::fabs(value) * scale));
  if (scaled == 0) {
    return "0";
  }
  std::string digits = absl::StrCat(scaled);
  if (decimals > 0) {
    if (digits.size() <= decimals) {
      digits.insert(0, decimals - digits.size() + 1, '0');
    }
    digits.insert(digits.size() - decimals, ".");
    while (digits.back() == '0') {
      digits.pop_back();
    }
    if (digits.back() == '.') {
      digits.pop_back();
    }
  }
  return value < 0 ? absl::StrCat("-", digits) : digits;
}

Json Number(double value) {
  return Json{base::JsonNumber::FromLiteral(FormatNumber(value, 6))
                  .value_or(base::JsonNumber())};
}

Json Text(std::string text) { return Json{std::move(text)}; }

Json NumberArray(const std::vector<double>& values) {
  Json::Array array;
  for (const double value : values) {
    array.push_back(Number(value));
  }
  return Json{std::move(array)};
}

void Put(Json::Object& object, std::string key, Json value) {
  object.push_back({.key = std::move(key), .value = std::move(value)});
}

const Json::Object* ObjectOf(const Json* value) {
  return value == nullptr ? nullptr : std::get_if<Json::Object>(&value->value);
}

const Json::Array* ArrayOf(const Json* value) {
  return value == nullptr ? nullptr : std::get_if<Json::Array>(&value->value);
}

const std::string* StringOf(const Json* value) {
  return value == nullptr ? nullptr : std::get_if<std::string>(&value->value);
}

std::optional<double> NumberOf(const Json* value) {
  if (value == nullptr) {
    return std::nullopt;
  }
  const auto* number = std::get_if<base::JsonNumber>(&value->value);
  return number == nullptr ? std::nullopt : number->AsDouble();
}

bool FlagOf(const Json* value) {
  if (value == nullptr) {
    return false;
  }
  if (const auto* flag = std::get_if<bool>(&value->value)) {
    return *flag;
  }
  const std::optional<double> number = NumberOf(value);
  return number.has_value() && *number != 0;
}

bool IsName(std::string_view text) {
  if (text.empty() || text.size() > kMaxNameLength || text.front() < 'a' ||
      text.front() > 'z') {
    return false;
  }
  return std::ranges::all_of(text, [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
  });
}

bool Near(double first, double second) {
  return std::fabs(first - second) <= kEpsilon;
}

bool IsLinear(const Curve& curve) {
  return std::ranges::equal(curve, kLinear, Near);
}

struct Bezier {
  std::vector<std::array<double, 2>> vertices;
  std::vector<std::array<double, 2>> in;
  std::vector<std::array<double, 2>> out;
  bool closed = false;
};

struct Key {
  double time = 0;
  std::vector<double> value;
  std::optional<Bezier> shape;
  Curve curve = kLinear;
  bool hold = false;
};

struct Prop {
  bool present = false;
  bool animated = false;
  std::vector<double> value;
  std::optional<Bezier> shape;
  std::vector<Key> keys;
};

struct Series {
  std::vector<double> at;
  std::vector<std::vector<double>> numbers;
  std::vector<std::string> texts;
  std::vector<Curve> curves;
};

struct OutTrack {
  std::string target;
  std::string property;
  std::optional<std::array<double, 2>> origin;
  std::optional<int64_t> stop;
  Series series;
};

struct ShapeRef {
  std::string name;
  const Json* node = nullptr;
  std::string pointer;
};

struct Layer {
  std::string target;
  std::string name;
  std::string pointer;
  std::vector<ShapeRef> shapes;
};

class Importer {
 public:
  Importer(std::string_view file, LottieOptions options,
           const theme::Contract& contract,
           std::vector<theme::Diagnostic>& diagnostics)
      : file_(file),
        options_(std::move(options)),
        contract_(&contract),
        diagnostics_(&diagnostics) {}

  bool Run(std::string_view source, LottieImport& result) {
    const absl::StatusOr<Json> parsed = base::ParseJson(
        source, base::JsonLimits{.max_nesting = 64, .max_entries = 4000000});
    if (!parsed.ok()) {
      Error("lottie.json", "", "the file is not valid JSON");
      return false;
    }
    const Json::Object* root = ObjectOf(&*parsed);
    if (root == nullptr) {
      Error("lottie.json", "", "a Lottie file is a JSON object");
      return false;
    }
    if (!ReadComposition(*parsed)) {
      return false;
    }
    ScanExpressions(*parsed, "");
    const Json::Array* layers = ArrayOf(parsed->Find("layers"));
    if (layers == nullptr) {
      Error("lottie.layers", "/layers", "the file has no layers");
      return false;
    }
    for (size_t index = 0; index < layers->size(); ++index) {
      ReadLayer((*layers)[index], absl::StrCat("/layers/", index));
    }
    if (failed_) {
      return false;
    }
    if (tracks_.empty() && result_morphs_.empty()) {
      Error("lottie.empty", "",
            "nothing in the file animates a property that a theme can play");
      return false;
    }
    if (std::cmp_greater(tracks_.size(), contract_->max_tracks)) {
      Error("lottie.tracks", "",
            absl::StrCat("an animation has at most ", contract_->max_tracks,
                         " tracks, and the file makes ", tracks_.size()));
      return false;
    }
    Assemble(result);
    return true;
  }

 private:
  void Report(theme::Severity severity, std::string rule, std::string member,
              std::string message) {
    theme::Report(*diagnostics_, severity, std::move(rule), file_,
                  std::move(member), std::move(message));
  }

  void Error(std::string rule, std::string member, std::string message) {
    failed_ = true;
    Report(theme::Severity::kError, std::move(rule), std::move(member),
           std::move(message));
  }

  bool ReadComposition(const Json& root) {
    const std::optional<double> frame_rate = NumberOf(root.Find("fr"));
    const std::optional<double> in_point = NumberOf(root.Find("ip"));
    const std::optional<double> out_point = NumberOf(root.Find("op"));
    const std::optional<double> width = NumberOf(root.Find("w"));
    const std::optional<double> height = NumberOf(root.Find("h"));
    if (!frame_rate || !in_point || !out_point || !width || !height ||
        *frame_rate <= 0 || *out_point <= *in_point || *width <= 0 ||
        *height <= 0) {
      Error("lottie.composition", "",
            "the file needs a frame rate fr, in and out points ip and op with "
            "op after ip, and a size w and h");
      return false;
    }
    frame_rate_ = *frame_rate;
    in_point_ = *in_point;
    out_point_ = *out_point;
    width_ = *width;
    height_ = *height;
    const auto slot = contract_->animation_slots.find(options_.slot);
    if (slot == contract_->animation_slots.end()) {
      std::string names;
      for (const auto& entry : contract_->animation_slots) {
        absl::StrAppend(&names, names.empty() ? "" : ", ", entry.first);
      }
      Error("lottie.slot", "",
            absl::StrCat(options_.slot,
                         " is not an animation slot; the slots "
                         "are ",
                         names));
      return false;
    }
    slot_ = &slot->second;
    const int64_t duration =
        std::llround((out_point_ - in_point_) / frame_rate_ * 1000.0);
    const int64_t minimum = slot_->is_loop ? contract_->loop_min_ms : 1;
    const int64_t maximum =
        slot_->is_loop ? contract_->loop_max_ms : contract_->max_transition_ms;
    if (duration < minimum || duration > maximum) {
      Error("lottie.duration", "",
            absl::StrCat("the composition lasts ", duration, " ms; ",
                         options_.slot, " plays between ", minimum, " and ",
                         maximum, " ms"));
      return false;
    }
    duration_ms_ = duration;
    if (const Json* assets = root.Find("assets")) {
      const Json::Array* list = ArrayOf(assets);
      if (list != nullptr && !list->empty()) {
        Error("lottie.assets", "/assets",
              "images and precompositions are not supported");
      }
    }
    return true;
  }

  void ScanExpressions(const Json& value, const std::string& pointer) {
    if (const Json::Object* object = ObjectOf(&value)) {
      for (const base::JsonMember& member : *object) {
        const std::string child = absl::StrCat(pointer, "/", member.key);
        if ((member.key == "x" || member.key == "ix") &&
            StringOf(&member.value) != nullptr) {
          Error("lottie.expression", child,
                "an expression is not supported; bake it into keyframes");
          continue;
        }
        ScanExpressions(member.value, child);
      }
    } else if (const Json::Array* array = ArrayOf(&value)) {
      for (size_t index = 0; index < array->size(); ++index) {
        ScanExpressions((*array)[index], absl::StrCat(pointer, "/", index));
      }
    }
  }

  static std::string LayerKind(int64_t type) {
    switch (type) {
      case 0:
        return "precomposition layers";
      case 1:
        return "solid layers";
      case 2:
        return "image layers";
      case 3:
        return "null layers";
      case 5:
        return "text layers";
      case 6:
        return "audio layers";
      case 13:
        return "camera layers";
      default:
        return absl::StrCat("layers of type ", type);
    }
  }

  static std::optional<std::string> TargetFor(std::string_view name) {
    static const std::set<std::string_view> kWhole = {"icon", "items", "knob",
                                                      "track", "preview"};
    if (kWhole.contains(name)) {
      return std::string(name);
    }
    const size_t dot = name.find('.');
    if (dot != std::string_view::npos) {
      const std::string_view head = name.substr(0, dot);
      if ((head == "icon" || head == "decoration" || head == "region") &&
          IsName(name.substr(dot + 1))) {
        return std::string(name);
      }
      return std::nullopt;
    }
    if (IsName(name)) {
      return absl::StrCat("icon.", name);
    }
    return std::nullopt;
  }

  void ReadLayer(const Json& node, const std::string& pointer) {
    if (ObjectOf(&node) == nullptr) {
      Error("lottie.layer", pointer, "a layer is an object");
      return;
    }
    if (FlagOf(node.Find("hd"))) {
      return;
    }
    const std::optional<double> type = NumberOf(node.Find("ty"));
    if (!type.has_value() || *type != 4) {
      const bool is_known = type.has_value() && *type >= 0 && *type <= 100;
      Error("lottie.layer.type", pointer,
            absl::StrCat(
                LayerKind(is_known ? static_cast<int64_t>(*type) : -1),
                " are not supported; use shape layers"));
      return;
    }
    if (!CheckLayerFeatures(node, pointer)) {
      return;
    }
    Layer layer;
    layer.pointer = pointer;
    const std::string* name = StringOf(node.Find("nm"));
    const std::optional<std::string> target =
        name == nullptr ? std::nullopt : TargetFor(*name);
    if (!target.has_value()) {
      Error("lottie.layer.name", absl::StrCat(pointer, "/nm"),
            "a layer is named for what it animates: icon, items, knob, track, "
            "preview, region.<name>, decoration.<name>, or the id of a part "
            "of the icon, in lower case letters, digits and underscores");
      return;
    }
    layer.target = *target;
    layer.name = *name;
    if (!claimed_.insert(layer.target).second) {
      Error("lottie.layer.target", absl::StrCat(pointer, "/nm"),
            absl::StrCat("two layers animate ", layer.target));
      return;
    }
    ReadTransform(node.Find("ks"), layer);
    if (const Json::Array* shapes = ArrayOf(node.Find("shapes"))) {
      ReadItems(*shapes, absl::StrCat(pointer, "/shapes"), layer);
    }
    ReadMorph(layer);
  }

  bool CheckLayerFeatures(const Json& node, const std::string& pointer) {
    bool ok = true;
    const auto reject = [&](const char* rule, const char* member,
                            const char* message) {
      Error(rule, absl::StrCat(pointer, "/", member), message);
      ok = false;
    };
    if (const Json::Array* effects = ArrayOf(node.Find("ef"));
        effects != nullptr && !effects->empty()) {
      reject("lottie.effects", "ef", "layer effects are not supported");
    }
    if (FlagOf(node.Find("tt")) || FlagOf(node.Find("td")) ||
        node.Find("tp") != nullptr) {
      reject("lottie.matte", "tt", "mattes are not supported");
    }
    if (node.Find("tm") != nullptr) {
      reject("lottie.time_remap", "tm", "time remapping is not supported");
    }
    if (FlagOf(node.Find("hasMask")) ||
        (ArrayOf(node.Find("masksProperties")) != nullptr &&
         !ArrayOf(node.Find("masksProperties"))->empty())) {
      reject("lottie.mask", "masksProperties", "masks are not supported");
    }
    if (node.Find("parent") != nullptr) {
      reject("lottie.parent", "parent", "layer parenting is not supported");
    }
    const std::optional<double> start = NumberOf(node.Find("st"));
    if (start.has_value() && !Near(*start, 0)) {
      reject("lottie.layer.timing", "st",
             "a layer start time is not supported");
    }
    const std::optional<double> stretch = NumberOf(node.Find("sr"));
    if (stretch.has_value() && !Near(*stretch, 1)) {
      reject("lottie.layer.timing", "sr", "time stretch is not supported");
    }
    const std::optional<double> first = NumberOf(node.Find("ip"));
    const std::optional<double> last = NumberOf(node.Find("op"));
    if ((first.has_value() && *first > in_point_ + kEpsilon) ||
        (last.has_value() && *last < out_point_ - kEpsilon)) {
      reject("lottie.layer.timing", "ip",
             "a layer must last for the whole composition");
    }
    return ok;
  }

  static bool ReadNumbers(const Json& value, size_t dimensions,
                          std::vector<double>& out) {
    out.clear();
    if (const std::optional<double> number = NumberOf(&value);
        number.has_value() && dimensions == 1) {
      out.push_back(*number);
      return true;
    }
    const Json::Array* array = ArrayOf(&value);
    if (array == nullptr || array->size() < dimensions) {
      return false;
    }
    for (size_t index = 0; index < dimensions; ++index) {
      const std::optional<double> number = NumberOf(&(*array)[index]);
      if (!number.has_value()) {
        return false;
      }
      out.push_back(*number);
    }
    return true;
  }

  static bool ReadComponent(const Json* value, double& out) {
    if (const std::optional<double> number = NumberOf(value);
        number.has_value()) {
      out = *number;
      return true;
    }
    const Json::Array* array = ArrayOf(value);
    if (array == nullptr || array->empty()) {
      return false;
    }
    const std::optional<double> first = NumberOf(&array->front());
    if (!first.has_value()) {
      return false;
    }
    for (const Json& item : *array) {
      const std::optional<double> number = NumberOf(&item);
      if (!number.has_value() || !Near(*number, *first)) {
        return false;
      }
    }
    out = *first;
    return true;
  }

  bool ReadCurve(const Json& frame, const std::string& pointer, Key& key) {
    const Json::Object* out_handle = ObjectOf(frame.Find("o"));
    const Json::Object* in_handle = ObjectOf(frame.Find("i"));
    if (out_handle == nullptr || in_handle == nullptr) {
      return true;
    }
    Curve curve = kLinear;
    const Json* out_node = frame.Find("o");
    const Json* in_node = frame.Find("i");
    if (!ReadComponent(out_node->Find("x"), curve[0]) ||
        !ReadComponent(out_node->Find("y"), curve[1]) ||
        !ReadComponent(in_node->Find("x"), curve[2]) ||
        !ReadComponent(in_node->Find("y"), curve[3])) {
      Error("lottie.easing", pointer,
            "the easing handles are numbers, with one value for every "
            "dimension of the property");
      return false;
    }
    if (curve[0] < 0 || curve[0] > 1 || curve[2] < 0 || curve[2] > 1) {
      Error("lottie.easing", pointer,
            "the horizontal easing handles must lie between 0 and 1");
      return false;
    }
    key.curve = curve;
    return true;
  }

  static bool ReadShape(const Json& value, Bezier& shape) {
    const Json::Array* vertices = ArrayOf(value.Find("v"));
    const Json::Array* in = ArrayOf(value.Find("i"));
    const Json::Array* out = ArrayOf(value.Find("o"));
    if (vertices == nullptr || in == nullptr || out == nullptr ||
        vertices->size() != in->size() || vertices->size() != out->size() ||
        vertices->size() < 2) {
      return false;
    }
    shape = Bezier();
    shape.closed = FlagOf(value.Find("c"));
    const auto read = [&](const Json::Array& source,
                          std::vector<std::array<double, 2>>& target) {
      for (const Json& point : source) {
        std::vector<double> pair;
        if (!ReadNumbers(point, 2, pair)) {
          return false;
        }
        target.push_back({pair[0], pair[1]});
      }
      return true;
    };
    return read(*vertices, shape.vertices) && read(*in, shape.in) &&
           read(*out, shape.out);
  }

  bool ReadKeys(const Json::Array& frames, size_t dimensions, bool is_shape,
                const std::string& pointer, Prop& prop) {
    prop.animated = true;
    const Json* previous_end = nullptr;
    for (size_t index = 0; index < frames.size(); ++index) {
      const Json& frame = frames[index];
      const std::string here = absl::StrCat(pointer, "/k/", index);
      Key key;
      const std::optional<double> time = NumberOf(frame.Find("t"));
      if (ObjectOf(&frame) == nullptr || !time.has_value()) {
        Error("lottie.keyframe", here, "a keyframe has a time t");
        return false;
      }
      key.time = *time;
      const Json* start = frame.Find("s");
      if (start == nullptr) {
        start = previous_end;
      }
      if (start == nullptr) {
        Error("lottie.keyframe", here, "a keyframe has a start value s");
        return false;
      }
      if (is_shape) {
        const Json::Array* list = ArrayOf(start);
        Bezier shape;
        if (!ReadShape(
                list != nullptr && !list->empty() ? list->front() : *start,
                shape)) {
          Error("lottie.keyframe", here, "the keyframe has no valid path");
          return false;
        }
        key.shape = std::move(shape);
      } else if (!ReadNumbers(*start, dimensions, key.value)) {
        Error(
            "lottie.keyframe", here,
            absl::StrCat("the keyframe value needs ", dimensions, " numbers"));
        return false;
      }
      key.hold = FlagOf(frame.Find("h"));
      if (!ReadCurve(frame, here, key)) {
        return false;
      }
      previous_end = frame.Find("e");
      prop.keys.push_back(std::move(key));
    }
    return true;
  }

  bool ReadProp(const Json* node, size_t dimensions, bool is_shape,
                const std::string& pointer, Prop& prop) {
    if (node == nullptr) {
      return true;
    }
    const Json* value = node->Find("k");
    if (ObjectOf(node) == nullptr || value == nullptr) {
      Error("lottie.property", pointer, "the property has no value k");
      return false;
    }
    prop.present = true;
    const Json::Array* frames = ArrayOf(value);
    if (frames != nullptr && !frames->empty() &&
        ObjectOf(&frames->front()) != nullptr &&
        frames->front().Find("t") != nullptr) {
      return ReadKeys(*frames, dimensions, is_shape, pointer, prop);
    }
    if (is_shape) {
      Bezier shape;
      if (!ReadShape(*value, shape)) {
        Error("lottie.property", pointer, "the path is not valid");
        return false;
      }
      prop.shape = std::move(shape);
      return true;
    }
    if (!ReadNumbers(*value, dimensions, prop.value)) {
      Error("lottie.property", pointer,
            absl::StrCat("the value needs ", dimensions, " numbers"));
      return false;
    }
    return true;
  }

  bool Normalise(Prop& prop, const std::string& pointer) {
    std::vector<Key>& keys = prop.keys;
    if (keys.size() < 2) {
      Error("lottie.keyframe", pointer,
            "an animated property needs at least two keyframes");
      return false;
    }
    for (size_t index = 0; index < keys.size(); ++index) {
      if (index > 0 && keys[index].time <= keys[index - 1].time + kEpsilon) {
        Error("lottie.keyframe", pointer,
              "keyframe times must increase from one keyframe to the next");
        return false;
      }
      if (keys[index].time < in_point_ - kEpsilon ||
          keys[index].time > out_point_ + kEpsilon) {
        Error("lottie.keyframe", pointer,
              "a keyframe lies outside the composition's in and out points");
        return false;
      }
      if (keys[index].hold && index + 1 < keys.size()) {
        Error("lottie.keyframe.hold", pointer,
              "hold keyframes are not supported");
        return false;
      }
    }
    if (keys.front().time > in_point_ + kEpsilon) {
      Key lead = keys.front();
      lead.time = in_point_;
      lead.curve = kLinear;
      keys.insert(keys.begin(), std::move(lead));
    }
    if (keys.back().time < out_point_ - kEpsilon) {
      Key tail = keys.back();
      tail.time = out_point_;
      tail.curve = kLinear;
      keys.back().curve = kLinear;
      keys.push_back(std::move(tail));
    }
    return true;
  }

  [[nodiscard]] double Offset(double frame) const {
    return std::clamp((frame - in_point_) / (out_point_ - in_point_), 0.0, 1.0);
  }

  template <typename Convert>
  bool NumericSeries(Prop& prop, const std::string& pointer,
                     const Convert& convert, Series& series) {
    if (!Normalise(prop, pointer)) {
      return false;
    }
    for (const Key& key : prop.keys) {
      series.at.push_back(Offset(key.time));
      series.numbers.push_back(convert(key.value));
      series.curves.push_back(key.curve);
    }
    return true;
  }

  static bool IsConstant(const Series& series) {
    for (size_t index = 1; index < series.numbers.size(); ++index) {
      const std::vector<double>& first = series.numbers.front();
      const std::vector<double>& other = series.numbers[index];
      for (size_t axis = 0; axis < first.size(); ++axis) {
        if (!Near(first[axis], other[axis])) {
          return false;
        }
      }
    }
    for (size_t index = 1; index < series.texts.size(); ++index) {
      if (series.texts[index] != series.texts.front()) {
        return false;
      }
    }
    return true;
  }

  void AddTrack(const Layer& layer, const std::string& property, Series series,
                const std::string& pointer,
                std::optional<std::array<double, 2>> origin = std::nullopt,
                std::optional<int64_t> stop = std::nullopt) {
    if (failed_ || IsConstant(series)) {
      return;
    }
    if (std::cmp_greater(series.at.size(), contract_->max_keyframes)) {
      Error("lottie.keyframe.count", pointer,
            absl::StrCat("a track has at most ", contract_->max_keyframes,
                         " keyframes, and this one needs ", series.at.size()));
      return;
    }
    for (size_t index = 0; index + 1 < series.curves.size(); ++index) {
      const Curve& curve = series.curves[index];
      if (curve[0] < 0 || curve[0] > 1 || curve[2] < 0 || curve[2] > 1) {
        Error("lottie.easing", pointer,
              "the horizontal easing handles must lie between 0 and 1");
        return;
      }
    }
    const std::string identity =
        absl::StrCat(layer.target, "|", property, "|", stop.value_or(-1));
    if (!tracks_seen_.insert(identity).second) {
      Error("lottie.track.duplicate", pointer,
            absl::StrCat("two animated shapes in one layer both animate ",
                         property, " of ", layer.target));
      return;
    }
    tracks_.push_back(OutTrack{.target = layer.target,
                               .property = property,
                               .origin = origin,
                               .stop = stop,
                               .series = std::move(series)});
  }

  bool ReadOrigin(const std::vector<double>& rest, const std::string& pointer,
                  std::optional<std::array<double, 2>>& origin) {
    const std::array<double, 2> pivot = {rest[0] / width_, rest[1] / height_};
    if (Near(pivot[0], 0.5) && Near(pivot[1], 0.5)) {
      return true;
    }
    if (pivot[0] < 0 || pivot[0] > 1 || pivot[1] < 0 || pivot[1] > 1) {
      Error("lottie.origin", pointer,
            "the layer turns about a point outside the composition");
      return false;
    }
    origin = pivot;
    return true;
  }

  template <typename Convert>
  void AddNumeric(const Layer& layer, Prop& prop, const std::string& pointer,
                  const char* property,
                  std::optional<std::array<double, 2>> origin,
                  const Convert& convert) {
    if (!prop.animated) {
      return;
    }
    Series series;
    if (NumericSeries(prop, pointer, convert, series)) {
      AddTrack(layer, property, std::move(series), pointer, origin);
    }
  }

  void ReadTransform(const Json* node, Layer& layer) {
    if (node == nullptr) {
      return;
    }
    const std::string pointer = absl::StrCat(layer.pointer, "/ks");
    if (const Json* position = node->Find("p");
        position != nullptr && FlagOf(position->Find("s"))) {
      Error("lottie.position.split", absl::StrCat(pointer, "/p"),
            "position with separate dimensions is not supported");
      return;
    }
    Prop opacity;
    Prop rotation;
    Prop scale;
    Prop position;
    if (!ReadProp(node->Find("o"), 1, false, pointer + "/o", opacity) ||
        !ReadProp(node->Find("r"), 1, false, pointer + "/r", rotation) ||
        !ReadProp(node->Find("s"), 2, false, pointer + "/s", scale) ||
        !ReadProp(node->Find("p"), 2, false, pointer + "/p", position)) {
      return;
    }
    std::optional<std::array<double, 2>> origin;
    std::vector<double> rest;
    if (position.present) {
      rest = position.animated ? position.keys.back().value : position.value;
      if (!ReadOrigin(rest, pointer + "/p", origin)) {
        return;
      }
    }
    AddNumeric(layer, opacity, pointer + "/o", "opacity", std::nullopt,
               [](const std::vector<double>& v) {
                 return std::vector<double>{std::clamp(v[0] / 100.0, 0.0, 1.0)};
               });
    AddNumeric(
        layer, rotation, pointer + "/r", "rotate", origin,
        [](const std::vector<double>& v) { return std::vector<double>{v[0]}; });
    AddNumeric(layer, scale, pointer + "/s", "scale", origin,
               [](const std::vector<double>& v) {
                 return std::vector<double>{v[0] / 100.0, v[1] / 100.0};
               });
    const double width = width_;
    const double height = height_;
    const std::vector<double>& end = rest;
    AddNumeric(layer, position, pointer + "/p", "translate", std::nullopt,
               [&](const std::vector<double>& v) {
                 return std::vector<double>{(v[0] - end[0]) / width,
                                            (v[1] - end[1]) / height};
               });
  }

  static bool IsAnimated(const Json* node) {
    if (ObjectOf(node) == nullptr) {
      return false;
    }
    if (FlagOf(node->Find("a"))) {
      return true;
    }
    const Json::Array* frames = ArrayOf(node->Find("k"));
    return frames != nullptr && !frames->empty() &&
           ObjectOf(&frames->front()) != nullptr &&
           frames->front().Find("t") != nullptr;
  }

  static bool AnyAnimated(const Json& item) {
    const Json::Object* members = ObjectOf(&item);
    if (members == nullptr) {
      return false;
    }
    return std::ranges::any_of(*members, [](const base::JsonMember& member) {
      return IsAnimated(&member.value);
    });
  }

  void ReadItems(const Json::Array& items, const std::string& pointer,
                 Layer& layer) {
    for (size_t index = 0; index < items.size(); ++index) {
      const Json& item = items[index];
      const std::string here = absl::StrCat(pointer, "/", index);
      const std::string* type = StringOf(item.Find("ty"));
      if (type == nullptr) {
        Error("lottie.shape", here, "a shape item has a type ty");
        continue;
      }
      if (!FlagOf(item.Find("hd"))) {
        ReadItem(*type, item, here, layer);
      }
    }
  }

  void ReadItem(const std::string& type, const Json& item,
                const std::string& here, Layer& layer) {
    if (type == "gr") {
      if (const Json::Array* children = ArrayOf(item.Find("it"))) {
        ReadItems(*children, here + "/it", layer);
      }
    } else if (type == "tr") {
      if (AnyAnimated(item)) {
        Error("lottie.group.transform", here,
              "an animated group transform is not supported; animate the "
              "layer's own transform");
      }
    } else if (type == "sh") {
      const std::string* name = StringOf(item.Find("nm"));
      layer.shapes.push_back(ShapeRef{.name = name == nullptr ? "" : *name,
                                      .node = item.Find("ks"),
                                      .pointer = here + "/ks"});
    } else if (type == "rc" || type == "el" || type == "sr") {
      if (AnyAnimated(item)) {
        Error("lottie.shape.geometry", here,
              "animated rectangles, ellipses and stars are not supported; "
              "use path keyframes");
      }
    } else if (type == "fl" || type == "st") {
      ReadPaint(item, here, type == "fl" ? "fill" : "stroke", layer);
    } else if (type == "gf" || type == "gs") {
      ReadGradient(item, here, layer);
    } else if (type == "tm") {
      ReadTrim(item, here, layer);
    } else if (type != "rd" && type != "no") {
      Error("lottie.shape", here,
            absl::StrCat("shape items of type ", type, " are not supported"));
    }
  }

  static std::string Hex(double red, double green, double blue) {
    static constexpr std::string_view kDigits = "0123456789abcdef";
    std::string text = "#";
    for (const double channel : {red, green, blue}) {
      const auto byte = static_cast<size_t>(
          std::llround(std::clamp(channel, 0.0, 1.0) * 255.0));
      text.push_back(kDigits[byte / 16]);
      text.push_back(kDigits[byte % 16]);
    }
    return text;
  }

  std::string Token(double red, double green, double blue,
                    const std::string& pointer) {
    std::string hex = Hex(red, green, blue);
    const auto found = options_.colours.find(hex);
    if (found != options_.colours.end()) {
      return found->second;
    }
    if (reported_.insert(hex).second) {
      Error("lottie.colour", pointer,
            absl::StrCat("the colour ", hex, " has no token; pass --colour ",
                         hex, "={color.name} to map it"));
    }
    return hex;
  }

  void ReadPaint(const Json& item, const std::string& pointer,
                 const std::string& property, const Layer& layer) {
    if (IsAnimated(item.Find("o"))) {
      Error("lottie.shape.opacity", pointer + "/o",
            "an animated fill or stroke opacity is not supported; animate "
            "the layer's opacity");
    }
    if (IsAnimated(item.Find("w"))) {
      Error("lottie.shape.width", pointer + "/w",
            "an animated stroke width is not supported");
    }
    Prop colour;
    if (!ReadProp(item.Find("c"), 3, false, pointer + "/c", colour) ||
        !colour.animated || !Normalise(colour, pointer + "/c")) {
      return;
    }
    Series series;
    for (const Key& key : colour.keys) {
      series.at.push_back(Offset(key.time));
      series.curves.push_back(key.curve);
      series.texts.push_back(
          Token(key.value[0], key.value[1], key.value[2], pointer + "/c"));
    }
    AddTrack(layer, property, std::move(series), pointer + "/c");
  }

  void ReadGradient(const Json& item, const std::string& pointer,
                    const Layer& layer) {
    for (const char* member : {"s", "e", "h", "a", "w", "o"}) {
      if (IsAnimated(item.Find(member))) {
        Error("lottie.gradient.geometry", absl::StrCat(pointer, "/", member),
              "only the colours and offsets of gradient stops can animate");
      }
    }
    const Json* gradient = item.Find("g");
    const std::optional<double> count =
        NumberOf(gradient == nullptr ? nullptr : gradient->Find("p"));
    if (!count.has_value() || *count < 1 ||
        *count > static_cast<double>(kMaxLottieBytes)) {
      Error("lottie.gradient", pointer + "/g", "the gradient has no stops");
      return;
    }
    const auto stops = static_cast<size_t>(*count);
    Prop prop;
    if (!ReadProp(gradient->Find("k"), stops * 4, false, pointer + "/g/k",
                  prop) ||
        !prop.animated || !Normalise(prop, pointer + "/g/k")) {
      return;
    }
    for (size_t stop = 0; stop < stops; ++stop) {
      const size_t base = stop * 4;
      Series colours;
      Series offsets;
      for (const Key& key : prop.keys) {
        colours.at.push_back(Offset(key.time));
        colours.curves.push_back(key.curve);
        colours.texts.push_back(Token(key.value[base + 1], key.value[base + 2],
                                      key.value[base + 3], pointer + "/g/k"));
        offsets.at.push_back(Offset(key.time));
        offsets.curves.push_back(key.curve);
        offsets.numbers.push_back({std::clamp(key.value[base], 0.0, 1.0)});
      }
      AddTrack(layer, "stop_color", std::move(colours), pointer + "/g/k",
               std::nullopt, static_cast<int64_t>(stop));
      AddTrack(layer, "stop_offset", std::move(offsets), pointer + "/g/k",
               std::nullopt, static_cast<int64_t>(stop));
    }
  }

  static bool SameTiming(const std::vector<Key>& first,
                         const std::vector<Key>& second) {
    if (first.size() != second.size()) {
      return false;
    }
    for (size_t index = 0; index < first.size(); ++index) {
      if (!Near(first[index].time, second[index].time)) {
        return false;
      }
      if (index + 1 < first.size() &&
          !std::ranges::equal(first[index].curve, second[index].curve, Near)) {
        return false;
      }
    }
    return true;
  }

  bool NormaliseAnimated(Prop& prop, const std::string& pointer) {
    return !prop.animated || Normalise(prop, pointer);
  }

  [[nodiscard]] Series TrimSeries(const Prop& start, const Prop& end) const {
    const std::vector<Key>& keys = start.animated ? start.keys : end.keys;
    Series series;
    for (size_t index = 0; index < keys.size(); ++index) {
      const double from =
          start.animated ? start.keys[index].value[0] : start.value[0];
      const double to = end.animated ? end.keys[index].value[0] : end.value[0];
      series.at.push_back(Offset(keys[index].time));
      series.curves.push_back(keys[index].curve);
      series.numbers.push_back({std::clamp(from / 100.0, 0.0, 1.0),
                                std::clamp(to / 100.0, 0.0, 1.0)});
    }
    return series;
  }

  void ReadTrim(const Json& item, const std::string& pointer,
                const Layer& layer) {
    Prop start;
    Prop end;
    Prop offset;
    if (!ReadProp(item.Find("s"), 1, false, pointer + "/s", start) ||
        !ReadProp(item.Find("e"), 1, false, pointer + "/e", end) ||
        !ReadProp(item.Find("o"), 1, false, pointer + "/o", offset)) {
      return;
    }
    if (offset.animated || (offset.present && !Near(offset.value[0], 0))) {
      Error("lottie.trim.offset", pointer + "/o",
            "a trim offset is not supported");
      return;
    }
    if (!start.animated && !end.animated) {
      return;
    }
    if (!start.present || !end.present) {
      Error("lottie.trim", pointer, "a trim needs a start s and an end e");
      return;
    }
    if (!NormaliseAnimated(start, pointer + "/s") ||
        !NormaliseAnimated(end, pointer + "/e")) {
      return;
    }
    if (start.animated && end.animated && !SameTiming(start.keys, end.keys)) {
      Error("lottie.trim.keyframes", pointer,
            "the start and the end of a trim must share keyframe times and "
            "easing");
      return;
    }
    AddTrack(layer, "trim", TrimSeries(start, end), pointer);
  }

  static std::string PathData(const Bezier& shape) {
    const auto point = [](const std::array<double, 2>& value) {
      return absl::StrCat(FormatNumber(value[0], 4), " ",
                          FormatNumber(value[1], 4));
    };
    const auto add = [&](const std::array<double, 2>& base,
                         const std::array<double, 2>& delta) {
      return std::array<double, 2>{base[0] + delta[0], base[1] + delta[1]};
    };
    std::string data = absl::StrCat("M ", point(shape.vertices.front()));
    const size_t count = shape.vertices.size();
    for (size_t index = 1; index < count; ++index) {
      absl::StrAppend(
          &data, " C ",
          point(add(shape.vertices[index - 1], shape.out[index - 1])), " ",
          point(add(shape.vertices[index], shape.in[index])), " ",
          point(shape.vertices[index]));
    }
    if (shape.closed) {
      absl::StrAppend(
          &data, " C ",
          point(add(shape.vertices[count - 1], shape.out[count - 1])), " ",
          point(add(shape.vertices.front(), shape.in.front())), " ",
          point(shape.vertices.front()), " Z");
    }
    return data;
  }

  std::optional<std::vector<std::string>> StateNames(const Layer& layer,
                                                     size_t states) {
    std::vector<std::string> names(states);
    const bool reversible =
        slot_->icons.size() == 2 && slot_->direction == "reversible";
    const bool volume = options_.slot == "volume";
    if (volume && states != 2) {
      Error("lottie.path.states", layer.pointer,
            "volume morphs from one icon to the next with two keyframes");
      return std::nullopt;
    }
    for (size_t index = 0; index < states; ++index) {
      if (volume) {
        names[index] = index == 0 ? "from" : "to";
      } else if (reversible && index == 0) {
        names[index] = slot_->icons.front();
      } else if (reversible && index + 1 == states) {
        names[index] = slot_->icons.back();
      } else {
        names[index] = absl::StrCat("morph_", layer.name, "_", index);
        if (names[index].size() > kMaxNameLength) {
          Error("lottie.path.name", layer.pointer + "/nm",
                "the layer name is too long to name its morph states");
          return std::nullopt;
        }
      }
    }
    return names;
  }

  struct Outline {
    Prop prop;
    std::string name;
  };

  std::vector<Outline> ReadOutlines(const Layer& layer) {
    std::vector<Outline> outlines;
    bool animated = false;
    for (const ShapeRef& shape : layer.shapes) {
      Outline outline;
      outline.name = shape.name;
      if (!ReadProp(shape.node, 0, true, shape.pointer, outline.prop)) {
        return {};
      }
      if (!outline.prop.present) {
        Error("lottie.path", shape.pointer, "the path has no value");
        return {};
      }
      animated = animated || outline.prop.animated;
      outlines.push_back(std::move(outline));
    }
    if (!animated) {
      return {};
    }
    for (Outline& outline : outlines) {
      if (!IsName(outline.name)) {
        Error("lottie.path.name", layer.pointer,
              "every path of a morphing layer is named with the id of its "
              "part, in lower case letters, digits and underscores");
        return {};
      }
      if (outline.prop.animated && !Normalise(outline.prop, layer.pointer)) {
        return {};
      }
    }
    return outlines;
  }

  bool ShareTiming(const Layer& layer, const std::vector<Outline>& outlines,
                   const Outline& lead) {
    const bool shared =
        std::ranges::all_of(outlines, [&](const Outline& outline) {
          return !outline.prop.animated ||
                 SameTiming(lead.prop.keys, outline.prop.keys);
        });
    if (!shared) {
      Error("lottie.path.keyframes", layer.pointer,
            "the paths of a layer must share keyframe times and easing");
    }
    return shared;
  }

  static const Bezier* ShapeAt(const Prop& prop, size_t state) {
    const std::optional<Bezier>& shape =
        prop.animated ? prop.keys[state].shape : prop.shape;
    return shape.has_value() ? &*shape : nullptr;
  }

  bool BuildFrames(const Layer& layer, const std::vector<Outline>& outlines,
                   size_t states, std::vector<std::vector<Bezier>>& frames) {
    frames.assign(states, {});
    for (size_t state = 0; state < states; ++state) {
      for (const Outline& outline : outlines) {
        const Bezier* shape = ShapeAt(outline.prop, state);
        if (shape == nullptr) {
          Error("lottie.path", layer.pointer, "the path has no value");
          return false;
        }
        if (state > 0) {
          const Bezier& first = frames.front()[frames[state].size()];
          if (shape->vertices.size() != first.vertices.size() ||
              shape->closed != first.closed) {
            Error("lottie.path.topology", layer.pointer,
                  absl::StrCat("the path ", outline.name,
                               " changes its number of points or whether it "
                               "is closed, so it cannot morph"));
            return false;
          }
        }
        frames[state].push_back(*shape);
      }
    }
    return true;
  }

  [[nodiscard]] std::string OutlineSvg(const std::vector<Outline>& outlines,
                                       const std::vector<Bezier>& frame) const {
    std::string svg =
        absl::StrCat("<svg viewBox=\"0 0 ", FormatNumber(width_, 4), " ",
                     FormatNumber(height_, 4), "\">");
    for (size_t part = 0; part < outlines.size(); ++part) {
      absl::StrAppend(&svg, "<path id=\"", outlines[part].name, "\" d=\"",
                      PathData(frame[part]), "\"/>");
    }
    absl::StrAppend(&svg, "</svg>");
    return svg;
  }

  void ReadMorph(const Layer& layer) {
    if (failed_) {
      return;
    }
    const std::vector<Outline> outlines = ReadOutlines(layer);
    const auto lead = std::ranges::find_if(
        outlines, [](const Outline& outline) { return outline.prop.animated; });
    if (lead == outlines.end() || !ShareTiming(layer, outlines, *lead)) {
      return;
    }
    const size_t states = lead->prop.keys.size();
    std::vector<std::vector<Bezier>> frames;
    if (!BuildFrames(layer, outlines, states, frames)) {
      return;
    }
    const std::optional<std::vector<std::string>> names =
        StateNames(layer, states);
    if (!names.has_value()) {
      return;
    }
    if (std::cmp_greater(states, contract_->max_keyframes)) {
      Error("lottie.keyframe.count", layer.pointer,
            absl::StrCat("a track has at most ", contract_->max_keyframes,
                         " keyframes, and this one needs ", states));
      return;
    }
    const std::string identity = absl::StrCat(layer.target, "|path|-1");
    if (!tracks_seen_.insert(identity).second) {
      Error("lottie.track.duplicate", layer.pointer,
            absl::StrCat("path is animated twice for ", layer.target));
      return;
    }
    Morph morph;
    morph.layer = layer;
    for (size_t state = 0; state < states; ++state) {
      morph.series.at.push_back(Offset(lead->prop.keys[state].time));
      morph.series.curves.push_back(lead->prop.keys[state].curve);
      morph.series.texts.push_back((*names)[state]);
      if ((*names)[state].starts_with("morph_")) {
        morph.files.emplace_back((*names)[state],
                                 OutlineSvg(outlines, frames[state]));
      }
    }
    result_morphs_.push_back(std::move(morph));
  }

  struct Morph {
    Layer layer;
    Series series;
    std::vector<std::pair<std::string, std::string>> files;
  };

  static Json KeyframesJson(const Series& series, bool text, bool pair) {
    Json::Array keyframes;
    for (size_t index = 0; index < series.at.size(); ++index) {
      Json::Object keyframe;
      Put(keyframe, "at", Number(series.at[index]));
      if (text) {
        Put(keyframe, "value", Text(series.texts[index]));
      } else if (pair) {
        Put(keyframe, "value", NumberArray(series.numbers[index]));
      } else {
        Put(keyframe, "value", Number(series.numbers[index].front()));
      }
      if (index + 1 < series.at.size()) {
        const Curve& curve = series.curves[index];
        if (IsLinear(curve)) {
          Put(keyframe, "easing", Text("linear"));
        } else {
          Put(keyframe, "easing",
              NumberArray(std::vector<double>(curve.begin(), curve.end())));
        }
      }
      keyframes.push_back(Json{std::move(keyframe)});
    }
    return Json{std::move(keyframes)};
  }

  void Assemble(LottieImport& result) {
    Json::Array tracks;
    for (const OutTrack& track : tracks_) {
      Json::Object entry;
      Put(entry, "target", Text(track.target));
      Put(entry, "property", Text(track.property));
      if (track.origin.has_value()) {
        Put(entry, "origin",
            NumberArray({(*track.origin)[0], (*track.origin)[1]}));
      }
      if (track.stop.has_value()) {
        Put(entry, "stop",
            Json{base::JsonNumber::FromLiteral(absl::StrCat(*track.stop))
                     .value_or(base::JsonNumber())});
      }
      const bool text = !track.series.texts.empty();
      const bool pair = !text && track.series.numbers.front().size() > 1;
      Put(entry, "keyframes", KeyframesJson(track.series, text, pair));
      tracks.push_back(Json{std::move(entry)});
    }
    for (const Morph& morph : result_morphs_) {
      Json::Object entry;
      Put(entry, "target", Text(morph.layer.target));
      Put(entry, "property", Text("path"));
      Put(entry, "keyframes", KeyframesJson(morph.series, true, false));
      tracks.push_back(Json{std::move(entry)});
      for (const auto& [name, svg] : morph.files) {
        const std::string path = absl::StrCat("decorations/", name, ".svg");
        result.decorations[name] = path;
        result.files[path] = svg;
      }
    }
    Json::Object animation;
    Put(animation, "duration_ms",
        Json{base::JsonNumber::FromLiteral(absl::StrCat(duration_ms_))
                 .value_or(base::JsonNumber())});
    Put(animation, "tracks", Json{std::move(tracks)});
    result.animation = Json{std::move(animation)};
  }

  std::string file_;
  LottieOptions options_;
  const theme::Contract* contract_;
  std::vector<theme::Diagnostic>* diagnostics_;
  const theme::AnimationSlot* slot_ = nullptr;
  bool failed_ = false;
  double frame_rate_ = 0;
  double in_point_ = 0;
  double out_point_ = 0;
  double width_ = 0;
  double height_ = 0;
  int64_t duration_ms_ = 0;
  std::set<std::string> claimed_;
  std::set<std::string> tracks_seen_;
  std::set<std::string> reported_;
  std::vector<OutTrack> tracks_;
  std::vector<Morph> result_morphs_;
};

}

bool ImportLottie(std::string_view source, std::string_view file_name,
                  const LottieOptions& options,
                  const umbra::theme::Contract& contract, LottieImport& result,
                  std::vector<umbra::theme::Diagnostic>& diagnostics) {
  Importer importer(file_name, options, contract, diagnostics);
  return importer.Run(source, result);
}

}
