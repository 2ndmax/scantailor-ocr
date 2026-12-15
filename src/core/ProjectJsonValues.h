// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_PROJECTJSONVALUES_H_
#define SCANTAILOR_CORE_PROJECTJSONVALUES_H_

#include <tiff.h>

#include <QString>
#include <optional>
#include <utility>

#include "AutoManualMode.h"
#include "OcrEngine.h"
#include "PdfCompression.h"
#include "ProcessingOptions.h"
#include "filters/output/ColorParams.h"
#include "filters/output/PictureShapeOptions.h"
#include "filters/output/SplittingOptions.h"
#include "filters/page_layout/Alignment.h"
#include "filters/page_split/LayoutType.h"

namespace project_json {
// The first spelling of a value is written by --project-info. Later spellings are input aliases.
template <typename T>
using Choice = std::pair<const char*, T>;

template <typename T, size_t N>
std::optional<T> lookup(const Choice<T> (&choices)[N], const QString& text) {
  const QString key = text.trimmed().toLower();
  for (const auto& [name, value] : choices) {
    if (key == QLatin1String(name)) {
      return value;
    }
  }
  return std::nullopt;
}

template <typename T, size_t N>
QString nameOf(const Choice<T> (&choices)[N], T value, const char* fallback) {
  for (const auto& [name, option] : choices) {
    if (option == value) {
      return QString::fromLatin1(name);
    }
  }
  return QString::fromLatin1(fallback);
}

using Formats = ProcessingOptions::Formats;
inline constexpr Choice<bool Formats::*> exportFormats[]
    = {{"pdf", &Formats::pdf}, {"txt", &Formats::txt}, {"hocr", &Formats::hocr}, {"alto", &Formats::alto}};

inline bool enableFormat(Formats& formats, const QString& name) {
  const auto flag = lookup(exportFormats, name);
  if (!flag) {
    return false;
  }
  formats.*(*flag) = true;
  return true;
}

using Alignment = page_layout::Alignment;
inline constexpr Choice<Alignment::Vertical> vertical[]
    = {{"top", Alignment::TOP},    {"vcenter", Alignment::VCENTER},    {"bottom", Alignment::BOTTOM},
       {"auto", Alignment::VAUTO}, {"original", Alignment::VORIGINAL}, {"center", Alignment::VCENTER}};
inline constexpr Choice<Alignment::Horizontal> horizontal[]
    = {{"left", Alignment::LEFT},  {"hcenter", Alignment::HCENTER},    {"right", Alignment::RIGHT},
       {"auto", Alignment::HAUTO}, {"original", Alignment::HORIGINAL}, {"center", Alignment::HCENTER}};
inline constexpr Choice<page_split::LayoutType> layouts[] = {{"auto", page_split::AUTO_LAYOUT_TYPE},
                                                             {"single-uncut", page_split::SINGLE_PAGE_UNCUT},
                                                             {"page-plus-offcut", page_split::PAGE_PLUS_OFFCUT},
                                                             {"two-pages", page_split::TWO_PAGES}};
inline constexpr Choice<AutoManualMode> modes[]
    = {{"auto", MODE_AUTO}, {"manual", MODE_MANUAL}, {"disabled", MODE_DISABLED}};
inline constexpr Choice<output::ColorMode> colors[] = {{"black-and-white", output::BLACK_AND_WHITE},
                                                       {"color-grayscale", output::COLOR_GRAYSCALE},
                                                       {"mixed", output::MIXED},
                                                       {"color", output::COLOR_GRAYSCALE}};
inline constexpr Choice<output::FillingColor> fills[]
    = {{"background", output::FILL_BACKGROUND}, {"white", output::FILL_WHITE}, {"black", output::FILL_BLACK}};
inline constexpr Choice<output::PictureShape> shapes[]
    = {{"off", output::OFF_SHAPE}, {"free", output::FREE_SHAPE}, {"rectangular", output::RECTANGULAR_SHAPE}};
inline constexpr Choice<output::SplittingMode> splitting[]
    = {{"bw", output::BLACK_AND_WHITE_FOREGROUND}, {"color", output::COLOR_FOREGROUND}};
inline constexpr Choice<int> ocrLayouts[] = {{"auto", OcrEngine::AUTOMATIC_LAYOUT},
                                             {"single-column", OcrEngine::SINGLE_COLUMN},
                                             {"single-block", OcrEngine::SINGLE_BLOCK}};
inline constexpr Choice<PdfCompression> pdf[] = {
    {"none", PdfCompression::NONE},         {"deflate", PdfCompression::DEFLATE},   {"jpeg", PdfCompression::JPEG},
    {"jpeg2000", PdfCompression::JPEG2000}, {"ccitt-g4", PdfCompression::CCITT_G4}, {"jbig2", PdfCompression::JBIG2}};
inline constexpr Choice<int> tiff[] = {{"none", COMPRESSION_NONE},          {"lzw", COMPRESSION_LZW},
                                       {"deflate", COMPRESSION_DEFLATE},    {"lzma", COMPRESSION_LZMA},
                                       {"ccitt-g4", COMPRESSION_CCITTFAX4}, {"jpeg", COMPRESSION_JPEG}};

template <typename Visit>
void colorSegmenterFields(Visit&& visit) {
  using S = output::BlackWhiteOptions::ColorSegmenterOptions;
  visit("enabled", &S::enabled);
  visit("noiseReduction", &S::noiseReduction, 0, 999);
  visit("redThresholdAdjustment", &S::redThresholdAdjustment, -99, 99);
  visit("greenThresholdAdjustment", &S::greenThresholdAdjustment, -99, 99);
  visit("blueThresholdAdjustment", &S::blueThresholdAdjustment, -99, 99);
  visit("posterize", &S::posterize);
  visit("kmeans", &S::kmeans);
  visit("kmeansColors", &S::kmeansColors, S::MIN_KMEANS_COLORS, S::MAX_KMEANS_COLORS);
  visit("kmeansBlackFixed", &S::kmeansBlackFixed);
}
}  // namespace project_json
#endif
