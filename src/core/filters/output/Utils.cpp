// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Utils.h"

#include <QTransform>

#include "Dpi.h"
#include "OutputFileNameGenerator.h"
#include "PageId.h"
#include "ThumbnailPixmapCache.h"

namespace output {
void Utils::removePageFiles(const OutputFileNameGenerator& names,
                            const std::set<PageId>& pages,
                            ThumbnailPixmapCache* thumbnails,
                            const bool keepCurrentPage) {
  for (const PageId& page : pages) {
    for (const auto side : {PageId::SINGLE_PAGE, PageId::LEFT_PAGE, PageId::RIGHT_PAGE}) {
      if (keepCurrentPage && (side == page.subPage())) {
        continue;
      }
      if (page.subPage() != PageId::SINGLE_PAGE && side != PageId::SINGLE_PAGE && side != page.subPage()) {
        continue;
      }
      const auto paths = names.pathsFor(PageId(page.imageId(), side));
      paths.remove();
      if (thumbnails) {
        thumbnails->removeThumbnails(ImageId(paths.mainFile));
      }
    }
  }
}

QTransform Utils::scaleFromToDpi(const Dpi& from, const Dpi& to) {
  QTransform xform;
  xform.scale((double) to.horizontal() / from.horizontal(), (double) to.vertical() / from.vertical());
  return xform;
}

QTransform Utils::rotate(double degrees, const QRect& imageRect) {
  if (degrees == 0.0) {
    return QTransform();
  }

  QTransform rotateXform;
  const QPointF origin = QRectF(imageRect).center();
  rotateXform.translate(-origin.x(), -origin.y());
  rotateXform *= QTransform().rotate(degrees);
  rotateXform *= QTransform().translate(origin.x(), origin.y());
  return rotateXform;
}
}  // namespace output
