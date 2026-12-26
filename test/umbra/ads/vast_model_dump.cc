#include <cstddef>
#include <cstdint>
#include <exception>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "tools/path_validation.h"
#include "umbra/ads/vast_parser.h"
#include "umbra/base/json.h"

namespace {

using umbra::base::JsonNumber;
using umbra::base::JsonValue;

JsonValue Text(const std::string& value) { return {.value = value}; }

JsonValue Flag(bool value) { return {.value = value}; }

JsonValue Whole(std::uint64_t value) {
  return {.value = JsonNumber::FromLiteral(std::to_string(value))
                       .value_or(JsonNumber{})};
}

template <typename Number>
JsonValue Optional(const std::optional<Number>& value) {
  return value ? Whole(*value) : JsonValue{.value = nullptr};
}

JsonValue OptionalText(const std::optional<std::string>& value) {
  return value ? Text(*value) : JsonValue{.value = nullptr};
}

template <typename Item, typename Convert>
JsonValue List(const std::vector<Item>& items, Convert convert) {
  JsonValue::Array array;
  array.reserve(items.size());
  for (const Item& item : items) {
    array.push_back(convert(item));
  }
  return {.value = std::move(array)};
}

JsonValue Strings(const std::vector<std::string>& items) {
  return List(items, Text);
}

JsonValue Tracking(const umbra::ads::VastTrackingEvent& event) {
  return {.value = JsonValue::Object{{"event", Text(event.event)},
                                     {"url", Text(event.url)},
                                     {"offset", Text(event.offset)}}};
}

JsonValue MediaFile(const umbra::ads::VastMediaFile& file) {
  return {.value = JsonValue::Object{
              {"url", Text(file.url)},
              {"delivery", Text(file.delivery)},
              {"type", Text(file.type)},
              {"codec", Text(file.codec)},
              {"bitrateBps", Optional(file.bitrate_bps)},
              {"width", Optional(file.width)},
              {"height", Optional(file.height)},
              {"apiFramework", Text(file.api_framework)},
              {"scalable", Flag(file.scalable)},
              {"maintainAspectRatio", Flag(file.maintain_aspect_ratio)},
              {"mezzanine", Flag(file.mezzanine)}}};
}

JsonValue Creative(const umbra::ads::VastCreative& creative) {
  return {.value = JsonValue::Object{
              {"id", Text(creative.id)},
              {"adId", Text(creative.ad_id)},
              {"sequence", Optional(creative.sequence)},
              {"mediaFiles", List(creative.media_files, MediaFile)},
              {"trackingEvents", List(creative.tracking_events, Tracking)},
              {"clickThroughUrls", Strings(creative.click_through_urls)},
              {"clickTrackingUrls", Strings(creative.click_tracking_urls)},
              {"duration", OptionalText(creative.duration)},
              {"skipOffset", OptionalText(creative.skip_offset)}}};
}

JsonValue Verification(const umbra::ads::VastVerification& verification) {
  return {.value = JsonValue::Object{
              {"vendor", Text(verification.vendor)},
              {"resource", Text(verification.resource)},
              {"javaScriptResource", Text(verification.java_script_resource)},
              {"trackingEvents", Strings(verification.tracking_events)},
              {"parameters", Strings(verification.parameters)},
              {"notExecutedReason", Whole(verification.not_executed_reason)}}};
}

JsonValue UniversalAdId(const umbra::ads::VastUniversalAdId& id) {
  return {.value = JsonValue::Object{{"id", Text(id.id)},
                                     {"registry", Text(id.registry)}}};
}

JsonValue Ad(const umbra::ads::VastAd& ad) {
  return {.value = JsonValue::Object{
              {"id", Text(ad.id)},
              {"sequence", Optional(ad.sequence)},
              {"adType", Text(ad.ad_type)},
              {"wrapper", Flag(ad.is_wrapper)},
              {"followAdditionalWrappers", Flag(ad.follow_additional_wrappers)},
              {"allowMultipleAds", Flag(ad.allow_multiple_ads)},
              {"fallbackOnNoAd", Flag(ad.fallback_on_no_ad)},
              {"wrapperUri", Text(ad.wrapper_uri)},
              {"impressions", Strings(ad.impressions)},
              {"errorUrls", Strings(ad.error_urls)},
              {"creatives", List(ad.creatives, Creative)},
              {"universalAdIds", List(ad.universal_ad_ids, UniversalAdId)},
              {"verifications", List(ad.verifications, Verification)},
              {"extensionsXml", Strings(ad.extensions_xml)}}};
}

int Dump(std::string_view directory, std::string_view name) {
  const auto path = lux::tools::ValidatePath(name, false, directory);
  std::ifstream input(path, std::ios::binary);
  if (!input) {
    std::cerr << "cannot read " << path << '\n';
    return 2;
  }
  const std::string xml{std::istreambuf_iterator<char>(input),
                        std::istreambuf_iterator<char>()};
  const auto document = umbra::ads::ParseVast(xml);
  if (!document.ok()) {
    std::cerr << document.status().message() << '\n';
    return 1;
  }
  const JsonValue model{
      .value = JsonValue::Object{{"version", Text(document->version)},
                                 {"ads", List(document->ads, Ad)}}};
  const auto json = umbra::base::SerializeCanonicalJson(model);
  if (!json.ok()) {
    std::cerr << json.status().message() << '\n';
    return 1;
  }
  std::cout << *json << '\n';
  return 0;
}

}

int main(int argc, char** argv) {
  const std::span<char*> arguments(argv, static_cast<std::size_t>(argc));
  if (arguments.size() != 3) {
    std::cerr << "usage: vast_model_dump DIRECTORY FILE\n";
    return 2;
  }
  try {
    return Dump(arguments[1], arguments[2]);
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 2;
  }
}
