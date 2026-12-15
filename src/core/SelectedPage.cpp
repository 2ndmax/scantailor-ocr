// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "SelectedPage.h"

#include "AbstractRelinker.h"
#include "RelinkablePath.h"

SelectedPage::SelectedPage(const PageId& pageId, PageView view) {
  set(pageId, view);
}

void SelectedPage::set(const PageId& pageId, PageView view) {
  if ((view == PAGE_VIEW) || (pageId.imageId() != m_pageId.imageId())) {
    m_pageId = pageId;
  }
}

PageId SelectedPage::get(PageView view) const {
  if (view == PAGE_VIEW) {
    return m_pageId;
  } else {
    return PageId(m_pageId.imageId(), PageId::SINGLE_PAGE);
  }
}

void SelectedPage::performRelinking(const AbstractRelinker& relinker) {
  if (m_pageId.isNull()) {
    return;
  }
  const QString& oldPath = m_pageId.imageId().filePath();
  const QString newPath = relinker.substitutionPathFor(RelinkablePath(oldPath, RelinkablePath::File));
  if (newPath != oldPath) {
    ImageId newImageId = m_pageId.imageId();
    newImageId.setFilePath(newPath);
    m_pageId = PageId(newImageId, m_pageId.subPage());
  }
}
