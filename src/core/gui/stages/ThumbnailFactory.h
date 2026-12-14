// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_THUMBNAILFACTORY_H_
#define SCANTAILOR_CORE_THUMBNAILFACTORY_H_

#include <QSizeF>
#include <memory>

#include "NonCopyable.h"
#include "OutputFileNameGenerator.h"
#include "ThumbnailPixmapCache.h"

class PageInfo;
class FilterUiSequence;
class QGraphicsItem;

class ThumbnailFactory {
  DECLARE_NON_COPYABLE(ThumbnailFactory)

 public:
  /**
   * Queries \p filterUis' StageSequence up to \p filterIdx for a page's thumbnail data, then
   * draws it through \p filterUis.
   */
  ThumbnailFactory(std::shared_ptr<ThumbnailPixmapCache> pixmapCache,
                   const QSizeF& maxSize,
                   int filterIdx,
                   OutputFileNameGenerator outFileNameGen,
                   std::shared_ptr<const FilterUiSequence> filterUis);

  ~ThumbnailFactory();

  std::unique_ptr<QGraphicsItem> get(const PageInfo& pageInfo);

 private:
  std::shared_ptr<ThumbnailPixmapCache> m_pixmapCache;
  QSizeF m_maxSize;
  int m_filterIdx;
  OutputFileNameGenerator m_outFileNameGen;
  std::shared_ptr<const FilterUiSequence> m_filterUis;
};


#endif  // ifndef SCANTAILOR_CORE_THUMBNAILFACTORY_H_
