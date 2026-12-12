// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_PAGERESULT_H_
#define SCANTAILOR_CORE_PAGERESULT_H_

#include <memory>
#include <utility>

#include "FilterResult.h"
#include "FilterUiInterface.h"
#include "PageId.h"

// Batch tasks return just the page and its thumbnail update. Interactive tasks
// extend this with the images and controls needed by their view.
class PageResult : public FilterResult {
 public:
  enum Thumbnails {
    /** The page's thumbnail is redrawn. */
    PAGE_THUMBNAIL,
    /** All thumbnails are redrawn, e.g. because the size of all pages changed. */
    ALL_THUMBNAILS
  };

  PageResult(std::shared_ptr<AbstractFilter> filter, const PageId& pageId, Thumbnails thumbnails = PAGE_THUMBNAIL)
      : m_filter(std::move(filter)), m_pageId(pageId), m_thumbnails(thumbnails) {}

  void updateUI(FilterUiInterface* ui) override {
    // This function is executed from the GUI thread.
    if (redrawAllThumbnails()) {
      ui->invalidateAllThumbnails();
    } else {
      ui->invalidateThumbnail(m_pageId);
    }
  }

  std::shared_ptr<AbstractFilter> filter() override { return m_filter; }

  const PageId& pageId() const { return m_pageId; }

 protected:
  bool redrawAllThumbnails() const { return m_thumbnails == ALL_THUMBNAILS; }

 private:
  std::shared_ptr<AbstractFilter> m_filter;
  PageId m_pageId;
  Thumbnails m_thumbnails;
};

#endif  // SCANTAILOR_CORE_PAGERESULT_H_
