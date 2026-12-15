// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ProjectEditApplier.h"

#include <algorithm>
#include <map>
#include <set>
#include <utility>

#include "Dpi.h"
#include "ImageFileInfo.h"
#include "ImageTransformation.h"
#include "Margins.h"
#include "OrthogonalRotation.h"
#include "PageGeometry.h"
#include "PageSequence.h"
#include "ProjectEditSelectors.h"
#include "ProjectPages.h"
#include "ProjectProfile.h"
#include "ProjectSession.h"
#include "StageSequence.h"
#include "UnitsConverter.h"
#include "filters/deskew/Dependencies.h"
#include "filters/deskew/Params.h"
#include "filters/deskew/Settings.h"
#include "filters/fix_orientation/ImageTrim.h"
#include "filters/fix_orientation/Settings.h"
#include "filters/output/OutputOptions.h"
#include "filters/page_layout/OutputSizeOptions.h"
#include "filters/page_layout/Params.h"
#include "filters/page_layout/Settings.h"
#include "filters/page_layout/Utils.h"
#include "filters/page_split/Dependencies.h"
#include "filters/page_split/PageLayout.h"
#include "filters/page_split/Params.h"
#include "filters/page_split/Settings.h"
#include "filters/select_content/Dependencies.h"
#include "filters/select_content/DetectionOptions.h"
#include "filters/select_content/Params.h"
#include "filters/select_content/Settings.h"

namespace {

using project_edit_detail::ResolvedImageEdit;
using project_edit_detail::ResolvedPageEdit;

template <typename T>
void assignIfSet(const std::optional<T>& src, T& dst) {
  if (src) {
    dst = *src;
  }
}

page_layout::Alignment mergeAlignment(page_layout::Alignment base, const ProjectEditApplier::AlignmentPatch& patch) {
  if (patch.vertical) {
    base.setVertical(*patch.vertical);
  }
  if (patch.horizontal) {
    base.setHorizontal(*patch.horizontal);
  }
  if (patch.isNull) {
    base.setNull(*patch.isNull);
  }
  if (patch.scaleToFit) {
    base.setScaleToFit(*patch.scaleToFit);
  }
  return base;
}

void applyPdfPatch(const ProjectEditApplier::PdfPatch& patch, ProcessingOptions::Pdf& pdf) {
  assignIfSet(patch.colorCompression, pdf.colorCompression);
  assignIfSet(patch.colorQuality, pdf.colorQuality);
  assignIfSet(patch.backgroundScale, pdf.backgroundScale);
  assignIfSet(patch.paletteCompression, pdf.paletteCompression);
  assignIfSet(patch.paletteQuality, pdf.paletteQuality);
  assignIfSet(patch.bitonalCompression, pdf.bitonalCompression);
  assignIfSet(patch.pdfA, pdf.pdfA);
  assignIfSet(patch.textLayer, pdf.textLayer);
}

void applyTiffCompressionPatch(const ProjectEditApplier::TiffCompressionPatch& patch, TiffWriter::Compression& tiff) {
  assignIfSet(patch.bw, tiff.bw);
  assignIfSet(patch.color, tiff.color);
  assignIfSet(patch.jpegQuality, tiff.jpegQuality);
  assignIfSet(patch.palette, tiff.palette);
}

void applyProjectToProcessingOptions(const ProjectEditApplier::ProjectPatch& patch, ProcessingOptions& opts) {
  assignIfSet(patch.ocrLanguages, opts.ocr.languages);
  assignIfSet(patch.ocrPageLayout, opts.ocr.pageLayout);
  assignIfSet(patch.exportFormats, opts.formats);
  if (patch.pdf) {
    applyPdfPatch(*patch.pdf, opts.pdf);
  }
  if (patch.tiffCompression) {
    applyTiffCompressionPatch(*patch.tiffCompression, opts.tiffCompression);
  }
  assignIfSet(patch.blackOnWhiteDetection, opts.blackOnWhiteDetection);
  assignIfSet(patch.blackOnWhiteAtOutput, opts.blackOnWhiteAtOutput);
}

double mmToUnits(const double mm, const Units targetUnits) {
  if ((targetUnits == MILLIMETRES) || (targetUnits == PIXELS)) {
    return mm;
  }
  double h = mm;
  double v = mm;
  UnitsConverter((Dpi())).convert(h, v, MILLIMETRES, targetUnits);
  return h;
}

QSizeF sizeMMToUnits(const QSizeF& sizeMM, const Units targetUnits) {
  if (!sizeMM.isValid() || (targetUnits == MILLIMETRES) || (targetUnits == PIXELS)) {
    return sizeMM;
  }
  if ((sizeMM.width() <= 0.0) && (sizeMM.height() <= 0.0)) {
    return QSizeF(0.0, 0.0);
  }
  return QSizeF(mmToUnits(sizeMM.width(), targetUnits), mmToUnits(sizeMM.height(), targetUnits));
}

page_layout::OutputSizeOptions mergeOutputSizeOptions(page_layout::OutputSizeOptions base,
                                                      const ProjectEditApplier::OutputSizeOptionsPatch& patch,
                                                      const Units targetUnits) {
  if (patch.ownTargetSize) {
    base.setOwnTargetSize(*patch.ownTargetSize);
  }
  if (patch.targetSizeMM) {
    base.setTargetSizeMM(sizeMMToUnits(*patch.targetSizeMM, targetUnits));
  }
  if (patch.maxEnlargePercent) {
    base.setMaxEnlargePercent(*patch.maxEnlargePercent);
  }
  if (patch.minReducePercent) {
    base.setMinReducePercent(*patch.minReducePercent);
  }
  return base;
}

template <typename Target>
void applyPageDetection(const ProjectEditApplier::PageDetectionPatch& patch, Target& target, Units units) {
  if (patch.boxMM) {
    target.setPageDetectionBox(sizeMMToUnits(*patch.boxMM, units));
  }
  if (patch.tolerance) {
    target.setPageDetectionTolerance(*patch.tolerance);
  }
}

void applyProjectDefaults(const ProjectEditApplier::ProjectPatch& project, DefaultParams& target) {
  if (project.outputSizeOptions) {
    target.pageLayout.outputSizeOptions
        = mergeOutputSizeOptions(target.pageLayout.outputSizeOptions, *project.outputSizeOptions, target.units);
  }
  if (project.pageDetection) {
    applyPageDetection(*project.pageDetection, target.selectContent, target.units);
  }
}

void applyProjectSettings(const ProjectEditApplier::ProjectPatch& project, StageSequence& stages) {
  applyProjectToProcessingOptions(project, *stages.processingOptions());
  if (project.outputSizeOptions) {
    const auto plSettings = stages.pageLayoutFilter()->settings();
    plSettings->setOutputSizeOptions(
        mergeOutputSizeOptions(plSettings->outputSizeOptions(), *project.outputSizeOptions, MILLIMETRES));
  }
  if (project.pageDetection) {
    applyPageDetection(*project.pageDetection, *stages.selectContentFilter()->settings(), MILLIMETRES);
  }
}

OrthogonalRotation rotationFromDegrees(const int deg) {
  OrthogonalRotation rot;
  for (int i = 0; i < (deg / 90); ++i) {
    rot.nextClockwiseDirection();
  }
  return rot;
}

Margins mergeMargins(const ProjectEditApplier::MarginsPatch& patch, const Margins& base, Units units) {
  const auto merge
      = [units](const std::optional<double>& mm, double current) { return mm ? mmToUnits(*mm, units) : current; };
  return Margins(merge(patch.left, base.left()), merge(patch.top, base.top()), merge(patch.right, base.right()),
                 merge(patch.bottom, base.bottom()));
}

void applyDefaultMargins(const ProjectEditApplier::MarginsPatch& margins, DefaultParams& target) {
  auto& pl = target.pageLayout;
  pl.hardMargins = mergeMargins(margins, pl.hardMargins, target.units);
  assignIfSet(margins.autoMargins, pl.autoMargins);
  if (margins.alignment) {
    pl.alignment = mergeAlignment(pl.alignment, *margins.alignment);
  }
}

select_content::DetectionOptions mergeDetectionOptions(select_content::DetectionOptions base,
                                                       const ProjectEditApplier::DetectionOptionsPatch& patch) {
  if (patch.fillFactor) {
    base.setFillFactor(*patch.fillFactor);
  }
  if (patch.borderTolerance) {
    base.setBorderTolerance(*patch.borderTolerance);
  }
  if (patch.ignorePageBox) {
    base.setIgnorePageBox(*patch.ignorePageBox);
  }
  return base;
}

void applyDefaultSelectContent(const ProjectEditApplier::SelectContentPatch& patch, DefaultParams& target) {
  auto& sc = target.selectContent;
  if (patch.mode) {
    sc.contentDetectEnabled = (*patch.mode == MODE_AUTO);
  }
  assignIfSet(patch.pageDetectionMode, sc.pageDetectMode);
  if (patch.pageRectSizeMM) {
    sc.pageRectSize = sizeMMToUnits(*patch.pageRectSizeMM, target.units);
  }
  assignIfSet(patch.fineTuneCorners, sc.fineTuneCorners);
  if (patch.detectionOptions) {
    sc.detectionOptions = mergeDetectionOptions(sc.detectionOptions, *patch.detectionOptions);
  }
}

void applyDefaultsToDefaultParams(const ProjectEditApplier::StepPatches& defaults, DefaultParams& target) {
  if (defaults.fixOrientation && defaults.fixOrientation->rotationDeg) {
    target.fixOrientation.imageRotation = rotationFromDegrees(*defaults.fixOrientation->rotationDeg);
  }
  if (defaults.pageSplit) {
    assignIfSet(defaults.pageSplit->layoutType, target.pageSplit.layoutType);
    assignIfSet(defaults.pageSplit->detectionMethod, target.pageSplit.detectionMethod);
  }
  if (defaults.deskew) {
    auto& dk = target.deskew;
    if (defaults.deskew->angleDegGui) {
      dk.deskewAngleDeg = deskew::spinBoxToDegrees(*defaults.deskew->angleDegGui);
      dk.mode = defaults.deskew->mode.value_or(MODE_MANUAL);
    } else if (defaults.deskew->mode) {
      dk.mode = *defaults.deskew->mode;
    }
    if (defaults.deskew->obliqueMode) {
      dk.autoOblique = (*defaults.deskew->obliqueMode == MODE_AUTO);
    }
    assignIfSet(defaults.deskew->detection, dk.detection);
  }
  if (defaults.selectContent) {
    applyDefaultSelectContent(*defaults.selectContent, target);
  }
  if (defaults.margins) {
    applyDefaultMargins(*defaults.margins, target);
  }
  if (defaults.output) {
    defaults.output->applyTo(target.outputOptions);
  }
}

page_split::LayoutType effectiveSplitLayoutType(const ProjectEditApplier::PageSplitPatch& ps,
                                                const page_split::LayoutType fallback) {
  if (ps.layoutType) {
    return *ps.layoutType;
  }
  if (ps.splitLines.size() == 2) {
    return page_split::PAGE_PLUS_OFFCUT;
  }
  if (ps.splitLines.size() == 1) {
    return (fallback == page_split::PAGE_PLUS_OFFCUT) ? page_split::PAGE_PLUS_OFFCUT : page_split::TWO_PAGES;
  }
  return fallback;
}

bool applyHalfRemoval(ProjectPages& pages,
                      const ImageId& id,
                      const ProjectEditApplier::ImagePatches& patch,
                      QString* error) {
  // Restore first so a single edit can switch which half is visible.
  if (patch.leftHalfRemoved == false) {
    pages.unremovePage(PageId(id, PageId::LEFT_PAGE));
  }
  if (patch.rightHalfRemoved == false) {
    pages.unremovePage(PageId(id, PageId::RIGHT_PAGE));
  }
  const auto remove = [&](PageId::SubPage side) {
    const PageInfo info = pages.findImageInfo(id);
    if (side == PageId::LEFT_PAGE ? info.leftHalfRemoved() : info.rightHalfRemoved()) {
      return true;
    }
    if (info.imageSubPages() < 2) {
      if (error) {
        *error = QStringLiteral("cannot remove half of single-page image \"%1\".").arg(id.filePath());
      }
      return false;
    }
    pages.removePages({PageId(id, side)});
    return true;
  };
  return (!patch.leftHalfRemoved.value_or(false) || remove(PageId::LEFT_PAGE))
         && (!patch.rightHalfRemoved.value_or(false) || remove(PageId::RIGHT_PAGE));
}

bool isPageShadowedByDefaults(const ProjectEditApplier::StepPatches& defaults,
                              const PageId& pid,
                              StageSequence& stages) {
  if (defaults.fixOrientation && !stages.fixOrientationFilter()->settings()->isRotationNull(pid.imageId())) {
    return true;
  }
  if (defaults.pageSplit && (stages.pageSplitFilter()->settings()->getPageRecord(pid.imageId()).params() != nullptr)) {
    return true;
  }
  if (defaults.deskew && !stages.deskewFilter()->settings()->isParamsNull(pid)) {
    return true;
  }
  if (defaults.selectContent && !stages.selectContentFilter()->settings()->isParamsNull(pid)) {
    return true;
  }
  if (defaults.margins && (stages.pageLayoutFilter()->settings()->getPageParams(pid) != nullptr)) {
    return true;
  }
  if (defaults.output && stages.outputFilter()->hasOutputParams(pid)) {
    return true;
  }
  return false;
}

void countDefaultsShadowedPages(const ProjectEditApplier::StepPatches& defaults,
                                const PageSequence& allPages,
                                StageSequence& stages,
                                ProjectEditApplier::ApplyReport* report) {
  for (const PageInfo& page : allPages) {
    const PageId& pid = page.id();
    if (isPageShadowedByDefaults(defaults, pid, stages)) {
      report->defaultsShadowedPages.insert(pid);
    }
  }
}

void applyFixOrientationPatch(const ProjectEditApplier::FixOrientationPatch& fo,
                              const ImageId& imageId,
                              StageSequence& stages,
                              ProjectEditApplier::ApplyReport& report) {
  if (fo.rotationDeg) {
    const OrthogonalRotation rot = rotationFromDegrees(*fo.rotationDeg);
    stages.fixOrientationFilter()->settings()->applyRotation(imageId, rot);
    report.explicitOrientationImages.insert(imageId);
  }
  if (fo.trim) {
    fix_orientation::ImageTrim trim = stages.fixOrientationFilter()->settings()->getTrim(imageId);
    assignIfSet(fo.trim->enabled, trim.enabled);
    assignIfSet(fo.trim->left, trim.left);
    assignIfSet(fo.trim->top, trim.top);
    assignIfSet(fo.trim->right, trim.right);
    assignIfSet(fo.trim->bottom, trim.bottom);
    stages.fixOrientationFilter()->settings()->setTrim(imageId, trim);
  }
}

QLineF lineSpecToQLineF(const QRectF& fullRect, const ProjectEditApplier::SplitLineSpec& spec) {
  return QLineF(
      QPointF(fullRect.left() + spec.p1.x() * fullRect.width(), fullRect.top() + spec.p1.y() * fullRect.height()),
      QPointF(fullRect.left() + spec.p2.x() * fullRect.width(), fullRect.top() + spec.p2.y() * fullRect.height()));
}

page_split::PageLayout buildPageLayoutFromSplitLines(const QRectF& fullRect,
                                                     const page_split::LayoutType layoutType,
                                                     const std::vector<ProjectEditApplier::SplitLineSpec>& splitLines) {
  const QLineF cutter1 = lineSpecToQLineF(fullRect, splitLines[0]);
  if (layoutType == page_split::PAGE_PLUS_OFFCUT) {
    if (splitLines.size() == 2) {
      return page_split::PageLayout(fullRect, cutter1, lineSpecToQLineF(fullRect, splitLines[1]));
    }
    const double midX = 0.5 * (splitLines[0].p1.x() + splitLines[0].p2.x());
    if (midX < 0.5) {
      return page_split::PageLayout(fullRect, cutter1, QLineF(fullRect.topRight(), fullRect.bottomRight()));
    }
    return page_split::PageLayout(fullRect, QLineF(fullRect.topLeft(), fullRect.bottomLeft()), cutter1);
  }
  return page_split::PageLayout(fullRect, cutter1);
}

void applyPageSplitPatch(const ProjectEditApplier::PageSplitPatch& ps,
                         const PageInfo& info,
                         ProjectPages& pages,
                         StageSequence& stages) {
  const ImageId& imageId = info.imageId();
  const auto splitSettings = stages.pageSplitFilter()->settings();
  if (ps.detectionMethod) {
    splitSettings->setDetectionMethod(imageId, *ps.detectionMethod);
  }
  const auto existing = splitSettings->getPageRecord(imageId);
  const auto layoutType = effectiveSplitLayoutType(ps, existing.combinedLayoutType());
  page_split::Settings::UpdateAction action;
  if (ps.layoutType || !ps.splitLines.empty()) {
    action.setLayoutType(layoutType);
  }
  if (!ps.splitLines.empty() || (ps.mode == MODE_MANUAL && layoutType == page_split::SINGLE_PAGE_UNCUT)) {
    const auto xform = page_geometry::orientedImage(stages, info, info.metadata().size());
    const QRectF rect = xform.resultingRect();
    const auto layout = ps.splitLines.empty() ? page_split::PageLayout(rect)
                                              : buildPageLayoutFromSplitLines(rect, layoutType, ps.splitLines);
    const page_split::Dependencies deps(info.metadata().size(), xform.preRotation(), xform.origPreCropArea(),
                                        layoutType);
    action.setParams(page_split::Params(layout, deps, MODE_MANUAL));
  } else if (ps.mode == MODE_AUTO) {
    action.clearParams();
  } else if (ps.mode == MODE_MANUAL && existing.params()) {
    auto params = *existing.params();
    params.setSplitLineMode(MODE_MANUAL);
    action.setParams(params);
  }
  splitSettings->updatePage(imageId, action);

  if (layoutType == page_split::AUTO_LAYOUT_TYPE) {
    pages.autoSetLayoutTypeFor(imageId, stages.fixOrientationFilter()->settings()->getRotationFor(imageId));
  } else {
    pages.setLayoutTypeFor(
        imageId, layoutType == page_split::TWO_PAGES ? ProjectPages::TWO_PAGE_LAYOUT : ProjectPages::ONE_PAGE_LAYOUT);
  }
}

void applyDeskewPatch(const ProjectEditApplier::DeskewPatch& dk, const PageId& pid, StageSequence& stages) {
  const auto dkSettings = stages.deskewFilter()->settings();
  const std::unique_ptr<deskew::Params> existing = dkSettings->getPageParams(pid);
  const deskew::Dependencies deps = existing ? existing->dependencies() : deskew::Dependencies();
  const deskew::SkewDetection det = dk.detection.value_or(existing ? existing->detection() : deskew::DETECT_CONTENT);

  double internalDeg = existing ? existing->deskewAngle() : 0.0;
  AutoManualMode mode = existing ? existing->mode() : MODE_AUTO;
  if (dk.angleDegGui) {
    internalDeg = deskew::spinBoxToDegrees(*dk.angleDegGui);
    mode = dk.mode.value_or(MODE_MANUAL);
  } else if (dk.mode) {
    mode = *dk.mode;
  }

  double oblique = existing ? existing->obliqueAngle() : 0.0;
  AutoManualMode obliqueMode = existing ? existing->obliqueMode() : MODE_AUTO;
  if (dk.obliqueDeg) {
    oblique = *dk.obliqueDeg;
    obliqueMode = dk.obliqueMode.value_or(MODE_MANUAL);
  } else if (dk.obliqueMode) {
    obliqueMode = *dk.obliqueMode;
  }

  dkSettings->setPageParams(pid, deskew::Params(internalDeg, oblique, deps, mode, obliqueMode, det));
}

void applySelectContentOptions(const ProjectEditApplier::SelectContentPatch& sc,
                               const StageSequence& stages,
                               select_content::Params& updated) {
  if (sc.pageDetectionMode) {
    updated.setPageDetectionMode(*sc.pageDetectionMode);
  }
  if (sc.fineTuneCorners) {
    updated.setFineTuneCornersEnabled(*sc.fineTuneCorners);
  }
  if (sc.detectionOptions) {
    const auto base = updated.detectionOptions().value_or(stages.defaultParams()->selectContent.detectionOptions);
    updated.setDetectionOptions(mergeDetectionOptions(base, *sc.detectionOptions));
  }
}

QRectF scaleNormalizedRect(const QRectF& refRect, const QRectF& relRect) {
  return QRectF(refRect.left() + relRect.x() * refRect.width(), refRect.top() + relRect.y() * refRect.height(),
                relRect.width() * refRect.width(), relRect.height() * refRect.height());
}

select_content::Dependencies buildSelectContentDeps(const ProjectEditApplier::SelectContentPatch& sc,
                                                    const select_content::Params* existing,
                                                    const select_content::Params& updated,
                                                    const ImageTransformation& xform) {
  const bool forceOutline = sc.pageRectRel.has_value() || sc.contentBoxRel.has_value();
  const QPolygonF outline = forceOutline ? xform.resultingPreCropArea()
                                         : (existing ? existing->dependencies().rotatedPageOutline() : QPolygonF());
  AutoManualMode depsPageMode = updated.pageDetectionMode();
  if (!sc.pageRectRel && sc.pageDetectionMode && (*sc.pageDetectionMode != MODE_MANUAL)) {
    depsPageMode = MODE_MANUAL;
  }
  const bool depsFineTune = (!sc.pageRectRel && sc.fineTuneCorners && existing) ? existing->isFineTuningEnabled()
                                                                                : updated.isFineTuningEnabled();
  if (sc.contentBoxRel) {
    return select_content::Dependencies(outline, updated.contentDetectionMode(), depsPageMode, depsFineTune,
                                        updated.detectionOptions());
  }
  const bool forceContentUpdate
      = (sc.mode && (*sc.mode != MODE_MANUAL)) || (sc.pageRectRel && (updated.contentDetectionMode() != MODE_MANUAL));
  const AutoManualMode depsContentMode
      = forceContentUpdate ? ((updated.contentDetectionMode() == MODE_AUTO) ? MODE_DISABLED : MODE_AUTO)
                           : (existing ? existing->contentDetectionMode() : updated.contentDetectionMode());
  const std::optional<select_content::DetectionOptions> depsDetOpts
      = existing ? existing->detectionOptions() : std::nullopt;
  select_content::Dependencies deps(outline, depsContentMode, depsPageMode, depsFineTune, depsDetOpts);
  if (sc.detectionOptions) {
    deps.assumeDefaultDetectionOptionsIfUnknown();
  }
  return deps;
}

void applySelectContentPatch(const ProjectEditApplier::SelectContentPatch& sc,
                             const PageInfo& info,
                             StageSequence& stages) {
  const PageId& pid = info.id();
  const auto scSettings = stages.selectContentFilter()->settings();
  const std::unique_ptr<select_content::Params> existing = scSettings->getPageParams(pid);
  select_content::Params updated = existing ? *existing : select_content::Params(select_content::Dependencies());
  applySelectContentOptions(sc, stages, updated);

  auto xform = page_geometry::orientedImage(stages, info, info.metadata().size());
  const auto split = stages.pageSplitFilter()->settings()->getPageRecord(pid.imageId());
  page_geometry::applyStoredSplitAndDeskew(xform, stages, pid, split.params());
  if (sc.pageRectRel) {
    updated.setPageRect(scaleNormalizedRect(xform.resultingRect(), *sc.pageRectRel));
    if (!sc.pageDetectionMode) {
      updated.setPageDetectionMode(MODE_MANUAL);
    }
  }
  if (sc.contentBoxRel) {
    const bool hasMeasuredPageRect
        = sc.pageRectRel.has_value()
          || (existing && !existing->pageRect().isEmpty() && !existing->dependencies().rotatedPageOutline().isEmpty());
    const QRectF refRect
        = sc.pageRectRel ? updated.pageRect() : (hasMeasuredPageRect ? existing->pageRect() : xform.resultingRect());
    const QRectF contentRect = scaleNormalizedRect(refRect, *sc.contentBoxRel);
    const QSizeF contentSizeMM = page_layout::Utils::calcRectSizeMM(xform, contentRect);
    updated.setPageRect(refRect);
    updated.setContentRect(contentRect);
    updated.setContentSizeMM(contentSizeMM);
    updated.setContentDetectionMode(sc.mode.value_or(MODE_MANUAL));
    stages.pageLayoutFilter()->settings()->setContentSizeMM(pid, contentSizeMM);
  } else if (sc.mode) {
    updated.setContentDetectionMode(*sc.mode);
    if ((*sc.mode == MODE_AUTO) || (*sc.mode == MODE_DISABLED)) {
      updated.setContentRect(QRectF());
      updated.setContentSizeMM(QSizeF());
    }
  }
  updated.setDependencies(buildSelectContentDeps(sc, existing.get(), updated, xform));
  scSettings->setPageParams(pid, updated);
}

void applyMarginsPatch(const ProjectEditApplier::MarginsPatch& mg, const PageId& pid, StageSequence& stages) {
  const auto plSettings = stages.pageLayoutFilter()->settings();
  if (mg.top || mg.bottom || mg.left || mg.right) {
    plSettings->setHardMarginsMM(pid, mergeMargins(mg, plSettings->getHardMarginsMM(pid), MILLIMETRES));
  }
  if (mg.autoMargins) {
    plSettings->setPageAutoMarginsEnabled(pid, *mg.autoMargins);
  }
  if (mg.alignment) {
    const page_layout::Alignment merged = mergeAlignment(plSettings->getPageAlignment(pid), *mg.alignment);
    plSettings->setPageAlignment(pid, merged);
  }
}

void applyOutputPatch(const output::Filter::PageSettingsPatch& op,
                      const PageId& pid,
                      StageSequence& stages,
                      ProjectEditApplier::ApplyReport* report) {
  stages.outputFilter()->applyPageSettings(pid, op);
  if (op.setsColorMode && report) {
    report->explicitColorModePages.insert(pid);
  }
}

// Only the two image filters can change which pages a selector denotes. Copy their
// settings for each touched image once, preserving the distinction between absent and Auto.
void copyImageSettings(const StageSequence& from, StageSequence& to, const ImageId& id) {
  const auto& orientation = from.fixOrientationFilter()->settings();
  const auto& target = to.fixOrientationFilter()->settings();
  if (!orientation->isRotationNull(id)) {
    target->applyRotation(id, orientation->getRotationFor(id));
  }
  target->setTrim(id, orientation->getTrim(id));

  const auto& split = from.pageSplitFilter()->settings();
  const auto& dest = to.pageSplitFilter()->settings();
  const auto record = split->getPageRecord(id);
  page_split::Settings::UpdateAction action;
  if (record.layoutType()) {
    action.setLayoutType(*record.layoutType());
  }
  if (record.params()) {
    action.setParams(*record.params());
  } else {
    action.clearParams();
  }
  dest->updatePage(id, action);
  if (split->isDetectionMethodSet(id)) {
    dest->setDetectionMethod(id, split->detectionMethod(id));
  }
}

class ImageEditPlan {
 public:
  ImageEditPlan(const std::shared_ptr<ProjectPages>& pages, const StageSequence& source, const DefaultParams& defaults)
      : m_pages(*pages), m_stages(pages), m_source(source), m_defaults(defaults) {
    m_stages.pageSplitFilter()->settings()->setLayoutTypeForAllPages(
        source.pageSplitFilter()->settings()->defaultLayoutType());
  }

  bool prepare(const std::vector<ProjectEditApplier::ImageEditEntry>& entries, QString* error) {
    std::vector<ResolvedImageEdit> edits;
    if (!project_edit_detail::resolveEdits(entries, m_pages.toPageSequence(IMAGE_VIEW), QStringLiteral("imageEdits"),
                                           edits, error, [](const auto& entry) { return &entry.images; })) {
      return false;
    }
    for (const auto& edit : edits) {
      for (const auto& id : edit.targets) {
        if (m_touched.insert(id).second) {
          copyImageSettings(m_source, m_stages, id);
        }
        if (!apply(id, edit.patches, error)) {
          return false;
        }
      }
    }
    return true;
  }

  void commitSettings(StageSequence& stages, ProjectEditApplier::ApplyReport* report) {
    for (const auto& id : m_touched) {
      copyImageSettings(m_stages, stages, id);
    }
    if (report) {
      report->explicitDpiImages.merge(m_changes.explicitDpiImages);
      report->explicitOrientationImages.merge(m_changes.explicitOrientationImages);
    }
  }

 private:
  bool apply(const ImageId& id, const ProjectEditApplier::ImagePatches& patch, QString* error) {
    PageInfo info = m_pages.findImageInfo(id);
    if (patch.dpi) {
      m_pages.updateImageMetadata(id, ImageMetadata(info.metadata().size(), *patch.dpi));
      info = m_pages.findImageInfo(id);
      m_changes.explicitDpiImages.insert(id);
    }
    m_stages.fixOrientationFilter()->loadDefaultSettings(info, m_defaults.fixOrientation);
    m_stages.pageSplitFilter()->loadDefaultSettings(info, m_defaults.pageSplit);
    if (patch.fixOrientation) {
      applyFixOrientationPatch(*patch.fixOrientation, id, m_stages, m_changes);
    }
    if (patch.pageSplit) {
      applyPageSplitPatch(*patch.pageSplit, info, m_pages, m_stages);
    } else if (patch.fixOrientation && patch.fixOrientation->rotationDeg) {
      m_stages.pageSplitFilter()->pageOrientationUpdate(
          id, m_stages.fixOrientationFilter()->settings()->getRotationFor(id));
    }
    return applyHalfRemoval(m_pages, id, patch, error);
  }

  ProjectPages& m_pages;
  StageSequence m_stages;
  const StageSequence& m_source;
  const DefaultParams& m_defaults;
  std::set<ImageId> m_touched;
  ProjectEditApplier::ApplyReport m_changes;
};

void applyEditToPages(const ResolvedPageEdit& edit, StageSequence& stages, ProjectEditApplier::ApplyReport* report) {
  const ProjectEditApplier::StepPatches& p = edit.patches;
  for (const PageInfo& info : edit.targets) {
    const PageId& pid = info.id();
    // Ensure uninitialized pages inherit project/profile defaults before applying partial edits.
    stages.loadDefaultSettings(info);

    if (p.deskew) {
      applyDeskewPatch(*p.deskew, pid, stages);
    }
    if (p.selectContent) {
      applySelectContentPatch(*p.selectContent, info, stages);
    }
    if (p.margins) {
      applyMarginsPatch(*p.margins, pid, stages);
    }
    if (p.output) {
      applyOutputPatch(*p.output, pid, stages, report);
    }
  }
}

}  // namespace

void ProjectEditApplier::applyToStartValues(const Document& doc, ProjectProfile& startValues) {
  if (doc.project) {
    applyProjectToProcessingOptions(*doc.project, startValues.processingOptions);
    if (doc.project->layoutDirection) {
      startValues.defaults.pageSplit.pageOrder = *doc.project->layoutDirection;
    }
    applyProjectDefaults(*doc.project, startValues.defaults);
  }
  if (doc.defaults) {
    applyDefaultsToDefaultParams(*doc.defaults, startValues.defaults);
  }
}

bool ProjectEditApplier::applyImageDpisToFiles(const Document& doc,
                                               std::vector<ImageFileInfo>* files,
                                               QString* error,
                                               std::set<ImageId>* dpiAppliedImages) {
  if (!files) {
    return true;
  }
  const bool hasDpiEdit = std::any_of(doc.imageEdits.begin(), doc.imageEdits.end(),
                                      [](const ImageEditEntry& entry) { return entry.patches.dpi.has_value(); });
  if (!hasDpiEdit) {
    return true;
  }

  PageSequence allImages;
  std::map<ImageId, std::pair<size_t, size_t>> indexById;
  for (size_t fileIdx = 0; fileIdx < files->size(); ++fileIdx) {
    const ImageFileInfo& file = (*files)[fileIdx];
    const QString absPath = file.fileInfo().absoluteFilePath();
    const int numImages = static_cast<int>(file.imageInfo().size());
    for (int imgIdx = 0; imgIdx < numImages; ++imgIdx) {
      const ImageId id = (static_cast<size_t>(imgIdx) < file.pageNumbers().size())
                             ? ImageId(absPath, file.pageNumbers()[static_cast<size_t>(imgIdx)])
                             : ImageId::ofImageInFile(absPath, numImages, imgIdx);
      allImages.append(
          PageInfo(PageId(id, PageId::SINGLE_PAGE), file.imageInfo()[static_cast<size_t>(imgIdx)], 1, false, false));
      indexById.emplace(id, std::pair(fileIdx, static_cast<size_t>(imgIdx)));
    }
  }

  std::vector<ResolvedImageEdit> updates;
  if (!project_edit_detail::resolveEdits(
          doc.imageEdits, allImages, QStringLiteral("imageEdits"), updates, error,
          [](const auto& entry) { return entry.patches.dpi ? &entry.images : nullptr; })) {
    return false;
  }
  for (const auto& upd : updates) {
    for (const ImageId& id : upd.targets) {
      const auto [fileIdx, imgIdx] = indexById.at(id);
      (*files)[fileIdx].imageInfo()[imgIdx].setDpi(*upd.patches.dpi);
      if (dpiAppliedImages) {
        dpiAppliedImages->insert(id);
      }
    }
  }
  return true;
}

bool ProjectEditApplier::applyToSession(const Document& doc,
                                        ProjectSession& session,
                                        const bool existingProject,
                                        ApplyReport* report,
                                        QString* error,
                                        const bool renameOutputFiles) {
  StageSequence& stages = *session.stages;
  DefaultParams defaults = *stages.defaultParams();
  if (doc.project) {
    applyProjectDefaults(*doc.project, defaults);
  }
  if (doc.defaults) {
    applyDefaultsToDefaultParams(*doc.defaults, defaults);
  }

  auto pages = session.pages;
  const auto direction = doc.project ? doc.project->layoutDirection : std::nullopt;
  if (!doc.imageEdits.empty() || (direction && !doc.edits.empty())) {
    pages = session.pages->clone();
    if (direction) {
      pages->setLayoutDirection(*direction);
    }
  }
  std::optional<ImageEditPlan> images;
  if (!doc.imageEdits.empty()) {
    images.emplace(pages, stages, defaults);
    if (!images->prepare(doc.imageEdits, error)) {
      return false;
    }
  }

  std::vector<ResolvedPageEdit> edits;
  if (!doc.edits.empty()
      && !project_edit_detail::resolveEdits(doc.edits, pages->toPageSequence(PAGE_VIEW), QStringLiteral("edits"), edits,
                                            error, [](const auto& entry) { return &entry.pages; })) {
    return false;
  }

  // Commit only after every selector and half removal has succeeded. No layout decisions are replayed.
  if (doc.defaults && existingProject && report) {
    countDefaultsShadowedPages(*doc.defaults, session.pages->toPageSequence(PAGE_VIEW), stages, report);
  }
  if (doc.project) {
    applyProjectSettings(*doc.project, stages);
  }
  *stages.defaultParams() = std::move(defaults);
  if (images) {
    images->commitSettings(stages, report);
  }
  for (const auto& edit : edits) {
    applyEditToPages(edit, stages, report);
  }
  // Observers see the final page settings. Output renames are the last side effect.
  if (images) {
    session.pages->commitImages(std::move(*pages));
  }
  if (direction) {
    session.setLayoutDirection(*direction, renameOutputFiles);
  }
  return true;
}
