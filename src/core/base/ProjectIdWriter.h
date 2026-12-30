// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_PROJECTIDWRITER_H_
#define SCANTAILOR_CORE_PROJECTIDWRITER_H_

#include <QDomDocument>
#include <functional>

#include "ImageId.h"
#include "NonCopyable.h"
#include "PageId.h"

/**
 * The small part of a project writer that the processing steps need: enumerating
 * images and pages with their numeric ids. The full writer (ProjectWriter) lives
 * in the composition layer and implements this.
 */
class ProjectIdWriter {
  DECLARE_NON_COPYABLE(ProjectIdWriter)

 public:
  ProjectIdWriter() = default;

  virtual ~ProjectIdWriter() = default;

  void enumImages(const std::function<void(const ImageId&, int)>& out) const { enumImagesImpl(out); }

  void enumPages(const std::function<void(const PageId&, int)>& out) const { enumPagesImpl(out); }

  static void appendPage(QDomDocument& doc, QDomElement& parent, int id, const QDomElement& params) {
    auto page = doc.createElement("page");
    page.setAttribute("id", id);
    page.appendChild(params);
    parent.appendChild(page);
  }

  template <typename Settings>
  void writePageParams(QDomDocument& doc,
                       QDomElement& parent,
                       const Settings& settings,
                       const QString& tag = QStringLiteral("params")) const {
    enumPages([&](const PageId& page, int id) {
      if (const auto params = settings.getPageParams(page)) {
        appendPage(doc, parent, id, params->toXml(doc, tag));
      }
    });
  }

 protected:
  virtual void enumImagesImpl(const std::function<void(const ImageId&, int)>& out) const = 0;

  virtual void enumPagesImpl(const std::function<void(const PageId&, int)>& out) const = 0;
};

#endif  // ifndef SCANTAILOR_CORE_PROJECTIDWRITER_H_
