// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "PreviewRenderer.h"

#include <QFileInfo>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <algorithm>
#include <cmath>

#include "ImageLoader.h"
#include "ImageTransformation.h"
#include "PageInfo.h"
#include "ProjectSession.h"
#include "StageSequence.h"
#include "base/ImageSizeLimit.h"
#include "filters/deskew/Params.h"
#include "filters/deskew/Settings.h"
#include "filters/fix_orientation/Settings.h"
#include "filters/page_layout/Params.h"
#include "filters/page_layout/Settings.h"
#include "filters/page_layout/Utils.h"
#include "filters/page_split/Params.h"
#include "filters/page_split/Settings.h"
#include "filters/select_content/Params.h"
#include "filters/select_content/Settings.h"

namespace {
PreviewRenderer::Step resolveAutoStep(const ProjectSession& session, const PageInfo& page) {
  const StageSequence& stages = *session.stages;
  const QString outFile = session.outFileNameGen.filePathFor(page.id());
  if (QFileInfo::exists(outFile)) {
    return PreviewRenderer::OUTPUT;
  }
  if (stages.pageLayoutFilter()->settings()->getPageParams(page.id())) {
    return PreviewRenderer::MARGINS;
  }
  if (stages.selectContentFilter()->settings()->getPageParams(page.id())) {
    return PreviewRenderer::SELECT_CONTENT;
  }
  if (stages.deskewFilter()->settings()->getPageParams(page.id())) {
    return PreviewRenderer::DESKEW;
  }
  if (stages.pageSplitFilter()->settings()->getPageRecord(page.imageId()).params()) {
    return PreviewRenderer::SPLIT_PAGES;
  }
  return PreviewRenderer::FIX_ORIENTATION;
}

QImage scaleDownToMax(const QImage& image, const int maxSize) {
  if ((maxSize <= 0) || ((image.width() <= maxSize) && (image.height() <= maxSize))) {
    return image;
  }
  return image.scaled(maxSize, maxSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

void drawSplitOverlay(QPainter& painter, const QTransform& sceneToCanvas, const page_split::PageLayout& layout) {
  const QPolygonF outline = sceneToCanvas.map(layout.uncutOutline());
  QPen outlinePen(QColor(0, 120, 215, 180), 1.5, Qt::DashLine);
  painter.setPen(outlinePen);
  painter.setBrush(Qt::NoBrush);
  painter.drawPolygon(outline);

  const int cutters = layout.numCutters();
  QPen cutterPen(QColor(220, 40, 40, 230), 2.5);
  painter.setPen(cutterPen);
  for (int i = 0; i < cutters; ++i) {
    const QLineF line = sceneToCanvas.map(layout.inscribedCutterLine(i));
    painter.drawLine(line);
  }
}

void drawDeskewGrid(QPainter& painter, const QRect& canvasRect) {
  QPen gridPen(QColor(0, 120, 215, 110), 1.0);
  painter.setPen(gridPen);
  constexpr int divisions = 10;
  for (int i = 1; i < divisions; ++i) {
    const double x = canvasRect.width() * static_cast<double>(i) / divisions;
    const double y = canvasRect.height() * static_cast<double>(i) / divisions;
    painter.drawLine(QPointF(x, 0.0), QPointF(x, canvasRect.height()));
    painter.drawLine(QPointF(0.0, y), QPointF(canvasRect.width(), y));
  }
}

void drawSelectContentOverlay(QPainter& painter,
                              const QTransform& sceneToCanvas,
                              const select_content::Params& params) {
  const QRectF pageRect = params.pageRect();
  if (!pageRect.isEmpty()) {
    const QRectF mappedPage = sceneToCanvas.mapRect(pageRect);
    QPen pagePen(QColor(230, 130, 0, 210), 2.0, Qt::DashLine);
    painter.setPen(pagePen);
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(mappedPage);
  }
  const QRectF contentRect = params.contentRect();
  if (!contentRect.isEmpty()) {
    const QRectF mappedContent = sceneToCanvas.mapRect(contentRect);
    painter.setPen(QPen(QColor(0, 95, 220, 230), 2.5));
    painter.setBrush(QColor(0, 120, 255, 40));
    painter.drawRect(mappedContent);
  }
}

void drawMarginsOverlay(QPainter& painter,
                        const QTransform& sceneToCanvas,
                        const QRect& canvasRect,
                        const QPolygonF& outerPagePoly,
                        const QRectF& contentRect) {
  const QPolygonF mappedOuter = sceneToCanvas.map(outerPagePoly);
  // Lightly shade area outside the final page boundary.
  QPainterPath outside;
  outside.addRect(canvasRect);
  QPainterPath inner;
  inner.addPolygon(mappedOuter);
  outside = outside.subtracted(inner);
  painter.fillPath(outside, QColor(0, 0, 0, 55));

  painter.setPen(QPen(QColor(210, 40, 40, 230), 2.5));
  painter.setBrush(Qt::NoBrush);
  painter.drawPolygon(mappedOuter);

  if (!contentRect.isEmpty()) {
    const QRectF mappedContent = sceneToCanvas.mapRect(contentRect);
    painter.setPen(QPen(QColor(0, 95, 220, 230), 2.0));
    painter.setBrush(QColor(0, 120, 255, 30));
    painter.drawRect(mappedContent);
  }
}

PreviewRenderer::Result renderOutputStep(const ProjectSession& session, const PageInfo& page, const int maxSize) {
  PreviewRenderer::Result res;
  res.renderedStep = PreviewRenderer::OUTPUT;
  const QString outFile = session.outFileNameGen.filePathFor(page.id());
  if (!QFileInfo::exists(outFile)) {
    res.error = QStringLiteral("Output file does not exist yet: %1").arg(outFile);
    return res;
  }
  QImage outImg = ImageLoader::load(outFile, 0);
  if (outImg.isNull()) {
    res.error = QStringLiteral("Could not load output image: %1").arg(outFile);
    return res;
  }
  res.image = scaleDownToMax(outImg, maxSize);
  return res;
}

void applyStepTransform(const StageSequence& stages,
                        const PageInfo& page,
                        const PreviewRenderer::Step step,
                        const page_split::Params* splitParams,
                        ImageTransformation& xform) {
  xform.setPreRotation(stages.fixOrientationFilter()->settings()->getRotationFor(page.imageId()));
  if (step < PreviewRenderer::DESKEW) {
    return;
  }
  if (splitParams && !splitParams->pageLayout().isNull()) {
    xform.setPreCropArea(splitParams->pageLayout().pageOutline(page.id().subPage()));
  }
  if (const std::unique_ptr<deskew::Params> deskewParams
      = stages.deskewFilter()->settings()->getPageParams(page.id())) {
    xform.setPostRotation(deskewParams->deskewAngle());
    if (deskewParams->obliqueAngle() != 0.0) {
      xform.setPostOblique(deskewParams->obliqueAngle());
    }
  }
}

QPolygonF computeMarginsOuterPoly(const StageSequence& stages,
                                  const ImageTransformation& xform,
                                  const select_content::Params& contentParams,
                                  const page_layout::Params& layoutParams) {
  const QRectF adaptedContent = page_layout::Utils::adaptContentRect(xform, contentParams.contentRect());
  const QPolygonF contentPhys = xform.transformBack().map(QPolygonF(adaptedContent));
  const auto layoutSettings = stages.pageLayoutFilter()->settings();
  const QPolygonF pagePhys = page_layout::Utils::calcPageRectPhys(
      xform, contentPhys, layoutParams, layoutSettings->getAggregateHardSizeMM(), layoutSettings->outputSizeOptions());
  return xform.transform().map(pagePhys);
}

void drawStepOverlay(QPainter& painter,
                     const QTransform& sceneToCanvas,
                     const QRect& canvasRect,
                     const PreviewRenderer::Step step,
                     const page_split::Params* splitParams,
                     const select_content::Params* contentParams,
                     const QPolygonF& outerPagePoly) {
  switch (step) {
    case PreviewRenderer::FIX_ORIENTATION:
    case PreviewRenderer::OUTPUT:
      break;
    case PreviewRenderer::SPLIT_PAGES:
      if (splitParams && !splitParams->pageLayout().isNull()) {
        drawSplitOverlay(painter, sceneToCanvas, splitParams->pageLayout());
      }
      break;
    case PreviewRenderer::DESKEW:
      drawDeskewGrid(painter, canvasRect);
      break;
    case PreviewRenderer::SELECT_CONTENT:
      if (contentParams) {
        drawSelectContentOverlay(painter, sceneToCanvas, *contentParams);
      }
      break;
    case PreviewRenderer::MARGINS:
      if (contentParams && !outerPagePoly.isEmpty()) {
        drawMarginsOverlay(painter, sceneToCanvas, canvasRect, outerPagePoly, contentParams->contentRect());
      }
      break;
  }
}
}  // namespace

QString PreviewRenderer::stepName(const Step step) {
  switch (step) {
    case FIX_ORIENTATION:
      return QStringLiteral("fix-orientation");
    case SPLIT_PAGES:
      return QStringLiteral("split-pages");
    case DESKEW:
      return QStringLiteral("deskew");
    case SELECT_CONTENT:
      return QStringLiteral("select-content");
    case MARGINS:
      return QStringLiteral("margins");
    case OUTPUT:
      return QStringLiteral("output");
  }
  return QStringLiteral("output");
}

bool PreviewRenderer::parseStep(const QString& name, Step* step) {
  if (name == QLatin1String("fix-orientation")) {
    *step = FIX_ORIENTATION;
  } else if (name == QLatin1String("split-pages")) {
    *step = SPLIT_PAGES;
  } else if (name == QLatin1String("deskew")) {
    *step = DESKEW;
  } else if (name == QLatin1String("select-content")) {
    *step = SELECT_CONTENT;
  } else if (name == QLatin1String("margins")) {
    *step = MARGINS;
  } else if (name == QLatin1String("output")) {
    *step = OUTPUT;
  } else {
    return false;
  }
  return true;
}

PreviewRenderer::Result PreviewRenderer::render(const ProjectSession& session,
                                                const PageInfo& page,
                                                const Options& options) {
  const Step step = options.step ? *options.step : resolveAutoStep(session, page);
  if (step == OUTPUT) {
    return renderOutputStep(session, page, options.maxSize);
  }

  Result res;
  res.renderedStep = step;

  const QImage origImage = ImageLoader::load(page.imageId());
  if (origImage.isNull()) {
    res.error = QStringLiteral("Could not load source image: %1").arg(page.imageId().filePath());
    return res;
  }

  const StageSequence& stages = *session.stages;
  const page_split::Settings::Record splitRecord = stages.pageSplitFilter()->settings()->getPageRecord(page.imageId());
  const page_split::Params* splitParams = splitRecord.params();

  ImageTransformation xform(origImage.rect(), page.metadata().dpi());
  applyStepTransform(stages, page, step, splitParams, xform);

  const std::unique_ptr<select_content::Params> contentParams
      = (step >= SELECT_CONTENT) ? stages.selectContentFilter()->settings()->getPageParams(page.id()) : nullptr;
  const std::unique_ptr<page_layout::Params> layoutParams
      = (step == MARGINS) ? stages.pageLayoutFilter()->settings()->getPageParams(page.id()) : nullptr;

  QRectF sceneRect = xform.resultingRect();
  QPolygonF outerPagePoly;
  if ((step == MARGINS) && contentParams && layoutParams) {
    outerPagePoly = computeMarginsOuterPoly(stages, xform, *contentParams, *layoutParams);
    sceneRect = sceneRect.united(outerPagePoly.boundingRect());
  }

  if (sceneRect.isEmpty()) {
    res.error = QStringLiteral("Empty preview geometry for page.");
    return res;
  }

  const double maxDim = std::max(sceneRect.width(), sceneRect.height());
  const double scale = ((options.maxSize > 0) && (maxDim > options.maxSize)) ? (options.maxSize / maxDim) : 1.0;
  const int width = std::max(1, static_cast<int>(std::lround(sceneRect.width() * scale)));
  const int height = std::max(1, static_cast<int>(std::lround(sceneRect.height() * scale)));

  QImage canvas(width, height, QImage::Format_ARGB32_Premultiplied);
  canvas.fill(QColor(224, 224, 224));

  QTransform sceneToCanvas;
  sceneToCanvas.scale(scale, scale);
  sceneToCanvas.translate(-sceneRect.left(), -sceneRect.top());

  QPainter painter(&canvas);
  painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
  painter.setRenderHint(QPainter::Antialiasing, true);

  painter.save();
  painter.setTransform(xform.transform() * sceneToCanvas);
  painter.drawImage(QPointF(0.0, 0.0), origImage);
  painter.restore();

  if (options.overlay) {
    drawStepOverlay(painter, sceneToCanvas, canvas.rect(), step, splitParams, contentParams.get(), outerPagePoly);
  }

  painter.end();
  res.image = canvas.convertToFormat(QImage::Format_RGB32);
  return res;
}

PreviewRenderer::ContactSheetResult PreviewRenderer::renderContactSheet(
    const ProjectSession& session,
    const std::vector<std::pair<int, PageInfo>>& pages,
    const ContactSheetOptions& options) {
  ContactSheetResult out;
  if (pages.empty()) {
    out.error = QStringLiteral("No pages selected for contact sheet.");
    return out;
  }
  const int tileSize = std::clamp(options.tileSize, 64, ImageSizeLimit::MAX_SIDE);
  const qint64 pageCount = static_cast<qint64>(pages.size());
  const qint64 cols64 = std::clamp<qint64>(options.columns, 1, pageCount);
  const qint64 rows64 = (pageCount + cols64 - 1) / cols64;
  constexpr int padding = 10;
  const qint64 cell = static_cast<qint64>(tileSize) + padding;
  const qint64 maxCellsPerAxis = (ImageSizeLimit::MAX_SIDE - padding) / cell;
  if ((cols64 > maxCellsPerAxis) || (rows64 > maxCellsPerAxis)) {
    out.error = ImageSizeLimit::errorMessage(
        (cols64 > maxCellsPerAxis) ? (ImageSizeLimit::MAX_SIDE + 1) : (padding + cols64 * cell),
        (rows64 > maxCellsPerAxis) ? (ImageSizeLimit::MAX_SIDE + 1) : (padding + rows64 * cell));
    return out;
  }
  const qint64 sheetW64 = padding + cols64 * cell;
  const qint64 sheetH64 = padding + rows64 * cell;
  if (ImageSizeLimit::exceeds(sheetW64, sheetH64)) {
    out.error = ImageSizeLimit::errorMessage(sheetW64, sheetH64);
    return out;
  }
  const int cols = static_cast<int>(cols64);
  const int rows = static_cast<int>(rows64);
  const int sheetW = static_cast<int>(sheetW64);
  const int sheetH = static_cast<int>(sheetH64);
  QImage sheet(sheetW, sheetH, QImage::Format_RGB32);
  if (sheet.isNull()) {
    out.error = QStringLiteral("Failed to allocate contact sheet image.");
    return out;
  }
  sheet.fill(QColor(235, 235, 235));

  QPainter painter(&sheet);
  painter.setRenderHint(QPainter::SmoothPixmapTransform, true);

  Options tileOpts;
  tileOpts.step = options.step;
  tileOpts.maxSize = tileSize;
  tileOpts.overlay = options.overlay;

  out.columns = cols;
  out.rows = rows;
  out.tiles.reserve(pages.size());

  for (size_t i = 0; i < pages.size(); ++i) {
    const int row = static_cast<int>(i) / cols;
    const int col = static_cast<int>(i) % cols;
    const int x0 = padding + col * (tileSize + padding);
    const int y0 = padding + row * (tileSize + padding);

    const Result tileRes = render(session, pages[i].second, tileOpts);
    if (!tileRes.ok()) {
      out.error = tileRes.error;
      return out;
    }

    // Light frame per tile slot
    painter.fillRect(x0, y0, tileSize, tileSize, QColor(248, 248, 248));
    const int dx = x0 + (tileSize - tileRes.image.width()) / 2;
    const int dy = y0 + (tileSize - tileRes.image.height()) / 2;
    painter.drawImage(dx, dy, tileRes.image);
    painter.setPen(QPen(QColor(160, 160, 160), 1.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(x0, y0, tileSize - 1, tileSize - 1);

    ContactSheetTile meta;
    meta.row = row;
    meta.col = col;
    meta.pageIndex = pages[i].first;
    meta.renderedStep = tileRes.renderedStep;
    meta.width = tileRes.image.width();
    meta.height = tileRes.image.height();
    out.tiles.push_back(meta);
  }

  painter.end();
  out.image = std::move(sheet);
  return out;
}
