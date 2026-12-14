#include "penumbra/desktop/video/tone_mapping.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <cstdint>

#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::desktop {
namespace {

TEST(ToneMappingTest, TransferCodesSelectPqAndHlg) {
  EXPECT_EQ(ClassifyTransfer(16), HdrTransfer::kPq);
  EXPECT_EQ(ClassifyTransfer(18), HdrTransfer::kHlg);
  for (const uint8_t code : {0, 1, 2, 6, 13, 14, 15, 17, 255}) {
    EXPECT_EQ(ClassifyTransfer(code), HdrTransfer::kSdr) << int{code};
  }
}

TEST(ToneMappingTest, OutputFollowsTheModeAndTheDisplay) {
  const DisplayHdrSupport none;
  const DisplayHdrSupport hdr10 = {.hdr10_st2084 = true,
                                   .extended_linear = false};
  const DisplayHdrSupport linear = {.hdr10_st2084 = false,
                                    .extended_linear = true};
  const DisplayHdrSupport both = {.hdr10_st2084 = true,
                                  .extended_linear = true};
  for (const HdrTransfer transfer : {HdrTransfer::kPq, HdrTransfer::kHlg}) {
    EXPECT_EQ(ChooseHdrOutput(transfer, both, HdrOutputMode::kAuto),
              HdrOutput::kHdr10);
    EXPECT_EQ(ChooseHdrOutput(transfer, hdr10, HdrOutputMode::kAuto),
              HdrOutput::kHdr10);
    EXPECT_EQ(ChooseHdrOutput(transfer, linear, HdrOutputMode::kAuto),
              HdrOutput::kExtendedLinear);
    EXPECT_EQ(ChooseHdrOutput(transfer, none, HdrOutputMode::kAuto),
              HdrOutput::kToneMapped);
    for (const DisplayHdrSupport display : {none, hdr10, linear, both}) {
      EXPECT_EQ(ChooseHdrOutput(transfer, display, HdrOutputMode::kSdr),
                HdrOutput::kToneMapped);
    }
  }
  for (const HdrOutputMode mode : {HdrOutputMode::kAuto, HdrOutputMode::kSdr}) {
    EXPECT_EQ(ChooseHdrOutput(HdrTransfer::kSdr, both, mode), HdrOutput::kSdr);
  }
}

TEST(ToneMappingTest, PqMatchesSt2084ReferenceValues) {
  EXPECT_DOUBLE_EQ(PqToNits(0.0), 0.0);
  EXPECT_NEAR(PqToNits(1.0), 10000.0, 1e-6);
  EXPECT_NEAR(NitsToPq(100.0), 0.508078, 1e-6);
  EXPECT_NEAR(NitsToPq(203.0), 0.580689, 1e-6);
  EXPECT_NEAR(NitsToPq(1000.0), 0.751827, 1e-6);
  EXPECT_NEAR(NitsToPq(10000.0), 1.0, 1e-12);
  for (const double nits : {0.005, 0.1, 48.0, 203.0, 600.0, 4000.0}) {
    EXPECT_NEAR(PqToNits(NitsToPq(nits)), nits, nits * 1e-9) << nits;
  }
  EXPECT_DOUBLE_EQ(PqToNits(-0.5), 0.0);
  EXPECT_NEAR(PqToNits(1.5), 10000.0, 1e-6);
}

TEST(ToneMappingTest, HlgReferenceWhiteIs203NitsOnA1000NitDisplay) {
  EXPECT_DOUBLE_EQ(HlgInverseOetf(0.5), 1.0 / 12.0);
  EXPECT_NEAR(HlgInverseOetf(1.0), 1.0, 1e-6);
  EXPECT_DOUBLE_EQ(HlgSystemGamma(1000.0), 1.2);
  EXPECT_NEAR(HlgSystemGamma(2000.0), 1.2 + (0.42 * std::log10(2.0)), 1e-12);
  const LinearRgb white = HlgToDisplayNits({0.75, 0.75, 0.75}, 1000.0);
  for (const double channel : white) {
    EXPECT_NEAR(channel, 203.0, 0.5);
  }
  const LinearRgb peak = HlgToDisplayNits({1.0, 1.0, 1.0}, 1000.0);
  EXPECT_NEAR(peak[0], 1000.0, 1e-3);
  const LinearRgb black = HlgToDisplayNits({0.0, 0.0, 0.0}, 1000.0);
  EXPECT_DOUBLE_EQ(black[1], 0.0);
}

TEST(ToneMappingTest, SourceRangeComesFromTheMetadata) {
  HdrStaticMetadata metadata;
  LuminanceRange range = SourceRange(HdrTransfer::kPq, metadata);
  EXPECT_DOUBLE_EQ(range.black_nits, 0.0);
  EXPECT_DOUBLE_EQ(range.peak_nits, 1000.0);

  MasteringDisplayMetadata mastering;
  mastering.max_luminance = 40'000'000;
  mastering.min_luminance = 50;
  metadata.mastering_display = mastering;
  range = SourceRange(HdrTransfer::kPq, metadata);
  EXPECT_DOUBLE_EQ(range.black_nits, 0.005);
  EXPECT_DOUBLE_EQ(range.peak_nits, 4000.0);

  metadata.max_content_light_level = 1500;
  EXPECT_DOUBLE_EQ(SourceRange(HdrTransfer::kPq, metadata).peak_nits, 1500.0);
  metadata.max_content_light_level = 0;
  EXPECT_DOUBLE_EQ(SourceRange(HdrTransfer::kPq, metadata).peak_nits, 4000.0);

  mastering.max_luminance = 200'000'000;
  mastering.min_luminance = 300'000'000;
  metadata.mastering_display = mastering;
  range = SourceRange(HdrTransfer::kPq, metadata);
  EXPECT_DOUBLE_EQ(range.peak_nits, 10000.0);
  EXPECT_DOUBLE_EQ(range.black_nits, 0.0);

  range = SourceRange(HdrTransfer::kHlg, metadata);
  EXPECT_DOUBLE_EQ(range.peak_nits, 1000.0);
  EXPECT_DOUBLE_EQ(range.black_nits, 0.0);
}

TEST(ToneMappingTest, Bt2390EetfKeepsShadowsAndRollsOffHighlights) {
  const LuminanceRange source = {.black_nits = 0.0, .peak_nits = 1000.0};
  const LuminanceRange target = {.black_nits = 0.0, .peak_nits = 203.0};
  const double knee = (1.5 * NitsToPq(203.0) / NitsToPq(1000.0)) - 0.5;
  const double knee_nits = PqToNits(knee * NitsToPq(1000.0));
  for (const double nits : {0.0, 1.0, 10.0, knee_nits * 0.99}) {
    EXPECT_NEAR(Bt2390Eetf(nits, source, target), nits, 1e-9) << nits;
  }
  EXPECT_NEAR(Bt2390Eetf(1000.0, source, target), 203.0, 1e-6);
  EXPECT_NEAR(Bt2390Eetf(5000.0, source, target), 203.0, 1e-6);
  double previous = 0.0;
  for (int step = 1; step <= 1000; ++step) {
    const double nits = step;
    const double mapped = Bt2390Eetf(nits, source, target);
    EXPECT_GE(mapped, previous) << nits;
    EXPECT_LE(mapped, nits + 1e-9) << nits;
    previous = mapped;
  }
  EXPECT_LT(Bt2390Eetf(203.0, source, target), 203.0);
  EXPECT_GT(Bt2390Eetf(203.0, source, target), 150.0);
}

TEST(ToneMappingTest, Bt2390EetfLeavesContentThatAlreadyFits) {
  const LuminanceRange source = {.black_nits = 0.0, .peak_nits = 600.0};
  const LuminanceRange target = {.black_nits = 0.0, .peak_nits = 1000.0};
  for (const double nits : {0.0, 100.0, 600.0}) {
    EXPECT_DOUBLE_EQ(Bt2390Eetf(nits, source, target), nits);
  }
  const LuminanceRange empty = {.black_nits = 50.0, .peak_nits = 50.0};
  EXPECT_DOUBLE_EQ(Bt2390Eetf(500.0, empty, target), 500.0);
}

TEST(ToneMappingTest, Bt2390EetfLiftsBlackToTheTargetBlack) {
  const LuminanceRange source = {.black_nits = 0.0, .peak_nits = 4000.0};
  const LuminanceRange target = {.black_nits = 0.1, .peak_nits = 300.0};
  const double black = Bt2390Eetf(0.0, source, target);
  EXPECT_NEAR(black, 0.1, 0.01);
  EXPECT_NEAR(Bt2390Eetf(100.0, source, target), 100.0, 1.0);
  EXPECT_GT(Bt2390Eetf(0.5, source, target), 0.5);
}

TEST(ToneMappingTest, Bt2020ToBt709KeepsWhiteAndClipsOutOfGamutColours) {
  const LinearRgb white = Bt2020ToBt709({1.0, 1.0, 1.0});
  for (const double channel : white) {
    EXPECT_NEAR(channel, 1.0, 1e-7);
  }
  const LinearRgb green = Bt2020ToBt709({0.0, 1.0, 0.0});
  EXPECT_DOUBLE_EQ(green[0], 0.0);
  EXPECT_NEAR(green[1], 1.1328999, 1e-6);
  EXPECT_DOUBLE_EQ(green[2], 0.0);
  const LinearRgb red = Bt2020ToBt709({1.0, 0.0, 0.0});
  EXPECT_NEAR(red[0], 1.660491, 1e-6);
  EXPECT_DOUBLE_EQ(red[1], 0.0);
}

TEST(ToneMappingTest, PqWhiteToneMapsToNeutralSdr) {
  const LuminanceRange source = {.black_nits = 0.0, .peak_nits = 1000.0};
  const double signal = NitsToPq(1000.0);
  const LinearRgb peak =
      ToneMapToSdr({signal, signal, signal}, HdrTransfer::kPq, source,
                   ToneMappingAlgorithm::kBt2390, kReferenceWhiteNits);
  for (const double channel : peak) {
    EXPECT_NEAR(channel, 1.0, 1e-6);
  }
  const double grey = NitsToPq(20.0);
  const LinearRgb shadow =
      ToneMapToSdr({grey, grey, grey}, HdrTransfer::kPq, source,
                   ToneMappingAlgorithm::kBt2390, kReferenceWhiteNits);
  for (const double channel : shadow) {
    EXPECT_NEAR(channel, 20.0 / kReferenceWhiteNits, 1e-6);
  }
}

TEST(ToneMappingTest, ToneMappingKeepsTheHueOfABrightColour) {
  const LuminanceRange source = {.black_nits = 0.0, .peak_nits = 4000.0};
  const LinearRgb signal = {NitsToPq(3000.0), NitsToPq(1500.0),
                            NitsToPq(300.0)};
  const LinearRgb linear = Bt2020ToBt709(
      {PqToNits(signal[0]), PqToNits(signal[1]), PqToNits(signal[2])});
  const LinearRgb toned =
      ToneMapToSdr(signal, HdrTransfer::kPq, source,
                   ToneMappingAlgorithm::kBt2390, kReferenceWhiteNits);
  EXPECT_NEAR(toned[0], 1.0, 1e-6);
  EXPECT_NEAR(toned[1] / toned[0], linear[1] / linear[0], 1e-9);
  EXPECT_NEAR(toned[2] / toned[0], linear[2] / linear[0], 1e-9);
  const LinearRgb clipped =
      ToneMapToSdr(signal, HdrTransfer::kPq, source,
                   ToneMappingAlgorithm::kClip, kReferenceWhiteNits);
  EXPECT_NEAR(clipped[0], 1.0, 1e-6);
  EXPECT_NEAR(clipped[1] / clipped[0], linear[1] / linear[0], 1e-9);
}

TEST(ToneMappingTest, ClipKeepsMidtonesThatBt2390Compresses) {
  const LuminanceRange source = {.black_nits = 0.0, .peak_nits = 1000.0};
  const double signal = NitsToPq(180.0);
  const LinearRgb clipped =
      ToneMapToSdr({signal, signal, signal}, HdrTransfer::kPq, source,
                   ToneMappingAlgorithm::kClip, kReferenceWhiteNits);
  const LinearRgb rolled =
      ToneMapToSdr({signal, signal, signal}, HdrTransfer::kPq, source,
                   ToneMappingAlgorithm::kBt2390, kReferenceWhiteNits);
  EXPECT_NEAR(clipped[0], 180.0 / kReferenceWhiteNits, 1e-6);
  EXPECT_LT(rolled[0], clipped[0]);
}

TEST(ToneMappingTest, HlgReferenceWhiteLandsBelowSdrPeak) {
  const LuminanceRange source = SourceRange(HdrTransfer::kHlg, {});
  const LinearRgb white =
      ToneMapToSdr({0.75, 0.75, 0.75}, HdrTransfer::kHlg, source,
                   ToneMappingAlgorithm::kBt2390, kReferenceWhiteNits);
  EXPECT_GT(white[0], 0.75);
  EXPECT_LT(white[0], 1.0);
  EXPECT_NEAR(white[0], white[1], 1e-7);
  EXPECT_NEAR(white[1], white[2], 1e-7);
  const LinearRgb black =
      ToneMapToSdr({0.0, 0.0, 0.0}, HdrTransfer::kHlg, source,
                   ToneMappingAlgorithm::kBt2390, kReferenceWhiteNits);
  EXPECT_DOUBLE_EQ(black[0], 0.0);
}

TEST(ToneMappingTest, SdrSignalsPassThroughClamped) {
  const LinearRgb result =
      ToneMapToSdr({-0.25, 0.5, 1.5}, HdrTransfer::kSdr, {},
                   ToneMappingAlgorithm::kBt2390, kReferenceWhiteNits);
  EXPECT_DOUBLE_EQ(result[0], 0.0);
  EXPECT_DOUBLE_EQ(result[1], 0.5);
  EXPECT_DOUBLE_EQ(result[2], 1.0);
}

TEST(ToneMappingTest, Bt1886EncodingInvertsGamma24) {
  EXPECT_DOUBLE_EQ(EncodeBt1886(0.0), 0.0);
  EXPECT_DOUBLE_EQ(EncodeBt1886(1.0), 1.0);
  EXPECT_NEAR(std::pow(EncodeBt1886(0.18), 2.4), 0.18, 1e-12);
  EXPECT_DOUBLE_EQ(EncodeBt1886(-1.0), 0.0);
  EXPECT_DOUBLE_EQ(EncodeBt1886(2.0), 1.0);
}

TEST(ToneMappingTest, ShaderParamsDescribeThePqCurve) {
  const LuminanceRange source = {.black_nits = 0.005, .peak_nits = 1000.0};
  const ToneMapParams params =
      ComputeToneMapParams(HdrTransfer::kPq, source,
                           ToneMappingAlgorithm::kBt2390, kReferenceWhiteNits);
  const double black = NitsToPq(0.005);
  const double range = NitsToPq(1000.0) - black;
  const double max_lum = (NitsToPq(kReferenceWhiteNits) - black) / range;
  EXPECT_FLOAT_EQ(params.mode[0], 1.0F);
  EXPECT_FLOAT_EQ(params.mode[1], 0.0F);
  EXPECT_FLOAT_EQ(params.mode[2], static_cast<float>(kReferenceWhiteNits));
  EXPECT_FLOAT_EQ(params.mode[3], 1.0F);
  EXPECT_FLOAT_EQ(params.eetf[0], static_cast<float>(black));
  EXPECT_FLOAT_EQ(params.eetf[1], static_cast<float>(range));
  EXPECT_FLOAT_EQ(params.eetf[2], static_cast<float>(max_lum));
  EXPECT_FLOAT_EQ(params.eetf[3], 0.0F);
  EXPECT_FLOAT_EQ(params.curve[0], static_cast<float>((1.5 * max_lum) - 0.5));
  EXPECT_FLOAT_EQ(params.curve[3], static_cast<float>(1.0 / 2.4));
}

TEST(ToneMappingTest, ShaderParamsTurnTheCurveOffWhenItCannotApply) {
  const ToneMapParams clip = ComputeToneMapParams(
      HdrTransfer::kPq, {.black_nits = 0.0, .peak_nits = 1000.0},
      ToneMappingAlgorithm::kClip, kReferenceWhiteNits);
  EXPECT_FLOAT_EQ(clip.mode[1], 1.0F);
  EXPECT_FLOAT_EQ(clip.mode[3], 0.0F);
  const ToneMapParams dim = ComputeToneMapParams(
      HdrTransfer::kPq, {.black_nits = 0.0, .peak_nits = 150.0},
      ToneMappingAlgorithm::kBt2390, kReferenceWhiteNits);
  EXPECT_FLOAT_EQ(dim.mode[3], 0.0F);
  const ToneMapParams hlg = ComputeToneMapParams(
      HdrTransfer::kHlg, SourceRange(HdrTransfer::kHlg, {}),
      ToneMappingAlgorithm::kBt2390, kReferenceWhiteNits);
  EXPECT_FLOAT_EQ(hlg.mode[0], 2.0F);
  EXPECT_FLOAT_EQ(hlg.mode[3], 1.0F);
  EXPECT_FLOAT_EQ(hlg.curve[1], static_cast<float>(kHlgNominalPeakNits));
  EXPECT_FLOAT_EQ(hlg.curve[2], 1.2F);
}

TEST(ToneMappingTest, Hdr10KeepsPqSignalsAndEncodesHlgAsPq) {
  const LinearRgb pq = {0.1, 0.58, 0.9};
  const LinearRgb kept = EncodeHdr10(pq, HdrTransfer::kPq);
  for (size_t channel = 0; channel < 3; ++channel) {
    EXPECT_DOUBLE_EQ(kept.at(channel), pq.at(channel)) << channel;
  }
  const LinearRgb clamped = EncodeHdr10({-0.5, 1.5, 0.5}, HdrTransfer::kPq);
  EXPECT_DOUBLE_EQ(clamped.at(0), 0.0);
  EXPECT_DOUBLE_EQ(clamped.at(1), 1.0);
  const LinearRgb white = EncodeHdr10({1.0, 1.0, 1.0}, HdrTransfer::kHlg);
  for (const double channel : white) {
    EXPECT_NEAR(channel, NitsToPq(kHlgNominalPeakNits), 1e-6);
  }
  const LinearRgb reference =
      EncodeHdr10({0.75, 0.75, 0.75}, HdrTransfer::kHlg);
  EXPECT_NEAR(PqToNits(reference.at(1)), kReferenceWhiteNits, 2.0);
  const LinearRgb red = EncodeHdr10({0.75, 0.0, 0.0}, HdrTransfer::kHlg);
  EXPECT_GT(red.at(0), 0.0);
  EXPECT_NEAR(red.at(1), NitsToPq(0.0), 1e-12);
  EXPECT_NEAR(red.at(2), NitsToPq(0.0), 1e-12);
}

TEST(ToneMappingTest, SrgbDecodingFollowsBothSegments) {
  EXPECT_DOUBLE_EQ(SrgbToLinear(0.0), 0.0);
  EXPECT_DOUBLE_EQ(SrgbToLinear(1.0), 1.0);
  EXPECT_NEAR(SrgbToLinear(0.04), 0.04 / 12.92, 1e-12);
  EXPECT_NEAR(SrgbToLinear(0.5), 0.21404, 1e-5);
  EXPECT_DOUBLE_EQ(SrgbToLinear(2.0), 1.0);
}

TEST(ToneMappingTest, Bt709ToBt2020KeepsWhiteAndWidensNothing) {
  const LinearRgb white = Bt709ToBt2020({1.0, 1.0, 1.0});
  for (const double channel : white) {
    EXPECT_NEAR(channel, 1.0, 1e-6);
  }
  const LinearRgb round_trip = Bt2020ToBt709(Bt709ToBt2020({0.2, 0.5, 0.8}));
  EXPECT_NEAR(round_trip.at(0), 0.2, 1e-6);
  EXPECT_NEAR(round_trip.at(1), 0.5, 1e-6);
  EXPECT_NEAR(round_trip.at(2), 0.8, 1e-6);
}

TEST(ToneMappingTest, UiWhiteLandsAtReferenceWhiteOnHdr10) {
  const LinearRgb white = UiColorToHdr10({1.0, 1.0, 1.0});
  for (const double channel : white) {
    EXPECT_NEAR(PqToNits(channel), kReferenceWhiteNits, 0.01);
  }
  const LinearRgb black = UiColorToHdr10({0.0, 0.0, 0.0});
  for (const double channel : black) {
    EXPECT_NEAR(channel, NitsToPq(0.0), 1e-12);
  }
  const LinearRgb grey = UiColorToHdr10({0.5, 0.5, 0.5});
  EXPECT_NEAR(PqToNits(grey.at(0)), kReferenceWhiteNits * 0.21404, 0.01);
}

TEST(ToneMappingTest, Hdr10ParamsAskTheShaderForPqOutput) {
  const ToneMapParams hlg = ComputeHdr10Params(HdrTransfer::kHlg);
  EXPECT_FLOAT_EQ(hlg.mode[0], 2.0F);
  EXPECT_FLOAT_EQ(hlg.mode[1], 2.0F);
  EXPECT_FLOAT_EQ(hlg.mode[2], static_cast<float>(kPqPeakNits));
  EXPECT_FLOAT_EQ(hlg.curve[1], static_cast<float>(kHlgNominalPeakNits));
  EXPECT_FLOAT_EQ(hlg.curve[2], 1.2F);
  const ToneMapParams pq = ComputeHdr10Params(HdrTransfer::kPq);
  EXPECT_FLOAT_EQ(pq.mode[0], 1.0F);
  EXPECT_FLOAT_EQ(pq.mode[1], 2.0F);
}

TEST(ToneMappingTest, ExtendedLinearPutsReferenceWhiteAtTheSdrWhiteLevel) {
  const double reference = NitsToPq(kReferenceWhiteNits);
  const LinearRgb unit = EncodeExtendedLinear({reference, reference, reference},
                                              HdrTransfer::kPq, 1.0);
  for (const double channel : unit) {
    EXPECT_NEAR(channel, 1.0, 1e-5);
  }
  const LinearRgb windows = EncodeExtendedLinear(
      {reference, reference, reference}, HdrTransfer::kPq, 2.5);
  for (const double channel : windows) {
    EXPECT_NEAR(channel, 2.5, 1e-5);
  }
  const double bright = NitsToPq(1015.0);
  const LinearRgb highlight =
      EncodeExtendedLinear({bright, bright, bright}, HdrTransfer::kPq, 1.0);
  EXPECT_NEAR(highlight.at(1), 1015.0 / kReferenceWhiteNits, 1e-4);
  const LinearRgb hlg =
      EncodeExtendedLinear({0.75, 0.75, 0.75}, HdrTransfer::kHlg, 1.0);
  EXPECT_NEAR(hlg.at(1), 1.0, 0.01);
  const LinearRgb sdr =
      EncodeExtendedLinear({0.5, 0.5, 0.5}, HdrTransfer::kSdr, 1.0);
  EXPECT_DOUBLE_EQ(sdr.at(1), 0.0);
}

TEST(ToneMappingTest, ExtendedLinearKeepsWideGamutAsNegativeValues) {
  const double signal = NitsToPq(100.0);
  const LinearRgb green =
      EncodeExtendedLinear({0.0, signal, 0.0}, HdrTransfer::kPq, 1.0);
  EXPECT_LT(green.at(0), 0.0);
  EXPECT_GT(green.at(1), 0.0);
  EXPECT_LT(green.at(2), 0.0);
  const LinearRgb back = Bt709ToBt2020({green.at(0) * kReferenceWhiteNits,
                                        green.at(1) * kReferenceWhiteNits,
                                        green.at(2) * kReferenceWhiteNits});
  EXPECT_NEAR(back.at(1), 100.0, 1e-3);
}

TEST(ToneMappingTest, UiWhiteLandsAtTheSdrWhiteLevelOnExtendedLinear) {
  const LinearRgb white = UiColorToExtendedLinear({1.0, 1.0, 1.0}, 2.5);
  for (const double channel : white) {
    EXPECT_DOUBLE_EQ(channel, 2.5);
  }
  const LinearRgb grey = UiColorToExtendedLinear({0.5, 0.5, 0.5}, 1.0);
  EXPECT_NEAR(grey.at(0), 0.21404, 1e-5);
}

TEST(ToneMappingTest, ExtendedLinearParamsCarryTheWhiteScale) {
  const ToneMapParams hlg = ComputeExtendedLinearParams(HdrTransfer::kHlg, 2.5);
  EXPECT_FLOAT_EQ(hlg.mode[0], 2.0F);
  EXPECT_FLOAT_EQ(hlg.mode[1], 3.0F);
  EXPECT_FLOAT_EQ(hlg.mode[2], static_cast<float>(2.5 / kReferenceWhiteNits));
  EXPECT_FLOAT_EQ(hlg.curve[1], static_cast<float>(kHlgNominalPeakNits));
  EXPECT_FLOAT_EQ(hlg.curve[2], 1.2F);
  const ToneMapParams pq = ComputeExtendedLinearParams(HdrTransfer::kPq, 1.0);
  EXPECT_FLOAT_EQ(pq.mode[0], 1.0F);
  EXPECT_FLOAT_EQ(pq.mode[1], 3.0F);
}

}
}
