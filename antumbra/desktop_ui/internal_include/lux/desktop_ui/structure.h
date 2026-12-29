#ifndef LUX_DESKTOP_UI_STRUCTURE_H_
#define LUX_DESKTOP_UI_STRUCTURE_H_

#include <cstddef>
#include <cstdint>
#include <numbers>

namespace lux::desktop_ui {

inline constexpr int kIconCellsPerRow = 8;
inline constexpr int kIconCellPadding = 4;
inline constexpr int kIconGridUnits = 24;
inline constexpr int kIconSupersample = 2;
inline constexpr int kIconMaxDensity = 4;
inline constexpr int kAnimationCells = 16;

inline constexpr int kGlyphAtlasSize = 1024;
inline constexpr int kGlyphPadding = 1;
inline constexpr int kCaptionGlyphAtlasSafetyDivisor = 4;
inline constexpr int kCaptionMinimumSafeAreaPercent = 80;
inline constexpr std::int64_t kCaptionDiagnosticIntervalMs = 5000;
inline constexpr float kCaptionEdgeThicknessFraction = 0.06F;
inline constexpr float kCaptionUnderlineOffset = 0.12F;
inline constexpr double kCaptionRegionScrollSeconds = 0.433;
inline constexpr float kCaptionUnderlineThickness = 0.0625F;
inline constexpr float kCaptionMarkScale = 0.5F;
inline constexpr float kCaptionMarkCircle = 0.6F;
inline constexpr float kCaptionMarkDot = 0.3F;
inline constexpr float kCaptionMarkSesameWidth = 0.3F;
inline constexpr float kCaptionMarkSesameLength = 0.7F;
inline constexpr float kCaptionMarkSesameTurn = -0.5235988F;
inline constexpr float kCaptionMarkStroke = 0.1F;
inline constexpr double kCaptionShearDegreesPerPercent = -0.9;
inline constexpr char32_t kAsciiEnd = 0x80;
inline constexpr char32_t kNoBreakSpace = 0xA0;
inline constexpr char32_t kGeneralPunctuationBegin = 0x2000;
inline constexpr char32_t kGeneralPunctuationEnd = 0x206F;
inline constexpr char32_t kCjkSymbolsBegin = 0x3000;
inline constexpr char32_t kCjkPunctuationEnd = 0x3003;
inline constexpr char32_t kCjkBracketsBegin = 0x3008;
inline constexpr char32_t kCjkBracketsEnd = 0x301F;
inline constexpr char32_t kFullwidthPunctuationBegin = 0xFF01;
inline constexpr char32_t kFullwidthPunctuationEnd = 0xFF0F;
inline constexpr char32_t kFullwidthColonBegin = 0xFF1A;
inline constexpr char32_t kFullwidthColonEnd = 0xFF20;
inline constexpr char32_t kFullwidthBracketBegin = 0xFF3B;
inline constexpr char32_t kFullwidthBracketEnd = 0xFF40;
inline constexpr char32_t kFullwidthBraceBegin = 0xFF5B;
inline constexpr char32_t kFullwidthBraceEnd = 0xFF65;
inline constexpr unsigned kUtf8ContinuationMask = 0x3FU;
inline constexpr unsigned kUtf8ContinuationBits = 6;
inline constexpr unsigned kUtf8TwoByteLead = 0xC0U;
inline constexpr unsigned kUtf8ThreeByteLead = 0xE0U;
inline constexpr unsigned kUtf8FourByteLead = 0xF0U;
inline constexpr unsigned kUtf8FiveByteLead = 0xF8U;
inline constexpr unsigned kUtf8TwoByteMask = 0x1FU;
inline constexpr unsigned kUtf8ThreeByteMask = 0x0FU;
inline constexpr unsigned kUtf8FourByteMask = 0x07U;
inline constexpr double kDegreesPerHalfTurn = 180.0;
inline constexpr float kCaptionEdgeDiagonal = 0.70710678F;
inline constexpr float kCaptionDropShadowReach = 1.5F;

inline constexpr std::size_t kSpinnerDots = 8;

inline constexpr std::int64_t kMicrosecondsPerHour = 3'600'000'000;

inline constexpr float kBezierEpsilon = 0.0001F;

inline constexpr float kPi = std::numbers::pi_v<float>;

}

#endif
