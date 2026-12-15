// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

// Fuzzes PreviewRenderer::render(), PreviewRenderer::renderContactSheet(), and
// PreviewRenderer::parseStep()/stepName(). The input:
//
//   byte 0      bits 0-2: step (0..5 = FIX_ORIENTATION..OUTPUT, 6..7 = auto)
//               bit 3: overlay, bit 4: also call renderContactSheet, bit 5: populate filter
//               settings on stages, bit 6: pick 2-page spread vs single page, bit 7: with outDir
//   byte 1, 2   maxSize for render() (uint16 BE; 0 -> 0, else 1..512)
//   byte 3, 4   tileSize for renderContactSheet() (uint16 BE)
//   byte 5      columns for renderContactSheet()
//   byte 6      pageCount for renderContactSheet()
//   byte 7      bits 0-1: orthogonal rotation (0, 90, 180, 270)
//               bit 2: limitTest mode for renderContactSheet() (tests ImageSizeLimit/overflow rejection)
//               bit 3: oblique deskew angle enabled
//               bits 4-5: vertical alignment, bits 6-7: horizontal alignment
//   byte 8      deskew angle in 1/2 degree (signed, clamped to [-45, +45])
//   byte 9..11  normalized content box fractions & margin mm
//   the rest    candidate step name (first <=32 bytes) for parseStep()/stepName()
//
// Seeds: corpus/preview_renderer.

#include <Dpi.h>
#include <ImageId.h>
#include <ImageInfo.h>
#include <ImageMetadata.h>
#include <ImageSizeLimit.h>
#include <ImageTransformation.h>
#include <Margins.h>
#include <OrthogonalRotation.h>
#include <PageInfo.h>
#include <PageSequence.h>
#include <PageView.h>
#include <PreviewRenderer.h>
#include <ProjectPages.h>
#include <ProjectProfile.h>
#include <ProjectSession.h>
#include <StageSequence.h>
#include <TiffWriter.h>

#include <QColor>
#include <QDir>
#include <QImage>
#include <QLineF>
#include <QRectF>
#include <QTemporaryDir>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <new>
#include <optional>
#include <utility>
#include <vector>

#include "FuzzSetup.h"
#include "filters/deskew/Dependencies.h"
#include "filters/deskew/Params.h"
#include "filters/deskew/Settings.h"
#include "filters/fix_orientation/Settings.h"
#include "filters/page_layout/Alignment.h"
#include "filters/page_layout/Params.h"
#include "filters/page_layout/Settings.h"
#include "filters/page_split/Dependencies.h"
#include "filters/page_split/LayoutType.h"
#include "filters/page_split/PageLayout.h"
#include "filters/page_split/Params.h"
#include "filters/page_split/Settings.h"
#include "filters/select_content/Dependencies.h"
#include "filters/select_content/Params.h"
#include "filters/select_content/Settings.h"

namespace {
constexpr size_t HEADER_SIZE = 12;

void check(const bool ok, const char* rule) {
  if (!ok) {
    std::fprintf(stderr, "Rule broken: %s\n", rule);
    std::abort();
  }
}

uint16_t read16(const uint8_t* p) {
  return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}

struct Fixture {
  QTemporaryDir tempDir;
  QString inputDir;
  QString outDir;
  QString p1Path;
  QString p2Path;
  std::vector<ImageInfo> images;

  Fixture() {
    if (!tempDir.isValid()) {
      std::abort();
    }
    inputDir = tempDir.filePath(QStringLiteral("in"));
    outDir = tempDir.filePath(QStringLiteral("out"));
    if (!QDir().mkpath(inputDir) || !QDir().mkpath(outDir)) {
      std::abort();
    }

    p1Path = QDir(inputDir).filePath(QStringLiteral("p1.png"));
    p2Path = QDir(inputDir).filePath(QStringLiteral("p2.png"));

    QImage img1(32, 48, QImage::Format_RGB32);
    img1.fill(QColor(240, 240, 240));
    if (!img1.save(p1Path, "PNG")) {
      std::abort();
    }

    QImage img2(48, 32, QImage::Format_Grayscale8);
    img2.fill(220);
    if (!img2.save(p2Path, "PNG")) {
      std::abort();
    }

    images.emplace_back(ImageId(p1Path), ImageMetadata(QSize(32, 48), Dpi(300, 300)), 1, false, false);
    images.emplace_back(ImageId(p2Path), ImageMetadata(QSize(48, 32), Dpi(300, 300)), 2, false, false);

    // Pre-create one output TIFF for p1 so PreviewRenderer::OUTPUT can succeed.
    auto pages = std::make_shared<ProjectPages>(images, Qt::LeftToRight);
    ProjectSession s = ProjectSession::createNew(pages, outDir, inputDir, ProjectProfile(), false,
                                                 ProjectSession::LoadMode::WithoutSideEffects);
    const PageSequence seq = s.pages->toPageSequence(PAGE_VIEW);
    if (seq.numPages() == 0) {
      std::abort();
    }
    const QString outTif = s.outFileNameGen.filePathFor(seq.pageAt(0).id());
    if (!TiffWriter::writeImage(outTif, img1)) {
      std::abort();
    }
  }
};

const Fixture& fixture() {
  static const Fixture f;
  return f;
}

void populatePageSettings(const ProjectSession& session, const PageInfo& page, const uint8_t* data) {
  const OrthogonalRotation rot((data[7] & 0x03) * 90);
  session.stages->fixOrientationFilter()->settings()->applyRotation(page.imageId(), rot);

  ImageTransformation xform(QRectF(QPointF(0.0, 0.0), page.metadata().size()), page.metadata().dpi());
  xform.setPreRotation(rot);
  const QRectF orientedRect = xform.resultingRect();

  page_split::PageLayout splitLayout;
  const page_split::LayoutType layoutType
      = (page.imageSubPages() == 2) ? page_split::TWO_PAGES : page_split::SINGLE_PAGE_UNCUT;
  if (page.imageSubPages() == 2) {
    const double midX = orientedRect.center().x();
    splitLayout = page_split::PageLayout(orientedRect, QLineF(midX, orientedRect.top(), midX, orientedRect.bottom()));
  } else {
    splitLayout = page_split::PageLayout(orientedRect);
  }
  const page_split::Dependencies splitDeps(page.metadata().size(), rot, QPolygonF(orientedRect), layoutType);
  page_split::Settings::UpdateAction splitAction;
  splitAction.setLayoutType(layoutType);
  splitAction.setParams(page_split::Params(splitLayout, splitDeps, MODE_MANUAL));
  session.stages->pageSplitFilter()->settings()->updatePage(page.imageId(), splitAction);

  if (!splitLayout.isNull()) {
    xform.setPreCropArea(splitLayout.pageOutline(page.id().subPage()));
  }

  const double deskewAngle = std::clamp(static_cast<int8_t>(data[8]) * 0.5, -45.0, 45.0);
  const bool obliqueOn = (data[7] & 0x08) != 0;
  const double obliqueAngle = obliqueOn ? std::clamp((static_cast<int>(data[8]) % 11) - 5.0, -5.0, 5.0) : 0.0;
  const deskew::Dependencies deskewDeps(xform.resultingPreCropArea(), rot);
  session.stages->deskewFilter()->settings()->setPageParams(
      page.id(), deskew::Params(deskewAngle, obliqueAngle, deskewDeps, MODE_MANUAL, MODE_MANUAL));

  xform.setPostRotation(deskewAngle);
  if (obliqueAngle != 0.0) {
    xform.setPostOblique(obliqueAngle);
  }
  const QRectF deskewedRect = xform.resultingRect();

  const double fx = (data[9] & 0x0F) / 32.0;
  const double fy = ((data[9] >> 4) & 0x0F) / 32.0;
  const double fw = 0.1 + (data[10] & 0x0F) / 20.0;
  const double fh = 0.1 + ((data[10] >> 4) & 0x0F) / 20.0;
  const QRectF contentRect(deskewedRect.left() + deskewedRect.width() * fx,
                           deskewedRect.top() + deskewedRect.height() * fy, std::max(1.0, deskewedRect.width() * fw),
                           std::max(1.0, deskewedRect.height() * fh));
  const select_content::Dependencies contentDeps(xform.resultingPreCropArea());
  session.stages->selectContentFilter()->settings()->setPageParams(
      page.id(), select_content::Params(contentRect, QSizeF(20.0, 30.0), deskewedRect, contentDeps, MODE_MANUAL,
                                        MODE_MANUAL, false));

  const double marginMm = std::clamp(static_cast<int8_t>(data[11]) * 0.25, -5.0, 25.0);
  const Margins margins(marginMm, marginMm, marginMm, marginMm);
  const auto vAlign = static_cast<page_layout::Alignment::Vertical>((data[7] >> 4) & 0x03);
  const auto hAlign = static_cast<page_layout::Alignment::Horizontal>((data[7] >> 6) & 0x03);
  page_layout::Alignment alignment(vAlign, hAlign);
  alignment.setScaleToFit((data[7] & 0x08) != 0);
  session.stages->pageLayoutFilter()->settings()->setPageParams(
      page.id(), page_layout::Params(margins, deskewedRect, contentRect, QSizeF(20.0, 30.0), alignment, false));
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, const size_t size) {
  if (size < HEADER_SIZE) {
    return 0;
  }

  try {
    const Fixture& fx = fixture();

    // 1. Fuzz step name parser + roundtrip invariant.
    if (size > HEADER_SIZE) {
      const size_t nameLen = std::min<size_t>(size - HEADER_SIZE, 32);
      const QString candidate = QString::fromUtf8(fuzz::bytes(data + HEADER_SIZE, nameLen));
      PreviewRenderer::Step parsed = PreviewRenderer::FIX_ORIENTATION;
      if (PreviewRenderer::parseStep(candidate, &parsed)) {
        PreviewRenderer::Step roundtrip = PreviewRenderer::FIX_ORIENTATION;
        check(PreviewRenderer::parseStep(PreviewRenderer::stepName(parsed), &roundtrip) && (roundtrip == parsed),
              "stepName/parseStep roundtrip broken");
      }
    }

    const bool withOutputFile = (data[0] & 0x80) != 0;
    auto pages = std::make_shared<ProjectPages>(fx.images, Qt::LeftToRight);
    const ProjectSession session
        = ProjectSession::createNew(pages, withOutputFile ? fx.outDir : QString(), fx.inputDir, ProjectProfile(), false,
                                    ProjectSession::LoadMode::WithoutSideEffects);
    const PageSequence seq = session.pages->toPageSequence(PAGE_VIEW);
    if (seq.numPages() < 2) {
      std::abort();
    }

    const bool populateFilters = (data[0] & 0x20) != 0;
    if (populateFilters) {
      for (size_t i = 0; i < seq.numPages(); ++i) {
        populatePageSettings(session, seq.pageAt(i), data);
      }
    }

    const uint8_t stepByte = data[0] & 0x07;
    std::optional<PreviewRenderer::Step> step;
    if (stepByte <= 5) {
      step = static_cast<PreviewRenderer::Step>(stepByte);
    }

    const uint16_t rawMaxSize = read16(data + 1);
    const int maxSize = (rawMaxSize == 0) ? 0 : (1 + (rawMaxSize % 512));

    PreviewRenderer::Options opts;
    opts.step = step;
    opts.maxSize = maxSize;
    opts.overlay = (data[0] & 0x08) != 0;

    const size_t pageIdx = ((data[0] & 0x40) != 0) ? (1 + (data[6] % (seq.numPages() - 1))) : 0;
    const PreviewRenderer::Result res = PreviewRenderer::render(session, seq.pageAt(pageIdx), opts);
    if (res.ok()) {
      check(!res.image.isNull() && (res.image.width() > 0) && (res.image.height() > 0),
            "render ok() returned invalid image");
      if (opts.maxSize > 0) {
        check((res.image.width() <= opts.maxSize) && (res.image.height() <= opts.maxSize),
              "rendered image exceeded maxSize");
      }
    }

    // 2. Contact sheet rendering + ImageSizeLimit/overflow enforcement.
    if ((data[0] & 0x10) != 0) {
      const uint16_t rawTileSize = read16(data + 3);
      const uint8_t rawColumns = data[5];
      const uint8_t rawPageCount = data[6];
      const bool limitTest = (data[7] & 0x04) != 0;

      PreviewRenderer::ContactSheetOptions csOpts;
      csOpts.step = step;
      csOpts.overlay = opts.overlay;

      size_t pageCount = 0;
      if (limitTest) {
        switch (rawColumns & 0x03) {
          case 0:
            csOpts.tileSize = ImageSizeLimit::MAX_SIDE;
            csOpts.columns = 2 + (rawColumns % 4);
            pageCount = 4 + (rawPageCount % 8);
            break;
          case 1:
            csOpts.tileSize = std::numeric_limits<int>::max();
            csOpts.columns = 2;
            pageCount = 2;
            break;
          case 2:
            csOpts.tileSize = 1000;
            csOpts.columns = 32;
            pageCount = 64;
            break;
          default:
            csOpts.tileSize = 12000;
            csOpts.columns = 2;
            pageCount = 10;
            break;
        }
      } else {
        csOpts.tileSize = (rawTileSize == 0xFFFF) ? std::numeric_limits<int>::min()
                                                  : ((rawTileSize == 0) ? 0 : (1 + (rawTileSize % 256)));
        csOpts.columns = (rawTileSize == 0xFFFF) ? std::numeric_limits<int>::max() : (rawColumns % 9);
        pageCount = (rawTileSize == 0xFFFF) ? 1 : (rawPageCount % 9);
      }

      std::vector<std::pair<int, PageInfo>> sheetPages;
      sheetPages.reserve(pageCount);
      for (size_t i = 0; i < pageCount; ++i) {
        const size_t idx = i % seq.numPages();
        sheetPages.emplace_back(static_cast<int>(i), seq.pageAt(idx));
      }

      const PreviewRenderer::ContactSheetResult csRes
          = PreviewRenderer::renderContactSheet(session, sheetPages, csOpts);
      if (sheetPages.empty()) {
        check(!csRes.ok(), "empty contact sheet succeeded unexpectedly");
      } else if (csRes.ok()) {
        check(!csRes.image.isNull() && (csRes.columns >= 1) && (csRes.rows >= 1),
              "contact sheet ok() returned invalid dimensions");
        check(csRes.tiles.size() == sheetPages.size(), "contact sheet tile count mismatch");
        check((csRes.image.width() <= ImageSizeLimit::MAX_SIDE) && (csRes.image.height() <= ImageSizeLimit::MAX_SIDE),
              "contact sheet side exceeded ImageSizeLimit::MAX_SIDE");
        check((static_cast<qint64>(csRes.image.width()) * csRes.image.height()) <= ImageSizeLimit::MAX_PIXELS,
              "contact sheet pixels exceeded ImageSizeLimit::MAX_PIXELS");
      }
    }
  } catch (const std::bad_alloc&) {
    return 0;
  }

  return 0;
}
