// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_PAGE_LAYOUT_PARAMS_H_
#define SCANTAILOR_PAGE_LAYOUT_PARAMS_H_

#include <QRectF>
#include <QSizeF>

#include "Alignment.h"
#include "Margins.h"

class QDomDocument;
class QDomElement;
class QString;

namespace page_layout {
class Params {
  // Member-wise copying is OK.
 public:
  Params(const Margins& hardMarginsMm,
         const QRectF& pageRect,
         const QRectF& contentRect,
         const QSizeF& contentSizeMm,
         const Alignment& alignment,
         bool autoMargins);

  explicit Params(const QDomElement& el);

  const Margins& hardMarginsMM() const { return m_hardMarginsMM; }

  const QRectF& contentRect() const { return m_contentRect; }

  const QRectF& pageRect() const { return m_pageRect; }

  const QSizeF& contentSizeMM() const { return m_contentSizeMM; }

  const Alignment& alignment() const { return m_alignment; }

  bool isAutoMarginsEnabled() const { return m_autoMargins; }

  void setHardMarginsMM(const Margins& margins) { m_hardMarginsMM = margins; }
  void setAlignment(const Alignment& alignment) { m_alignment = alignment; }
  void setAutoMarginsEnabled(bool enabled) { m_autoMargins = enabled; }
  void setPageRect(const QRectF& rect) { m_pageRect = rect; }
  void setContent(const QSizeF& sizeMM, const QRectF& rect) {
    m_contentSizeMM = sizeMM;
    m_contentRect = rect;
  }

  QDomElement toXml(QDomDocument& doc, const QString& name) const;

 private:
  Margins m_hardMarginsMM;
  QRectF m_contentRect;
  QRectF m_pageRect;
  QSizeF m_contentSizeMM;
  Alignment m_alignment;
  bool m_autoMargins;
};
}  // namespace page_layout
#endif  // ifndef SCANTAILOR_PAGE_LAYOUT_PARAMS_H_
