// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OutputOptions.h"

#include <XmlUnmarshaller.h>
#include <foundation/Utils.h>

#include <algorithm>
#include <cmath>

namespace output {
namespace {
constexpr double kDespeckleGridTolerance = 1e-6;

// Profiles only contain numbers. Page files can also contain the original ScanTailor names.
double pageDespeckleLevel(const QString& value) {
  if (value.isEmpty()) {
    return OutputOptions::DEFAULT_DESPECKLE;
  }
  bool ok = false;
  const double level = value.toDouble(&ok);
  if (ok && std::isfinite(level)) {
    return std::clamp(level, 0.0, OutputOptions::MAX_DESPECKLE);
  }
  if (value == "off")
    return 0.0;
  if (value == "cautious")
    return 1.0;
  if (value == "aggressive")
    return 3.0;
  return 2.0;  // "normal" and unknown names
}

struct Tags {
  const char* colors;
  const char* splitting;
  const char* shape;
  const char* dewarping;
};

constexpr Tags profileTags{"colorParams", "splittingOptions", "pictureShapeOptions", "dewarpingOptions"};
constexpr Tags pageTags{"color-params", "splitting", "picture-shape-options", "dewarping-options"};
}  // namespace

OutputOptions::DespeckleInputStatus OutputOptions::validateUiDespeckleLevel(const double level,
                                                                            double* const normalized) {
  if (!std::isfinite(level)) {
    return DespeckleInputStatus::OutOfRange;
  }
  if (level == 0.0) {
    if (normalized != nullptr) {
      *normalized = 0.0;
    }
    return DespeckleInputStatus::Valid;
  }
  if ((level < MIN_UI_DESPECKLE) || (level > MAX_UI_DESPECKLE)) {
    return DespeckleInputStatus::OutOfRange;
  }
  const long tenths = std::lround(level * DESPECKLE_TENTHS_SCALE);
  const double canonical = despeckleLevelFromTenths(static_cast<int>(tenths));
  if ((tenths < MIN_UI_DESPECKLE_TENTHS) || (tenths > MAX_UI_DESPECKLE_TENTHS)
      || (std::abs(level - canonical) > kDespeckleGridTolerance)) {
    return DespeckleInputStatus::InvalidStep;
  }
  if (normalized != nullptr) {
    *normalized = canonical;
  }
  return DespeckleInputStatus::Valid;
}

std::optional<double> OutputOptions::normalizeUiDespeckleLevel(const double level) {
  double normalized = 0.0;
  if (validateUiDespeckleLevel(level, &normalized) != DespeckleInputStatus::Valid) {
    return std::nullopt;
  }
  return normalized;
}

Dpi OutputOptions::readDpi(const QDomElement& el) {
  const Dpi dpi(el);
  return dpi.horizontal() < MIN_DPI || dpi.vertical() < MIN_DPI ? Dpi(DEFAULT_DPI, DEFAULT_DPI) : dpi;
}

OutputOptions OutputOptions::fromXml(const QDomElement& el, Format format) {
  const bool page = format == Format::Page;
  const auto& tags = page ? pageTags : profileTags;
  const auto child = [&](const char* name) { return el.namedItem(name).toElement(); };
  return {readDpi(child("dpi")),
          ColorParams(child(tags.colors)),
          SplittingOptions(child(tags.splitting)),
          PictureShapeOptions(child(tags.shape)),
          DepthPerception(el.attribute("depthPerception")),
          DewarpingOptions(child(tags.dewarping)),
          page ? pageDespeckleLevel(el.attribute("despeckleLevel"))
               : XmlUnmarshaller::numberInRange(el, "despeckleLevel", 0.0, MAX_DESPECKLE, DEFAULT_DESPECKLE)};
}

void OutputOptions::writeXml(QDomDocument& doc, QDomElement& el, Format format) const {
  const bool page = format == Format::Page;
  const auto& tags = page ? pageTags : profileTags;
  // Preserve the child order in each format. Only pages store dewarping results.
  const auto writeColors = [&] {
    el.appendChild(dpi.toXml(doc, "dpi"));
    el.appendChild(colorParams.toXml(doc, tags.colors));
    el.appendChild(splittingOptions.toXml(doc, tags.splitting));
  };
  if (!page)
    writeColors();
  el.appendChild(pictureShapeOptions.toXml(doc, tags.shape));
  el.setAttribute("depthPerception", depthPerception.toString());
  el.appendChild(dewarpingOptions.toXml(doc, tags.dewarping, page));
  el.setAttribute("despeckleLevel", foundation::Utils::doubleToString(despeckleLevel));
  if (page)
    writeColors();
}
}  // namespace output
