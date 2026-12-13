// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_OUTPUTZONEOPS_H_
#define SCANTAILOR_OUTPUT_OUTPUTZONEOPS_H_

#include <BinaryImage.h>

#include <QImage>
#include <QPolygonF>
#include <functional>

#include "FillColorProperty.h"
#include "PictureLayerProperty.h"
#include "ZoneSet.h"

namespace output {
namespace detail {
// Both zone comparators use the same set-wise rule; only the zone comparison differs.
bool equalZoneSets(const ZoneSet& lhs,
                   const ZoneSet& rhs,
                   const std::function<bool(const Zone&, const Zone&)>& equalZone);

bool equalZonePolygons(const Zone& lhs, const Zone& rhs);

void removeAutoPictureZones(ZoneSet& pictureZones);

Zone createPictureZoneFromPoly(const QPolygonF& polygon);

void applyFillZonesInPlace(QImage& img,
                           const ZoneSet& zones,
                           const std::function<QPointF(const QPointF&)>& origToOutput,
                           bool antialiasing = true);

void applyFillZonesInPlace(imageproc::BinaryImage& img,
                           const ZoneSet& zones,
                           const std::function<QPointF(const QPointF&)>& origToOutput);

void applyFillZonesToMixedInPlace(QImage& img,
                                  const ZoneSet& zones,
                                  const std::function<QPointF(const QPointF&)>& origToOutput,
                                  const imageproc::BinaryImage& pictureMask,
                                  bool binaryMode);

void applyFillZonesToMask(imageproc::BinaryImage& mask,
                          const ZoneSet& zones,
                          const std::function<QPointF(const QPointF&)>& origToOutput,
                          imageproc::BWColor fillColor = imageproc::BLACK);
}  // namespace detail

template <typename Prop, auto Getter>
struct ZoneComparator {
  static bool equal(const ZoneSet& lhs, const ZoneSet& rhs) {
    return detail::equalZoneSets(lhs, rhs, [](const Zone& a, const Zone& b) { return equal(a, b); });
  }

  static bool equal(const Zone& lhs, const Zone& rhs) {
    return detail::equalZonePolygons(lhs, rhs) && equal(lhs.properties(), rhs.properties());
  }

  static bool equal(const PropertySet& lhs, const PropertySet& rhs) {
    return (lhs.locateOrDefault<Prop>().get()->*Getter)() == (rhs.locateOrDefault<Prop>().get()->*Getter)();
  }
};

using FillZoneComparator = ZoneComparator<FillColorProperty, &FillColorProperty::color>;
using PictureZoneComparator = ZoneComparator<PictureLayerProperty, &PictureLayerProperty::layer>;
}  // namespace output

#endif  // SCANTAILOR_OUTPUT_OUTPUTZONEOPS_H_
