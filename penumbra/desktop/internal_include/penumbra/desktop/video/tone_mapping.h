#ifndef PENUMBRA_DESKTOP_VIDEO_TONE_MAPPING_H_
#define PENUMBRA_DESKTOP_VIDEO_TONE_MAPPING_H_

#include <array>
#include <cstdint>

#include "penumbra/interface/stream_info.h"

namespace penumbra::desktop {

enum class HdrTransfer : uint8_t {
  kSdr,
  kPq,
  kHlg,
};

enum class HdrMode : uint8_t {
  kAuto,
  kSdr,
};

enum class ToneMappingAlgorithm : uint8_t {
  kBt2390,
  kClip,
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

using LinearRgb = std::array<double, 3>;

inline constexpr double kPqPeakNits = 10000.0;
inline constexpr double kReferenceWhiteNits = 203.0;
inline constexpr double kHlgNominalPeakNits = 1000.0;

HdrTransfer ClassifyTransfer(uint8_t transfer_code);

HdrOutput ChooseHdrOutput(HdrTransfer transfer, DisplayHdrSupport display,
                          HdrMode mode);

double PqToNits(double signal);
double NitsToPq(double nits);

double HlgInverseOetf(double signal);
double HlgSystemGamma(double peak_nits);
LinearRgb HlgToDisplayNits(const LinearRgb& signal, double peak_nits);

LuminanceRange SourceRange(HdrTransfer transfer,
                           const HdrStaticMetadata& metadata);

double Bt2390Eetf(double nits, LuminanceRange source, LuminanceRange target);

LinearRgb Bt2020ToBt709(const LinearRgb& linear);

LinearRgb ToneMapToSdr(const LinearRgb& signal, HdrTransfer transfer,
                       LuminanceRange source, ToneMappingAlgorithm algorithm,
                       double target_peak_nits);

double EncodeBt1886(double relative);

struct ToneMapParams {
  std::array<float, 4> mode{};
  std::array<float, 4> eetf{};
  std::array<float, 4> curve{};
};

static_assert(sizeof(ToneMapParams) == 12 * sizeof(float));

ToneMapParams ComputeToneMapParams(HdrTransfer transfer, LuminanceRange source,
                                   ToneMappingAlgorithm algorithm,
                                   double target_peak_nits);

}

#endif
