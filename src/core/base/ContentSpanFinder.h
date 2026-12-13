// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_CONTENTSPANFINDER_H_
#define SCANTAILOR_CORE_CONTENTSPANFINDER_H_

#include <functional>

#include "Span.h"

namespace imageproc {
class SlicedHistogram;
}

class ContentSpanFinder {
  // Member-wise copying is OK.
 public:
  ContentSpanFinder() : m_minContentWidth(1), m_minWhitespaceWidth(1) {}

  void setMinContentWidth(int value) { m_minContentWidth = value; }

  void setMinWhitespaceWidth(int value) { m_minWhitespaceWidth = value; }

  /**
   * \brief Find content spans.
   *
   * Note that content blocks shorter than min-content-width are still
   * allowed to merge with other content blocks, if whitespace that
   * separates them is shorter than min-whitespace-width.
   */
  void find(const imageproc::SlicedHistogram& histogram, const std::function<void(const Span&)>& handler) const;

 private:
  int m_minContentWidth;
  int m_minWhitespaceWidth;
};

#endif  // ifndef SCANTAILOR_CORE_CONTENTSPANFINDER_H_
