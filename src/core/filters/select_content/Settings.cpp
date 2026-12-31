// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Settings.h"

#include <XmlUnmarshaller.h>

#include <QDomElement>
#include <cmath>

#include "ProjectIdReader.h"

namespace select_content {
Settings::Settings()
    : PageSettings([](const Params& params) -> double {
        const QSizeF& size = params.contentSizeMM();
        if (size.toSize().isEmpty()) {
          return NAN;
        }
        return std::sqrt(std::pow(size.width(), 2) + std::pow(size.height(), 2));
      }),
      m_pageDetectionBox(0.0, 0.0),
      m_pageDetectionTolerance(0.1) {}

void Settings::clear() {
  const QMutexLocker lock(&m_mutex);
  clearLocked();
}

void Settings::performRelinking(const AbstractRelinker& relinker) {
  relink(relinker);
}

void Settings::setPageParams(const PageId& id, const Params& params) {
  const QMutexLocker lock(&m_mutex);
  setPageParamsLocked(id, params);
}

// The detection box and tolerance are read by processing threads while loading a project
// writes them, so they are guarded like the page params.
QSizeF Settings::pageDetectionBox() const {
  QMutexLocker locker(&m_mutex);
  return m_pageDetectionBox;
}

void Settings::setPageDetectionBox(QSizeF size) {
  QMutexLocker locker(&m_mutex);
  m_pageDetectionBox = size;
}

double Settings::pageDetectionTolerance() const {
  QMutexLocker locker(&m_mutex);
  return m_pageDetectionTolerance;
}

void Settings::setPageDetectionTolerance(double tolerance) {
  QMutexLocker locker(&m_mutex);
  m_pageDetectionTolerance = tolerance;
}

void Settings::load(const ProjectIdReader& reader, const QDomElement& filterEl) {
  QMutexLocker locker(&m_mutex);
  clearLocked();

  m_pageDetectionBox = XmlUnmarshaller::sizeF(filterEl.namedItem("page-detection-box").toElement());
  // Only a damaged or hand-edited file holds a tolerance outside 0..1; a huge one made the page finder
  // cast an out-of-range product to int.
  m_pageDetectionTolerance = XmlUnmarshaller::numberInRange(filterEl, "pageDetectionTolerance", 0.0, 1.0, 0.1);

  reader.forEachPageParams(
      filterEl, [&](const PageId& id, const QDomElement& params) { setPageParamsLocked(id, Params(params)); });
}  // Settings::load
}  // namespace select_content
