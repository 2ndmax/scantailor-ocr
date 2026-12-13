// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Utils.h"

#include "DefaultOutputParams.h"

#include <QDir>
#include <QString>
#include <QTransform>

#include "Dpi.h"
#include "OutputFileNameGenerator.h"
#include "PageId.h"
#include "Params.h"
#include "ThumbnailPixmapCache.h"

namespace output {
QString Utils::automaskDir(const QString& outDir) {
  return QDir(outDir).absoluteFilePath("cache/automask");
}

QString Utils::specklesDir(const QString& outDir) {
  return QDir(outDir).absoluteFilePath("cache/speckles");
}

void Utils::removePageFiles(const OutputFileNameGenerator& names,
                            const std::set<PageId>& pages,
                            ThumbnailPixmapCache* thumbnails,
                            const bool keepCurrentPage) {
  const QStringList dirs = outputFileDirs(names.outDir());
  for (const PageId& page : pages) {
    for (const auto side : {PageId::SINGLE_PAGE, PageId::LEFT_PAGE, PageId::RIGHT_PAGE}) {
      if (keepCurrentPage && (side == page.subPage())) {
        continue;
      }
      if (page.subPage() != PageId::SINGLE_PAGE && side != PageId::SINGLE_PAGE && side != page.subPage()) {
        continue;
      }
      const PageId variant(page.imageId(), side);
      names.removeFiles(variant, dirs);
      if (thumbnails) {
        thumbnails->removeThumbnails(ImageId(names.filePathFor(variant)));
      }
    }
  }
}

QTransform Utils::scaleFromToDpi(const Dpi& from, const Dpi& to) {
  QTransform xform;
  xform.scale((double) to.horizontal() / from.horizontal(), (double) to.vertical() / from.vertical());
  return xform;
}

QString Utils::foregroundDir(const QString& outDir) {
  return QDir(outDir).absoluteFilePath("foreground");
}

QString Utils::backgroundDir(const QString& outDir) {
  return QDir(outDir).absoluteFilePath("background");
}

QString Utils::originalBackgroundDir(const QString& outDir) {
  return QDir(outDir).absoluteFilePath("original_background");
}

QStringList Utils::outputFileDirs(const QString& outDir) {
  return {outDir,
          foregroundDir(outDir),
          backgroundDir(outDir),
          originalBackgroundDir(outDir),
          automaskDir(outDir),
          specklesDir(outDir)};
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

Params Utils::buildDefaultParams(const DefaultOutputParams& outputParams) {
  return Params(outputParams.options());
}
}  // namespace output
