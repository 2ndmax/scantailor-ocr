// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ProjectEditApplier.h"

#include <algorithm>
#include <map>
#include <set>
#include <utility>

#include "DefaultParams.h"
#include "Dpi.h"
#include "ImageFileInfo.h"
#include "ImageInfo.h"
#include "ImageTransformation.h"
#include "Margins.h"
#include "OrthogonalRotation.h"
#include "PageSequence.h"
#include "ProjectEditSelectors.h"
#include "ProjectPages.h"
#include "ProjectSession.h"
#include "StageSequence.h"
#include "UnitsConverter.h"
#include "filters/deskew/Dependencies.h"
#include "filters/deskew/Params.h"
#include "filters/deskew/Settings.h"
#include "filters/fix_orientation/ImageTrim.h"
#include "filters/fix_orientation/Settings.h"
#include "filters/fix_orientation/Utils.h"
#include "filters/output/OutputOptions.h"
#include "filters/page_layout/OutputSizeOptions.h"
#include "filters/page_layout/Params.h"
#include "filters/page_layout/Settings.h"
#include "filters/page_layout/Utils.h"
#include "filters/page_split/Dependencies.h"
#include "filters/page_split/PageLayout.h"
#include "filters/page_split/Params.h"
#include "filters/page_split/Settings.h"
#include "filters/page_split/Utils.h"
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

void applyProjectToSession(const ProjectEditApplier::ProjectPatch& project,
                           ProjectSession& session,
                           const bool renameOutputFiles) {
  if (project.layoutDirection) {
    session.setLayoutDirection(*project.layoutDirection, renameOutputFiles);
  }
  StageSequence& stages = *session.stages;
  if (project.outputSizeOptions) {
    const auto plSettings = stages.pageLayoutFilter()->settings();
    plSettings->setOutputSizeOptions(
        mergeOutputSizeOptions(plSettings->outputSizeOptions(), *project.outputSizeOptions, MILLIMETRES));
  }
  if (project.pageDetection) {
    applyPageDetection(*project.pageDetection, *stages.selectContentFilter()->settings(), MILLIMETRES);
  }
  applyProjectDefaults(project, *stages.defaultParams());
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

bool applySingleHalfRemoval(ProjectPages& pages,
                            const ImageId& imageId,
                            const PageId::SubPage side,
                            const bool remove,
                            QString* error) {
  const PageInfo info = pages.findImageInfo(imageId);
  const bool currentlyRemoved = (side == PageId::LEFT_PAGE) ? info.leftHalfRemoved() : info.rightHalfRemoved();
  if (!remove) {
    if (currentlyRemoved) {
      pages.unremovePage(PageId(imageId, side));
    }
    return true;
  }
  if (currentlyRemoved) {
    return true;
  }
  if (info.imageSubPages() < 2) {
    if (error) {
      *error = QStringLiteral("cannot remove half of single-page image \"%1\".").arg(imageId.filePath());
    }
    return false;
  }
  pages.removePages({PageId(imageId, side)});
  return true;
}

bool applyHalfRemoval(ProjectPages& pages,
                      const ImageId& imageId,
                      const std::optional<bool> leftHalfRemoved,
                      const std::optional<bool> rightHalfRemoved,
                      QString* error) {
  if (leftHalfRemoved && !*leftHalfRemoved) {
    applySingleHalfRemoval(pages, imageId, PageId::LEFT_PAGE, false, error);
  }
  if (rightHalfRemoved && !*rightHalfRemoved) {
    applySingleHalfRemoval(pages, imageId, PageId::RIGHT_PAGE, false, error);
  }
  if (leftHalfRemoved && *leftHalfRemoved && !applySingleHalfRemoval(pages, imageId, PageId::LEFT_PAGE, true, error)) {
    return false;
  }
  if (rightHalfRemoved && *rightHalfRemoved
      && !applySingleHalfRemoval(pages, imageId, PageId::RIGHT_PAGE, true, error)) {
    return false;
  }
  return true;
}

bool simulateSingleImageLayout(const ProjectEditApplier::ImagePatches& p,
                               const ProjectEditApplier::Document& doc,
                               const ImageId& imageId,
                               ProjectPages& simPages,
                               std::map<ImageId, OrthogonalRotation>& simRotations,
                               std::map<ImageId, page_split::LayoutType>& simLayouts,
                               QString* error) {
  if (p.dpi) {
    const PageInfo simInfo = simPages.findImageInfo(imageId);
    simPages.updateImageMetadata(imageId, ImageMetadata(simInfo.metadata().size(), *p.dpi));
  }
  if (p.fixOrientation && p.fixOrientation->rotationDeg) {
    simRotations[imageId] = rotationFromDegrees(*p.fixOrientation->rotationDeg);
  }
  page_split::LayoutType fallback = simLayouts[imageId];
  if ((fallback == page_split::AUTO_LAYOUT_TYPE) && doc.defaults && doc.defaults->pageSplit
      && doc.defaults->pageSplit->layoutType) {
    fallback = *doc.defaults->pageSplit->layoutType;
  }
  if (p.pageSplit) {
    const page_split::LayoutType lt = effectiveSplitLayoutType(*p.pageSplit, fallback);
    simLayouts[imageId] = lt;
    if (lt == page_split::TWO_PAGES) {
      simPages.setLayoutTypeFor(imageId, ProjectPages::TWO_PAGE_LAYOUT);
    } else if ((lt == page_split::SINGLE_PAGE_UNCUT) || (lt == page_split::PAGE_PLUS_OFFCUT)) {
      simPages.setLayoutTypeFor(imageId, ProjectPages::ONE_PAGE_LAYOUT);
    } else {
      simPages.autoSetLayoutTypeFor(imageId, simRotations[imageId]);
    }
  } else if (p.fixOrientation && p.fixOrientation->rotationDeg && (fallback == page_split::AUTO_LAYOUT_TYPE)) {
    simPages.autoSetLayoutTypeFor(imageId, simRotations[imageId]);
  }
  return applyHalfRemoval(simPages, imageId, p.leftHalfRemoved, p.rightHalfRemoved, error);
}

bool simulateImageEditLayout(const ResolvedImageEdit& edit,
                             const ProjectEditApplier::Document& doc,
                             ProjectPages& simPages,
                             std::map<ImageId, OrthogonalRotation>& simRotations,
                             std::map<ImageId, page_split::LayoutType>& simLayouts,
                             QString* error) {
  const ProjectEditApplier::ImagePatches& p = edit.patches;
  for (const ImageId& imageId : edit.targets) {
    if (!simulateSingleImageLayout(p, doc, imageId, simPages, simRotations, simLayouts, error)) {
      return false;
    }
  }
  return true;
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
                              ProjectEditApplier::ApplyReport* report) {
  if (fo.rotationDeg) {
    const OrthogonalRotation rot = rotationFromDegrees(*fo.rotationDeg);
    stages.fixOrientationFilter()->settings()->applyRotation(imageId, rot);
    if (report) {
      report->explicitOrientationImages.insert(imageId);
    }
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

void updatePagesLayoutFromPatch(const ProjectEditApplier::PageSplitPatch& ps,
                                const ImageId& imageId,
                                ProjectPages& pages,
                                StageSequence& stages) {
  const page_split::LayoutType lt
      = ps.layoutType.value_or(stages.pageSplitFilter()->settings()->getPageRecord(imageId).combinedLayoutType());
  if (lt == page_split::TWO_PAGES) {
    pages.setLayoutTypeFor(imageId, ProjectPages::TWO_PAGE_LAYOUT);
  } else if ((lt == page_split::SINGLE_PAGE_UNCUT) || (lt == page_split::PAGE_PLUS_OFFCUT)) {
    pages.setLayoutTypeFor(imageId, ProjectPages::ONE_PAGE_LAYOUT);
  } else {
    const OrthogonalRotation rot = stages.fixOrientationFilter()->settings()->getRotationFor(imageId);
    pages.autoSetLayoutTypeFor(imageId, rot);
  }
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
  const page_split::Settings::Record existingRecord = splitSettings->getPageRecord(imageId);
  page_split::Settings::UpdateAction action;
  if (ps.layoutType) {
    action.setLayoutType(*ps.layoutType);
  }
  const auto foSettings = stages.fixOrientationFilter()->settings();
  if (!ps.splitLines.empty()) {
    ImageTransformation xform(QRectF(QPointF(0.0, 0.0), info.metadata().size()), info.metadata().dpi());
    fix_orientation::Utils::applyRotationAndTrim(xform, foSettings->getRotationFor(imageId),
                                                 foSettings->getTrim(imageId));
    const QRectF fullRect = xform.resultingRect();
    const page_split::LayoutType effectiveLayout = effectiveSplitLayoutType(ps, existingRecord.combinedLayoutType());
    const page_split::PageLayout layout = buildPageLayoutFromSplitLines(fullRect, effectiveLayout, ps.splitLines);
    const page_split::Dependencies deps(info.metadata().size(), xform.preRotation(), xform.origPreCropArea(),
                                        effectiveLayout);
    action.setParams(page_split::Params(layout, deps, ps.mode.value_or(MODE_MANUAL)));
    if (!ps.layoutType) {
      action.setLayoutType(effectiveLayout);
    }
    splitSettings->updatePage(imageId, action);
    pages.setLayoutTypeFor(imageId, page_split::Utils::toPageLayoutType(layout));
    return;
  }
  if (ps.mode && (*ps.mode == MODE_AUTO)) {
    action.clearParams();
  } else if (ps.mode && (*ps.mode == MODE_MANUAL)) {
    const page_split::LayoutType effectiveLayout = ps.layoutType.value_or(existingRecord.combinedLayoutType());
    if (effectiveLayout == page_split::SINGLE_PAGE_UNCUT) {
      ImageTransformation xform(QRectF(QPointF(0.0, 0.0), info.metadata().size()), info.metadata().dpi());
      fix_orientation::Utils::applyRotationAndTrim(xform, foSettings->getRotationFor(imageId),
                                                   foSettings->getTrim(imageId));
      const page_split::PageLayout layout(xform.resultingRect());
      const page_split::Dependencies deps(info.metadata().size(), xform.preRotation(), xform.origPreCropArea(),
                                          effectiveLayout);
      action.setParams(page_split::Params(layout, deps, MODE_MANUAL));
    } else if (existingRecord.params()) {
      const page_split::Params* existing = existingRecord.params();
      action.setParams(page_split::Params(existing->pageLayout(), existing->dependencies(), MODE_MANUAL));
    }
  }
  splitSettings->updatePage(imageId, action);
  updatePagesLayoutFromPatch(ps, imageId, pages, stages);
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

ImageTransformation buildSelectContentTransform(const PageInfo& info, StageSequence& stages) {
  const PageId& pid = info.id();
  ImageTransformation xform(QRectF(QPointF(0.0, 0.0), info.metadata().size()), info.metadata().dpi());
  const auto foSettings = stages.fixOrientationFilter()->settings();
  fix_orientation::Utils::applyRotationAndTrim(xform, foSettings->getRotationFor(pid.imageId()),
                                               foSettings->getTrim(pid.imageId()));
  const page_split::Settings::Record rec = stages.pageSplitFilter()->settings()->getPageRecord(pid.imageId());
  if (rec.params() && !rec.params()->pageLayout().isNull()) {
    xform.setPreCropArea(page_split::Utils::pageArea(rec.params()->pageLayout(), pid.subPage(), xform.preCropArea()));
  }
  if (const std::unique_ptr<deskew::Params> dkParams = stages.deskewFilter()->settings()->getPageParams(pid)) {
    xform.setPostRotation(dkParams->deskewAngle());
    if (dkParams->obliqueAngle() != 0.0) {
      xform.setPostOblique(dkParams->obliqueAngle());
    }
  }
  return xform;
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

  const ImageTransformation xform = buildSelectContentTransform(info, stages);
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

void applyImageEdit(const ResolvedImageEdit& edit,
                    ProjectPages& pages,
                    StageSequence& stages,
                    ProjectEditApplier::ApplyReport* report) {
  const ProjectEditApplier::ImagePatches& p = edit.patches;
  for (const ImageId& imageId : edit.targets) {
    PageInfo info = pages.findImageInfo(imageId);
    if (p.dpi) {
      const ImageMetadata updatedMeta(info.metadata().size(), *p.dpi);
      pages.updateImageMetadata(imageId, updatedMeta);
      info = pages.findImageInfo(imageId);
      if (report) {
        report->explicitDpiImages.insert(imageId);
      }
    }
    stages.fixOrientationFilter()->loadDefaultSettings(info, stages.defaultParams()->fixOrientation);
    stages.pageSplitFilter()->loadDefaultSettings(info, stages.defaultParams()->pageSplit);

    if (p.fixOrientation) {
      applyFixOrientationPatch(*p.fixOrientation, imageId, stages, report);
    }
    if (p.pageSplit) {
      applyPageSplitPatch(*p.pageSplit, info, pages, stages);
    } else if (p.fixOrientation && p.fixOrientation->rotationDeg) {
      stages.pageSplitFilter()->pageOrientationUpdate(imageId, rotationFromDegrees(*p.fixOrientation->rotationDeg));
    }
    if (p.leftHalfRemoved || p.rightHalfRemoved) {
      applyHalfRemoval(pages, imageId, p.leftHalfRemoved, p.rightHalfRemoved, nullptr);
    }
  }
}

void applyEditToPages(const ResolvedPageEdit& edit,
                      const std::map<PageId, PageInfo>& pageInfoById,
                      StageSequence& stages,
                      ProjectEditApplier::ApplyReport* report) {
  const ProjectEditApplier::StepPatches& p = edit.patches;
  for (const PageId& pid : edit.targets) {
    const PageInfo& info = pageInfoById.at(pid);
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

void ProjectEditApplier::applyToStartValues(const Document& doc, DefaultParams& startValues) {
  if (doc.project) {
    applyProjectToProcessingOptions(*doc.project, startValues.processingOptions);
    if (doc.project->layoutDirection) {
      startValues.pageSplit.pageOrder = *doc.project->layoutDirection;
    }
    applyProjectDefaults(*doc.project, startValues);
  }
  if (doc.defaults) {
    applyDefaultsToDefaultParams(*doc.defaults, startValues);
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
  const PageSequence allImages = session.pages->toPageSequence(IMAGE_VIEW);
  const PageSequence initialPages = session.pages->toPageSequence(PAGE_VIEW);

  std::vector<ImageInfo> simImages;
  simImages.reserve(allImages.numPages());
  std::map<ImageId, OrthogonalRotation> simRotations;
  std::map<ImageId, page_split::LayoutType> simLayouts;
  for (const PageInfo& img : allImages) {
    simRotations.emplace(img.imageId(), stages.fixOrientationFilter()->settings()->getRotationFor(img.imageId()));
    simLayouts.emplace(img.imageId(),
                       stages.pageSplitFilter()->settings()->getPageRecord(img.imageId()).combinedLayoutType());
    simImages.emplace_back(img.imageId(), img.metadata(), img.imageSubPages(), img.leftHalfRemoved(),
                           img.rightHalfRemoved());
  }
  const Qt::LayoutDirection effectiveDir = (doc.project && doc.project->layoutDirection)
                                               ? *doc.project->layoutDirection
                                               : session.pages->layoutDirection();
  ProjectPages simPages(simImages, effectiveDir);

  // Phase 1: resolve all imageEdits and edits (accounting for imageEdits layout changes) before mutating anything.
  std::vector<ResolvedImageEdit> resolvedImageEdits;
  if (!project_edit_detail::resolveEdits(doc.imageEdits, allImages, QStringLiteral("imageEdits"), resolvedImageEdits,
                                         error, [](const auto& entry) { return &entry.images; })) {
    return false;
  }
  for (const ResolvedImageEdit& imgEdit : resolvedImageEdits) {
    if (!simulateImageEditLayout(imgEdit, doc, simPages, simRotations, simLayouts, error)) {
      return false;
    }
  }

  std::vector<ResolvedPageEdit> resolvedEdits;
  if (!project_edit_detail::resolveEdits(doc.edits, simPages.toPageSequence(PAGE_VIEW), QStringLiteral("edits"),
                                         resolvedEdits, error, [](const auto& entry) { return &entry.pages; })) {
    return false;
  }

  // Phase 2: apply project, defaults, imageEdits, and edits.
  if (doc.project) {
    applyProjectToProcessingOptions(*doc.project, *stages.processingOptions());
    applyProjectToSession(*doc.project, session, renameOutputFiles);
  }

  if (doc.defaults) {
    applyDefaultsToDefaultParams(*doc.defaults, *stages.defaultParams());
    if (existingProject && report) {
      countDefaultsShadowedPages(*doc.defaults, initialPages, stages, report);
    }
  }

  for (const ResolvedImageEdit& imgEdit : resolvedImageEdits) {
    applyImageEdit(imgEdit, *session.pages, stages, report);
  }

  const PageSequence updatedPages = session.pages->toPageSequence(PAGE_VIEW);
  std::map<PageId, PageInfo> pageInfoById;
  for (const PageInfo& info : updatedPages) {
    pageInfoById.emplace(info.id(), info);
  }
  for (const ResolvedPageEdit& edit : resolvedEdits) {
    applyEditToPages(edit, pageInfoById, stages, report);
  }

  return true;
}
