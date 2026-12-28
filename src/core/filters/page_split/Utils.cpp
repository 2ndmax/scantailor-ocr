// Copyright (C) 2020  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Utils.h"

#include <ImageTransformation.h>
#include "PageLayoutAdapter.h"
#include "PageSplitParams.h"

#include <QPainterPath>
#include <cassert>
#include <cmath>
#include <vector>

using namespace page_split;

Settings::UpdateAction Utils::buildDefaultUpdateAction(const PageSplitParams& pageSplitParams) {
  Settings::UpdateAction update;
  update.setLayoutType(pageSplitParams.layoutType);

  return update;
}

SplitDetectionMethod Utils::defaultDetectionMethod(const PageSplitParams& pageSplitParams) {
  return pageSplitParams.detectionMethod;
}

QPolygonF Utils::intersectPreCropWithPageOutline(const QPolygonF& pageOutlinePoly, const QPolygonF& incomingPreCrop) {
  QPainterPath pathPage;
  pathPage.addPolygon(pageOutlinePoly);
  QPainterPath pathIncoming;
  pathIncoming.addPolygon(incomingPreCrop);
  const QPainterPath intersection = pathPage.intersected(pathIncoming);
  if (intersection.isEmpty()) {
    return pageOutlinePoly;
  }
  const QPolygonF clipped = intersection.toFillPolygon();
  if (clipped.isEmpty()) {
    return pageOutlinePoly;
  }
  return clipped;
}

void Utils::applyPageSplit(ImageTransformation& xform, const PageLayout& layout, const PageId::SubPage page) {
  // Split lines are measured from the trimmed origin. Round in that space before undoing the crop offset.
  const QPolygonF outline = xform.croppedToPreCropSpace(layout.pageOutline(page).toPolygon());
  // REVIEW-NOTE (2026-10): if the sub-page no longer matches the layout type, pageOutline() is empty and the whole
  // image is passed on -> one run may process the full image for a page that is about to vanish. Not fixed because
  // the page list is corrected right after and a reschedule needs pipeline changes.
  xform.setPreCropArea(intersectPreCropWithPageOutline(outline, xform.preCropArea()));
}

namespace {
double polygonArea(const QPolygonF& poly) {
  double twiceArea = 0.0;
  for (int i = 0; i < poly.size(); ++i) {
    const QPointF& p = poly[i];
    const QPointF& q = poly[(i + 1) % poly.size()];
    twiceArea += p.x() * q.y() - q.x() * p.y();
  }
  return std::abs(twiceArea) / 2.0;
}
}  // namespace

bool Utils::everyPageHasArea(const PageLayout& layout, const ImageTransformation& xform) {
  std::vector<PageId::SubPage> pages{PageId::SINGLE_PAGE};
  if (layout.type() == PageLayout::TWO_PAGES) {
    // Both page outlines need four corners. A collapsed outline can also yield
    // an empty crop, which ImageTransformation interprets as the whole image.
    if (layout.uncutOutline().size() < 4 || polygonArea(layout.uncutOutline()) == 0.0) {
      return false;
    }
    pages = {PageId::LEFT_PAGE, PageId::RIGHT_PAGE};
  }
  for (const PageId::SubPage page : pages) {
    ImageTransformation pageXform(xform);
    applyPageSplit(pageXform, layout, page);
    // The part of the original image the later steps work on.
    const QPolygonF part = pageXform.origPreCropArea().intersected(QPolygonF(pageXform.origRect()));
    if (polygonArea(part) < 1.0) {
      return false;
    }
  }
  return true;
}

Utils::StoredLayout Utils::resolveStoredLayout(const Settings::Record& record,
                                               const Dependencies& deps,
                                               const ImageTransformation& xform) {
  const Params* const params = record.params();
  if (!params || !everyPageHasArea(params->pageLayout(), xform)) {
    return {std::nullopt, false};
  }

  const LayoutType type = record.combinedLayoutType();
  const bool allowFullPageCut = type == PAGE_PLUS_OFFCUT;
  if (deps.compatibleWith(*params)) {
    PageLayout layout = params->pageLayout();
    PageLayoutAdapter::correctPageLayoutType(&layout, allowFullPageCut);
    return {layout, layout.type() != params->pageLayout().type()};
  }
  if (type == AUTO_LAYOUT_TYPE || params->splitLineMode() == MODE_AUTO) {
    return {std::nullopt, false};
  }

  const PageLayout adapted
      = PageLayoutAdapter::adaptPageLayout(params->pageLayout(), xform.resultingRect(), allowFullPageCut);
  if (!everyPageHasArea(adapted, xform)) {
    return {std::nullopt, true};
  }
  return {adapted, true};
}

ProjectPages::LayoutType Utils::toPageLayoutType(const PageLayout& layout) {
  switch (layout.type()) {
    case PageLayout::SINGLE_PAGE_UNCUT:
    case PageLayout::SINGLE_PAGE_CUT:
      return ProjectPages::ONE_PAGE_LAYOUT;
    case PageLayout::TWO_PAGES:
      return ProjectPages::TWO_PAGE_LAYOUT;
  }

  assert(!"Unreachable");
  return ProjectPages::ONE_PAGE_LAYOUT;
}

QPointF Utils::subPageCenter(const QPolygonF& leftPage,
                             const QPolygonF& rightPage,
                             const QTransform& toDisplay,
                             const PageId::SubPage subpage) {
  assert(subpage == PageId::LEFT_PAGE || subpage == PageId::RIGHT_PAGE);
  QRectF leftRect(leftPage.boundingRect());
  QRectF rightRect(rightPage.boundingRect());

  const double xMid = 0.5 * (leftRect.right() + rightRect.left());
  leftRect.setRight(xMid);
  rightRect.setLeft(xMid);
  return toDisplay.map((subpage == PageId::LEFT_PAGE ? leftRect : rightRect).center());
}
