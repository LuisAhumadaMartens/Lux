#ifndef PENUMBRA_DESKTOP_VIDEO_TONE_MAPPING_H_
#define PENUMBRA_DESKTOP_VIDEO_TONE_MAPPING_H_

#include <array>
#include <cstdint>

#include "penumbra/desktop/video/overlay_frame.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::desktop {

enum class HdrTransfer : uint8_t {
  kSdr,
  kPq,
  kHlg,
};

enum class HdrOutput : uint8_t {
  kSdr,
  kHdr10,
  kExtendedLinear,
  kToneMapped,
};

struct DisplayHdrSupport {
  bool hdr10_st2084 = false;
  bool extended_linear = false;
};

struct LuminanceRange {
  double black_nits = 0.0;
  double peak_nits = 0.0;
};

struct ExtendedLinearDisplay {
  double sdr_white_level = 1.0;
  double hdr_headroom = 0.0;
};

using LinearRgb = std::array<double, 3>;

inline constexpr double kPqPeakNits = 10000.0;
inline constexpr double kReferenceWhiteNits = 203.0;
inline constexpr double kHlgNominalPeakNits = 1000.0;

HdrTransfer ClassifyTransfer(uint8_t transfer_code);

HdrOutput ChooseHdrOutput(HdrTransfer transfer, DisplayHdrSupport display,
                          HdrOutputMode mode);

OverlayGamut OverlayGamutFor(OverlayGamut display, HdrOutput output);

double PqToNits(double signal);
double NitsToPq(double nits);

double HlgInverseOetf(double signal);
double HlgSystemGamma(double peak_nits);
LinearRgb HlgToDisplayNits(const LinearRgb& signal, double peak_nits);

LuminanceRange SourceRange(HdrTransfer transfer,
                           const HdrStaticMetadata& metadata);

double Bt2390Eetf(double nits, LuminanceRange source, LuminanceRange target);

LinearRgb Bt2020ToBt709(const LinearRgb& linear);
LinearRgb Bt709ToBt2020(const LinearRgb& linear);

LinearRgb ToneMapToSdr(const LinearRgb& signal, HdrTransfer transfer,
                       LuminanceRange source, ToneMappingAlgorithm algorithm,
                       double target_peak_nits);

double EncodeBt1886(double relative);

LinearRgb EncodeHdr10(const LinearRgb& signal, HdrTransfer transfer);

double ExtendedLinearPeakNits(double hdr_headroom);

LinearRgb EncodeExtendedLinear(const LinearRgb& signal, HdrTransfer transfer,
                               LuminanceRange source,
                               ToneMappingAlgorithm algorithm,
                               ExtendedLinearDisplay display);

double SrgbToLinear(double encoded);
double ExtendedSrgbToLinear(double encoded);
LinearRgb UiColorToHdr10(const LinearRgb& srgb);
LinearRgb UiColorToExtendedLinear(const LinearRgb& srgb,
                                  double sdr_white_level);

struct ToneMapParams {
  std::array<float, 4> mode{};
  std::array<float, 4> eetf{};
  std::array<float, 4> curve{};
};

static_assert(sizeof(ToneMapParams) == 12 * sizeof(float));

ToneMapParams ComputeToneMapParams(HdrTransfer transfer, LuminanceRange source,
                                   ToneMappingAlgorithm algorithm,
                                   double target_peak_nits);

ToneMapParams ComputeHdr10Params(HdrTransfer transfer);
ToneMapParams ComputeHdr10SceneParams(HdrTransfer transfer);
ToneMapParams ComputeExtendedLinearParams(HdrTransfer transfer,
                                          LuminanceRange source,
                                          ToneMappingAlgorithm algorithm,
                                          ExtendedLinearDisplay display);

}

#endif
