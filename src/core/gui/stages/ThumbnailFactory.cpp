// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ThumbnailFactory.h"

#include <QGraphicsItem>
#include <utility>

#include "FilterUiSequence.h"
#include "StageSequence.h"
#include "ThumbnailDataBase.h"

ThumbnailFactory::ThumbnailFactory(std::shared_ptr<ThumbnailPixmapCache> pixmapCache,
                                   const QSizeF& maxSize,
                                   const int filterIdx,
                                   OutputFileNameGenerator outFileNameGen,
                                   std::shared_ptr<const FilterUiSequence> filterUis)
    : m_pixmapCache(std::move(pixmapCache)),
      m_maxSize(maxSize),
      m_filterIdx(filterIdx),
      m_outFileNameGen(std::move(outFileNameGen)),
      m_filterUis(std::move(filterUis)) {}

ThumbnailFactory::~ThumbnailFactory() = default;

std::unique_ptr<QGraphicsItem> ThumbnailFactory::get(const PageInfo& pageInfo) {
  if (!m_filterUis || !m_filterUis->stages()) {
    return nullptr;
  }
  const std::unique_ptr<ThumbnailDataBase> thumbnail
      = m_filterUis->stages()->cachedThumbnail(pageInfo, m_filterIdx, m_outFileNameGen);
  if (!thumbnail) {
    return nullptr;
  }
  return m_filterUis->createThumbnail(*thumbnail, m_pixmapCache, m_maxSize);
}
