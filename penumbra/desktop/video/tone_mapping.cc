#include "penumbra/desktop/video/tone_mapping.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "penumbra/desktop/video/overlay_frame.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::desktop {
namespace {

constexpr uint8_t kTransferPq = 16;
constexpr uint8_t kTransferHlg = 18;

constexpr double kPqM1 = 2610.0 / 16384.0;
constexpr double kPqM2 = 2523.0 / 4096.0 * 128.0;
constexpr double kPqC1 = 3424.0 / 4096.0;
constexpr double kPqC2 = 2413.0 / 4096.0 * 32.0;
constexpr double kPqC3 = 2392.0 / 4096.0 * 32.0;

constexpr double kHlgA = 0.17883277;
constexpr double kHlgB = 1.0 - (4.0 * kHlgA);
constexpr double kHlgC = 0.55991073;

constexpr double kMetadataNitsScale = 0.0001;
constexpr double kDefaultPqPeakNits = 1000.0;

constexpr double kBt1886Gamma = 2.4;
constexpr float kTransferPqMode = 1.0F;
constexpr float kTransferHlgMode = 2.0F;
constexpr float kPqOutputMode = 2.0F;
constexpr float kExtendedLinearOutputMode = 3.0F;
constexpr float kHdr10SceneOutputMode = 4.0F;

constexpr double kSrgbLinearLimit = 0.04045;
constexpr double kSrgbLinearSlope = 12.92;
constexpr double kSrgbOffset = 0.055;
constexpr double kSrgbGamma = 2.4;

constexpr std::array<double, 3> kBt2020Luma = {0.2627, 0.6780, 0.0593};

constexpr std::array<std::array<double, 3>, 3> kBt2020ToBt709 = {{
    {1.66049100, -0.58764114, -0.07284986},
    {-0.12455047, 1.13289990, -0.00834942},
    {-0.01815076, -0.10057890, 1.11872966},
}};

constexpr std::array<std::array<double, 3>, 3> kBt709ToBt2020 = {{
    {0.62740390, 0.32928304, 0.04331307},
    {0.06909729, 0.91954040, 0.01136232},
    {0.01639144, 0.08801331, 0.89559525},
}};

LinearRgb Transform(const std::array<std::array<double, 3>, 3>& matrix,
                    const LinearRgb& linear) {
  LinearRgb result{};
  for (size_t row = 0; row < 3; ++row) {
    for (size_t column = 0; column < 3; ++column) {
      result.at(row) += matrix.at(row).at(column) * linear.at(column);
    }
  }
  return result;
}

LinearRgb Multiply(const std::array<std::array<double, 3>, 3>& matrix,
                   const LinearRgb& linear) {
  LinearRgb result = Transform(matrix, linear);
  for (double& value : result) {
    value = std::max(value, 0.0);
  }
  return result;
}

LinearRgb DecodeExtendedSrgb(const LinearRgb& srgb) {
  LinearRgb linear{};
  for (size_t channel = 0; channel < 3; ++channel) {
    linear.at(channel) = ExtendedSrgbToLinear(srgb.at(channel));
  }
  return linear;
}

float TransferMode(HdrTransfer transfer) {
  if (transfer == HdrTransfer::kPq) {
    return kTransferPqMode;
  }
  if (transfer == HdrTransfer::kHlg) {
    return kTransferHlgMode;
  }
  return 0.0F;
}

ToneMapParams EetfParams(LuminanceRange source, ToneMappingAlgorithm algorithm,
                         double target_peak_nits) {
  ToneMapParams params;
  const double source_black = NitsToPq(source.black_nits);
  const double range = NitsToPq(source.peak_nits) - source_black;
  double max_lum = 1.0;
  double min_lum = 0.0;
  if (range > 0.0) {
    max_lum = (NitsToPq(target_peak_nits) - source_black) / range;
    min_lum = std::max((NitsToPq(0.0) - source_black) / range, 0.0);
  }
  const bool curve_active = algorithm == ToneMappingAlgorithm::kBt2390 &&
                            range > 0.0 && max_lum < 1.0;
  params.mode = {0.0F, 0.0F, static_cast<float>(target_peak_nits),
                 curve_active ? 1.0F : 0.0F};
  params.eetf = {static_cast<float>(source_black), static_cast<float>(range),
                 static_cast<float>(max_lum), static_cast<float>(min_lum)};
  params.curve = {static_cast<float>((1.5 * max_lum) - 0.5),
                  static_cast<float>(kHlgNominalPeakNits),
                  static_cast<float>(HlgSystemGamma(kHlgNominalPeakNits)),
                  0.0F};
  return params;
}
}

HdrTransfer ClassifyTransfer(uint8_t transfer_code) {
  if (transfer_code == kTransferPq) {
    return HdrTransfer::kPq;
  }
  if (transfer_code == kTransferHlg) {
    return HdrTransfer::kHlg;
  }
  return HdrTransfer::kSdr;
}

HdrOutput ChooseHdrOutput(HdrTransfer transfer, DisplayHdrSupport display,
                          HdrOutputMode mode) {
  if (transfer == HdrTransfer::kSdr) {
    return HdrOutput::kSdr;
  }
  if (mode == HdrOutputMode::kSdr) {
    return HdrOutput::kToneMapped;
  }
  if (display.hdr10_st2084) {
    return HdrOutput::kHdr10;
  }
  if (display.extended_linear) {
    return HdrOutput::kExtendedLinear;
  }
  return HdrOutput::kToneMapped;
}

OverlayGamut OverlayGamutFor(OverlayGamut display, HdrOutput output) {
  const bool holds_wide_colours =
      output == HdrOutput::kHdr10 || output == HdrOutput::kExtendedLinear;
  return holds_wide_colours ? display : OverlayGamut::kSrgb;
}

double PqToNits(double signal) {
  const double clamped = std::clamp(signal, 0.0, 1.0);
  const double power = std::pow(clamped, 1.0 / kPqM2);
  const double numerator = std::max(power - kPqC1, 0.0);
  const double denominator = kPqC2 - (kPqC3 * power);
  return kPqPeakNits * std::pow(numerator / denominator, 1.0 / kPqM1);
}

double NitsToPq(double nits) {
  const double linear = std::clamp(nits / kPqPeakNits, 0.0, 1.0);
  const double power = std::pow(linear, kPqM1);
  return std::pow((kPqC1 + (kPqC2 * power)) / (1.0 + (kPqC3 * power)), kPqM2);
}

double HlgInverseOetf(double signal) {
  const double clamped = std::clamp(signal, 0.0, 1.0);
  if (clamped <= 0.5) {
    return clamped * clamped / 3.0;
  }
  return (std::exp((clamped - kHlgC) / kHlgA) + kHlgB) / 12.0;
}

double HlgSystemGamma(double peak_nits) {
  return 1.2 + (0.42 * std::log10(peak_nits / kHlgNominalPeakNits));
}

LinearRgb HlgToDisplayNits(const LinearRgb& signal, double peak_nits) {
  LinearRgb scene{};
  double luminance = 0.0;
  for (size_t channel = 0; channel < 3; ++channel) {
    scene.at(channel) = HlgInverseOetf(signal.at(channel));
    luminance += kBt2020Luma.at(channel) * scene.at(channel);
  }
  if (luminance <= 0.0) {
    return {};
  }
  const double gain =
      peak_nits * std::pow(luminance, HlgSystemGamma(peak_nits) - 1.0);
  LinearRgb display{};
  for (size_t channel = 0; channel < 3; ++channel) {
    display.at(channel) = gain * scene.at(channel);
  }
  return display;
}

LuminanceRange SourceRange(HdrTransfer transfer,
                           const HdrStaticMetadata& metadata) {
  if (transfer == HdrTransfer::kHlg) {
    return {.black_nits = 0.0, .peak_nits = kHlgNominalPeakNits};
  }
  if (transfer == HdrTransfer::kSdr) {
    return {.black_nits = 0.0, .peak_nits = kReferenceWhiteNits};
  }
  double black = 0.0;
  double peak = 0.0;
  if (metadata.mastering_display.has_value()) {
    black = metadata.mastering_display->min_luminance * kMetadataNitsScale;
    peak = metadata.mastering_display->max_luminance * kMetadataNitsScale;
  }
  const uint16_t content_peak = metadata.max_content_light_level.value_or(0);
  if (content_peak > 0) {
    peak = content_peak;
  }
  if (peak <= 0.0) {
    peak = kDefaultPqPeakNits;
  }
  peak = std::min(peak, kPqPeakNits);
  if (black >= peak) {
    black = 0.0;
  }
  return {.black_nits = black, .peak_nits = peak};
}

double Bt2390Eetf(double nits, LuminanceRange source, LuminanceRange target) {
  const double source_black = NitsToPq(source.black_nits);
  const double source_white = NitsToPq(source.peak_nits);
  const double range = source_white - source_black;
  if (range <= 0.0) {
    return std::clamp(nits, 0.0, target.peak_nits);
  }
  const double max_lum = (NitsToPq(target.peak_nits) - source_black) / range;
  if (max_lum >= 1.0) {
    return std::clamp(nits, 0.0, target.peak_nits);
  }
  const double min_lum = (NitsToPq(target.black_nits) - source_black) / range;
  const double e1 =
      std::clamp((NitsToPq(nits) - source_black) / range, 0.0, 1.0);
  const double knee = (1.5 * max_lum) - 0.5;
  double e2 = e1;
  if (e1 >= knee) {
    const double t = (e1 - knee) / (1.0 - knee);
    const double t2 = t * t;
    const double t3 = t2 * t;
    e2 = (((2.0 * t3) - (3.0 * t2) + 1.0) * knee) +
         ((t3 - (2.0 * t2) + t) * (1.0 - knee)) +
         (((-2.0 * t3) + (3.0 * t2)) * max_lum);
  }
  double e3 = e2;
  if (min_lum > 0.0) {
    e3 = e2 + (min_lum * std::pow(1.0 - e2, 4.0));
  }
  return std::min(PqToNits((e3 * range) + source_black), target.peak_nits);
}

LinearRgb Bt2020ToBt709(const LinearRgb& linear) {
  return Multiply(kBt2020ToBt709, linear);
}

LinearRgb Bt709ToBt2020(const LinearRgb& linear) {
  return Multiply(kBt709ToBt2020, linear);
}

LinearRgb ToneMapToSdr(const LinearRgb& signal, HdrTransfer transfer,
                       LuminanceRange source, ToneMappingAlgorithm algorithm,
                       double target_peak_nits) {
  LinearRgb display{};
  if (transfer == HdrTransfer::kHlg) {
    display = HlgToDisplayNits(signal, kHlgNominalPeakNits);
  } else if (transfer == HdrTransfer::kPq) {
    for (size_t channel = 0; channel < 3; ++channel) {
      display.at(channel) = PqToNits(signal.at(channel));
    }
  } else {
    for (size_t channel = 0; channel < 3; ++channel) {
      display.at(channel) = std::clamp(signal.at(channel), 0.0, 1.0);
    }
    return display;
  }
  const LinearRgb mapped = Bt2020ToBt709(display);
  const double brightest = std::max({mapped.at(0), mapped.at(1), mapped.at(2)});
  if (brightest <= 0.0 || target_peak_nits <= 0.0) {
    return {};
  }
  const LuminanceRange target = {.black_nits = 0.0,
                                 .peak_nits = target_peak_nits};
  const double toned = algorithm == ToneMappingAlgorithm::kClip
                           ? std::min(brightest, target_peak_nits)
                           : Bt2390Eetf(brightest, source, target);
  const double scale = toned / brightest / target_peak_nits;
  LinearRgb result{};
  for (size_t channel = 0; channel < 3; ++channel) {
    result.at(channel) = std::clamp(mapped.at(channel) * scale, 0.0, 1.0);
  }
  return result;
}

double EncodeBt1886(double relative) {
  return std::pow(std::clamp(relative, 0.0, 1.0), 1.0 / kBt1886Gamma);
}

LinearRgb EncodeHdr10(const LinearRgb& signal, HdrTransfer transfer) {
  LinearRgb encoded{};
  if (transfer == HdrTransfer::kPq) {
    for (size_t channel = 0; channel < 3; ++channel) {
      encoded.at(channel) = std::clamp(signal.at(channel), 0.0, 1.0);
    }
  } else if (transfer == HdrTransfer::kHlg) {
    const LinearRgb display = HlgToDisplayNits(signal, kHlgNominalPeakNits);
    for (size_t channel = 0; channel < 3; ++channel) {
      encoded.at(channel) = NitsToPq(display.at(channel));
    }
  }
  return encoded;
}

double ExtendedLinearPeakNits(double hdr_headroom) {
  if (hdr_headroom < 1.0) {
    return kPqPeakNits;
  }
  return std::min(kReferenceWhiteNits * hdr_headroom, kPqPeakNits);
}

LinearRgb EncodeExtendedLinear(const LinearRgb& signal, HdrTransfer transfer,
                               LuminanceRange source,
                               ToneMappingAlgorithm algorithm,
                               ExtendedLinearDisplay display) {
  LinearRgb nits{};
  if (transfer == HdrTransfer::kPq) {
    for (size_t channel = 0; channel < 3; ++channel) {
      nits.at(channel) = PqToNits(signal.at(channel));
    }
  } else if (transfer == HdrTransfer::kHlg) {
    nits = HlgToDisplayNits(signal, kHlgNominalPeakNits);
  } else {
    return nits;
  }
  LinearRgb encoded = Transform(kBt2020ToBt709, nits);
  const double brightest =
      std::max({encoded.at(0), encoded.at(1), encoded.at(2)});
  double scale = display.sdr_white_level / kReferenceWhiteNits;
  if (brightest > 0.0) {
    const LuminanceRange target = {
        .black_nits = 0.0,
        .peak_nits = ExtendedLinearPeakNits(display.hdr_headroom)};
    const double toned = algorithm == ToneMappingAlgorithm::kClip
                             ? std::min(brightest, target.peak_nits)
                             : Bt2390Eetf(brightest, source, target);
    scale *= toned / brightest;
  }
  for (double& value : encoded) {
    value *= scale;
  }
  return encoded;
}

double SrgbToLinear(double encoded) {
  const double clamped = std::clamp(encoded, 0.0, 1.0);
  if (clamped <= kSrgbLinearLimit) {
    return clamped / kSrgbLinearSlope;
  }
  return std::pow((clamped + kSrgbOffset) / (1.0 + kSrgbOffset), kSrgbGamma);
}

double ExtendedSrgbToLinear(double encoded) {
  const double magnitude = std::abs(encoded);
  const double linear =
      magnitude <= kSrgbLinearLimit
          ? magnitude / kSrgbLinearSlope
          : std::pow((magnitude + kSrgbOffset) / (1.0 + kSrgbOffset),
                     kSrgbGamma);
  return std::copysign(linear, encoded);
}

LinearRgb UiColorToHdr10(const LinearRgb& srgb) {
  const LinearRgb wide = Bt709ToBt2020(DecodeExtendedSrgb(srgb));
  LinearRgb encoded{};
  for (size_t channel = 0; channel < 3; ++channel) {
    encoded.at(channel) = NitsToPq(wide.at(channel) * kReferenceWhiteNits);
  }
  return encoded;
}

ToneMapParams ComputeToneMapParams(HdrTransfer transfer, LuminanceRange source,
                                   ToneMappingAlgorithm algorithm,
                                   double target_peak_nits) {
  ToneMapParams params = EetfParams(source, algorithm, target_peak_nits);
  params.mode.at(0) = TransferMode(transfer);
  params.mode.at(1) = algorithm == ToneMappingAlgorithm::kClip ? 1.0F : 0.0F;
  params.curve.at(3) = static_cast<float>(1.0 / kBt1886Gamma);
  return params;
}

ToneMapParams ComputeHdr10Params(HdrTransfer transfer) {
  ToneMapParams params;
  params.mode = {TransferMode(transfer), kPqOutputMode,
                 static_cast<float>(kPqPeakNits), 0.0F};
  params.curve = {0.0F, static_cast<float>(kHlgNominalPeakNits),
                  static_cast<float>(HlgSystemGamma(kHlgNominalPeakNits)),
                  0.0F};
  return params;
}

ToneMapParams ComputeHdr10SceneParams(HdrTransfer transfer) {
  ToneMapParams params = ComputeHdr10Params(transfer);
  params.mode.at(1) = kHdr10SceneOutputMode;
  return params;
}

LinearRgb UiColorToExtendedLinear(const LinearRgb& srgb,
                                  double sdr_white_level) {
  LinearRgb linear = DecodeExtendedSrgb(srgb);
  for (double& value : linear) {
    value *= sdr_white_level;
  }
  return linear;
}

ToneMapParams ComputeExtendedLinearParams(HdrTransfer transfer,
                                          LuminanceRange source,
                                          ToneMappingAlgorithm algorithm,
                                          ExtendedLinearDisplay display) {
  ToneMapParams params = EetfParams(
      source, algorithm, ExtendedLinearPeakNits(display.hdr_headroom));
  params.mode.at(0) = TransferMode(transfer);
  params.mode.at(1) = kExtendedLinearOutputMode;
  params.curve.at(3) =
      static_cast<float>(display.sdr_white_level / kReferenceWhiteNits);
  return params;
}

}
