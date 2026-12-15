// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_PAGE_LAYOUT_PAGELAYOUTPARAMS_H_
#define SCANTAILOR_PAGE_LAYOUT_PAGELAYOUTPARAMS_H_

#include <Margins.h>

#include <QDomDocument>
#include <QDomElement>

#include "Alignment.h"
#include "OutputSizeOptions.h"

namespace page_layout {
class PageLayoutParams {
 public:
  Margins hardMargins{10, 5, 10, 5};
  Alignment alignment;
  bool autoMargins = false;
  OutputSizeOptions outputSizeOptions;

  PageLayoutParams() = default;

  PageLayoutParams(const Margins& margins, const Alignment& align, bool autoMarginsEnabled);

  explicit PageLayoutParams(const QDomElement& el);

  QDomElement toXml(QDomDocument& doc, const QString& name) const;
};
}  // namespace page_layout

#endif  // ifndef SCANTAILOR_PAGE_LAYOUT_PAGELAYOUTPARAMS_H_
