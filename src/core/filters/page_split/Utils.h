// Copyright (C) 2020  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_PAGE_SPLIT_UTILS_H_
#define SCANTAILOR_PAGE_SPLIT_UTILS_H_

#include <QPointF>
#include <QPolygonF>
#include <QTransform>
#include <optional>

#include "ProjectPages.h"
#include "Settings.h"

namespace page_split {
class PageSplitParams;
}
class ImageTransformation;

namespace page_split {
class Utils {
 public:
  Utils() = delete;

  static Settings::UpdateAction buildDefaultUpdateAction(const PageSplitParams& defaultParams);

  static SplitDetectionMethod defaultDetectionMethod(const PageSplitParams& defaultParams);

  /**
   * The part of the page outline that lies inside the incoming pre-crop area.
   * Falls back to the page outline if the two don't overlap.
   */
  static QPolygonF intersectPreCropWithPageOutline(const QPolygonF& pageOutlinePoly, const QPolygonF& incomingPreCrop);

  /** Narrow the incoming crop to the selected page of the already trimmed scan. */
  static void applyPageSplit(ImageTransformation& xform, const PageLayout& layout, PageId::SubPage page);

  /**
   * Whether every page of p layout keeps at least a pixel of the image of p xform. A split line
   * from a project file may leave a page only a sliver without area; later steps fail on it.
   */
  static bool everyPageHasArea(const PageLayout& layout, const ImageTransformation& xform);

  struct StoredLayout {
    // An empty layout requires detection on the actual image.
    std::optional<PageLayout> layout;
    // A correction or adaptation also updates the requested type, even if adaptation requires fresh detection.
    bool updateLayoutType = false;
  };

  static StoredLayout resolveStoredLayout(const Settings::Record& record,
                                          const Dependencies& deps,
                                          const ImageTransformation& xform);

  static ProjectPages::LayoutType toPageLayoutType(const PageLayout& layout);

  /**
   * Center of the left or right sub-page in display coordinates given the two
   * page outlines and the transform to display coordinates.
   */
  static QPointF subPageCenter(const QPolygonF& leftPage,
                               const QPolygonF& rightPage,
                               const QTransform& toDisplay,
                               PageId::SubPage subpage);
};
}  // namespace page_split

#endif  // SCANTAILOR_PAGE_SPLIT_UTILS_H_
