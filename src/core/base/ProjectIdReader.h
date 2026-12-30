// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_PROJECTIDREADER_H_
#define SCANTAILOR_CORE_PROJECTIDREADER_H_

#include <QDomElement>

#include "ImageId.h"
#include "NonCopyable.h"
#include "PageId.h"

/**
 * The small part of a project reader that the processing steps need: mapping
 * numeric ids from the project file back to ImageId/PageId. The full reader
 * (ProjectReader) lives in the composition layer and implements this.
 */
class ProjectIdReader {
  DECLARE_NON_COPYABLE(ProjectIdReader)

 public:
  ProjectIdReader() = default;

  virtual ~ProjectIdReader() = default;

  virtual ImageId imageId(int numericId) const = 0;

  virtual PageId pageId(int numericId) const = 0;

  template <typename Visit>
  void forEachImage(const QDomElement& filter, Visit visit) const {
    forEachEntry(filter, QStringLiteral("image"), &ProjectIdReader::imageId, visit);
  }

  template <typename Visit>
  void forEachPage(const QDomElement& filter, Visit visit) const {
    forEachEntry(filter, QStringLiteral("page"), &ProjectIdReader::pageId, visit);
  }

  template <typename Visit>
  void forEachPageParams(const QDomElement& filter, Visit visit, const QString& tag = QStringLiteral("params")) const {
    forEachPage(filter, [&](const PageId& page, const QDomElement& el) {
      const auto params = el.namedItem(tag).toElement();
      if (!params.isNull()) {
        visit(page, params);
      }
    });
  }

 private:
  // Visit direct children in file order. A malformed id must never select entry zero.
  template <typename Resolve, typename Visit>
  void forEachEntry(const QDomElement& filter, const QString& tag, Resolve resolve, Visit& visit) const {
    for (auto el = filter.firstChildElement(tag); !el.isNull(); el = el.nextSiblingElement(tag)) {
      bool ok = false;
      const int number = el.attribute(QStringLiteral("id")).toInt(&ok);
      if (!ok) {
        continue;
      }
      const auto id = (this->*resolve)(number);
      if (!id.isNull()) {
        visit(id, el);
      }
    }
  }
};

#endif  // ifndef SCANTAILOR_CORE_PROJECTIDREADER_H_
