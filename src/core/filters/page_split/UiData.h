// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_PAGE_SPLIT_UIDATA_H_
#define SCANTAILOR_PAGE_SPLIT_UIDATA_H_

#include "AutoManualMode.h"
#include "Dependencies.h"
#include "PageLayout.h"

namespace page_split {
/**
 * What processing a page found, for the options panel to show.
 */
class UiData {
  // Member-wise copying is OK.
 public:
  UiData() = default;

  ~UiData() = default;

  void setPageLayout(const PageLayout& layout) { m_pageLayout = layout; }

  const PageLayout& pageLayout() const { return m_pageLayout; }

  void setDependencies(const Dependencies& deps) { m_deps = deps; }

  const Dependencies& dependencies() const { return m_deps; }

  void setSplitLineMode(const AutoManualMode mode) { m_splitLineMode = mode; }

  AutoManualMode splitLineMode() const { return m_splitLineMode; }

  bool layoutTypeAutoDetected() const { return m_layoutTypeAutoDetected; }

  void setLayoutTypeAutoDetected(const bool val) { m_layoutTypeAutoDetected = val; }

 private:
  PageLayout m_pageLayout;
  Dependencies m_deps;
  AutoManualMode m_splitLineMode = MODE_AUTO;
  bool m_layoutTypeAutoDetected = false;
};
}  // namespace page_split
#endif  // SCANTAILOR_PAGE_SPLIT_UIDATA_H_
