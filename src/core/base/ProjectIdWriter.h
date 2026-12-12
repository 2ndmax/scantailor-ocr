// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_PROJECTIDWRITER_H_
#define SCANTAILOR_CORE_PROJECTIDWRITER_H_

#include "ImageId.h"
#include "PageId.h"
#include "VirtualFunction.h"

#include <QDomDocument>

/**
 * The small part of a project writer that the processing steps need: enumerating
 * images and pages with their numeric ids. The full writer (ProjectWriter) lives
 * in the composition layer and implements this.
 */
class ProjectIdWriter {
 public:
  virtual ~ProjectIdWriter() = default;

  /**
   * \p out will be called like this: out(ImageId, numeric_image_id)
   */
  template <typename OutFunc>
  void enumImages(OutFunc out) const {
    enumImagesImpl(ProxyFunction<OutFunc, void, const ImageId&, int>(out));
  }

  /**
   * \p out will be called like this: out(LogicalPageId, numeric_page_id)
   */
  template <typename OutFunc>
  void enumPages(OutFunc out) const {
    enumPagesImpl(ProxyFunction<OutFunc, void, const PageId&, int>(out));
  }

  static void appendPage(QDomDocument& doc, QDomElement& parent, int id, const QDomElement& params) {
    auto page = doc.createElement("page");
    page.setAttribute("id", id);
    page.appendChild(params);
    parent.appendChild(page);
  }

  template <typename Settings>
  void writePageParams(QDomDocument& doc, QDomElement& parent, const Settings& settings,
                       const QString& tag = QStringLiteral("params")) const {
    enumPages([&](const PageId& page, int id) {
      if (const auto params = settings.getPageParams(page)) {
        appendPage(doc, parent, id, params->toXml(doc, tag));
      }
    });
  }

 protected:
  virtual void enumImagesImpl(const VirtualFunction<void, const ImageId&, int>& out) const = 0;

  virtual void enumPagesImpl(const VirtualFunction<void, const PageId&, int>& out) const = 0;
};

#endif  // ifndef SCANTAILOR_CORE_PROJECTIDWRITER_H_
