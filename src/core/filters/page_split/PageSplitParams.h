// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_PAGE_SPLIT_PAGESPLITPARAMS_H_
#define SCANTAILOR_PAGE_SPLIT_PAGESPLITPARAMS_H_

#include <Qt>

#include <QDomDocument>
#include <QDomElement>

#include "LayoutType.h"
#include "SplitDetectionMethod.h"

namespace page_split {
class PageSplitParams {
 public:
  LayoutType layoutType = AUTO_LAYOUT_TYPE;
  Qt::LayoutDirection pageOrder = Qt::LeftToRight;
  SplitDetectionMethod detectionMethod = SPINE_LINE_DETECTION;

  PageSplitParams() = default;

  explicit PageSplitParams(LayoutType type);

  explicit PageSplitParams(const QDomElement& el);

  QDomElement toXml(QDomDocument& doc, const QString& name) const;
};
}  // namespace page_split

#endif  // ifndef SCANTAILOR_PAGE_SPLIT_PAGESPLITPARAMS_H_
