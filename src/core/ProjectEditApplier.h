// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_PROJECTEDITAPPLIER_H_
#define SCANTAILOR_CORE_PROJECTEDITAPPLIER_H_

#include <QByteArray>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <optional>
#include <set>
#include <vector>

#include "AutoManualMode.h"
#include "Dpi.h"
#include "ImageId.h"
#include "PageId.h"
#include "PdfCompression.h"
#include "ProcessingOptions.h"
#include "filters/deskew/SkewDetection.h"
#include "filters/output/Filter.h"
#include "filters/page_layout/Alignment.h"
#include "filters/page_split/LayoutType.h"
#include "filters/page_split/SplitDetectionMethod.h"

class DefaultParams;
class ImageFileInfo;
struct ProjectSession;

/**
 * Parses, validates, and applies versioned JSON edit files (--apply <file|->) to start values
 * and/or a ProjectSession, following D-04..D-08 and D-12..D-18.
 */
class ProjectEditApplier {
 public:
  struct PdfPatch {
    std::optional<PdfCompression> colorCompression;
    std::optional<int> colorQuality;
    std::optional<int> backgroundScale;
    std::optional<PdfCompression> paletteCompression;
    std::optional<int> paletteQuality;
    std::optional<PdfCompression> bitonalCompression;
    std::optional<bool> pdfA;
    std::optional<bool> textLayer;
  };

  struct TiffCompressionPatch {
    std::optional<int> bw;
    std::optional<int> color;
    std::optional<int> jpegQuality;
    std::optional<int> palette;
  };

  struct OutputSizeOptionsPatch {
    std::optional<bool> ownTargetSize;
    std::optional<QSizeF> targetSizeMM;
    std::optional<int> maxEnlargePercent;
    std::optional<int> minReducePercent;
  };

  struct PageDetectionPatch {
    std::optional<QSizeF> boxMM;
    std::optional<double> tolerance;
  };

  struct ProjectPatch {
    std::optional<Qt::LayoutDirection> layoutDirection;
    std::optional<QStringList> ocrLanguages;
    std::optional<int> ocrPageLayout;
    std::optional<ProcessingOptions::Formats> exportFormats;
    std::optional<PdfPatch> pdf;
    std::optional<TiffCompressionPatch> tiffCompression;
    std::optional<bool> blackOnWhiteDetection;
    std::optional<bool> blackOnWhiteAtOutput;
    std::optional<OutputSizeOptionsPatch> outputSizeOptions;
    std::optional<PageDetectionPatch> pageDetection;
  };

  struct ImageTrimPatch {
    std::optional<bool> enabled;
    std::optional<int> left;
    std::optional<int> top;
    std::optional<int> right;
    std::optional<int> bottom;
  };

  struct FixOrientationPatch {
    std::optional<int> rotationDeg;  // 0, 90, 180, 270
    std::optional<ImageTrimPatch> trim;
  };

  struct SplitLineSpec {
    QPointF p1;  // relative 0..1
    QPointF p2;  // relative 0..1
  };

  struct PageSplitPatch {
    std::optional<page_split::LayoutType> layoutType;
    std::optional<page_split::SplitDetectionMethod> detectionMethod;
    std::optional<AutoManualMode> mode;
    std::vector<SplitLineSpec> splitLines;  // 1 line for two-pages, 1-2 lines for page-plus-offcut
  };

  struct DeskewPatch {
    std::optional<AutoManualMode> mode;
    std::optional<double> angleDegGui;  // GUI sign convention: positive = CCW
    std::optional<AutoManualMode> obliqueMode;
    std::optional<double> obliqueDeg;  // within [-5, 5]
    std::optional<deskew::SkewDetection> detection;
  };

  struct DetectionOptionsPatch {
    std::optional<int> fillFactor;
    std::optional<int> borderTolerance;
    std::optional<bool> ignorePageBox;
  };

  struct SelectContentPatch {
    std::optional<AutoManualMode> mode;
    std::optional<QRectF> contentBoxRel;  // relative 0..1 in step space
    std::optional<AutoManualMode> pageDetectionMode;
    std::optional<QRectF> pageRectRel;     // relative 0..1 in rotatedPageOutline space
    std::optional<QSizeF> pageRectSizeMM;  // defaults-only: initial page size in mm
    std::optional<bool> fineTuneCorners;
    std::optional<DetectionOptionsPatch> detectionOptions;
  };

  struct AlignmentPatch {
    std::optional<page_layout::Alignment::Vertical> vertical;
    std::optional<page_layout::Alignment::Horizontal> horizontal;
    std::optional<bool> isNull;
    std::optional<bool> scaleToFit;
  };

  struct MarginsPatch {
    std::optional<double> top;
    std::optional<double> bottom;
    std::optional<double> left;
    std::optional<double> right;
    std::optional<bool> autoMargins;
    std::optional<AlignmentPatch> alignment;
  };

  struct StepPatches {
    std::optional<FixOrientationPatch> fixOrientation;
    std::optional<PageSplitPatch> pageSplit;
    std::optional<DeskewPatch> deskew;
    std::optional<SelectContentPatch> selectContent;
    std::optional<MarginsPatch> margins;
    std::optional<output::Filter::PageSettingsPatch> output;

    bool empty() const { return !fixOrientation && !pageSplit && !deskew && !selectContent && !margins && !output; }
  };

  struct ImagePatches {
    std::optional<Dpi> dpi;
    std::optional<bool> leftHalfRemoved;
    std::optional<bool> rightHalfRemoved;
    std::optional<FixOrientationPatch> fixOrientation;
    std::optional<PageSplitPatch> pageSplit;

    bool empty() const { return !dpi && !leftHalfRemoved && !rightHalfRemoved && !fixOrientation && !pageSplit; }
  };

  struct ImageSelector {
    enum Kind { ALL, SPEC_STRING, FILE_OBJECT_LIST };
    struct FileTarget {
      QString file;
      std::optional<int> page;  // optional 1-based page number for multi-page files
    };
    Kind kind = ALL;
    QString specString;
    std::vector<FileTarget> fileTargets;
  };

  struct ImageEditEntry {
    ImageSelector images;
    ImagePatches patches;
  };

  struct PageSelector {
    enum Kind { ALL, SPEC_STRING, FILE_OBJECT_LIST };
    struct FileTarget {
      QString file;
      std::optional<PageId::SubPage> side;
    };
    Kind kind = ALL;
    QString specString;
    std::vector<FileTarget> fileTargets;
  };

  struct EditEntry {
    PageSelector pages;
    StepPatches patches;
  };

  struct Document {
    int schemaVersion = 1;
    std::optional<ProjectPatch> project;
    std::optional<StepPatches> defaults;
    std::vector<ImageEditEntry> imageEdits;
    std::vector<EditEntry> edits;
  };

  struct ApplyReport {
    /** Pages that already had per-page values in an existing project when defaults were applied (D-13). */
    std::set<PageId> defaultsShadowedPages;
    /** Images whose orientation was explicitly set by imageEdits (protected from --orientation-detect, D-07). */
    std::set<ImageId> explicitOrientationImages;
    /** Pages whose color mode was explicitly set by edits (protected from --color-mode-detect, D-07). */
    std::set<PageId> explicitColorModePages;
    /** Images whose DPI was explicitly set by imageEdits. */
    std::set<ImageId> explicitDpiImages;
  };

  /**
   * Parses and validates a JSON edit document (all-or-nothing syntax, range, and intra-entry
   * contradiction checks). Returns false with a clear message in \p error on any violation.
   */
  static bool parse(const QByteArray& jsonBytes, Document* doc, QString* error);

  /**
   * Applies \c project and \c defaults to \p startValues (a copy of the profile's defaults; the
   * profile on disk is never modified, D-06). Used in folder mode before creating the session.
   */
  static void applyToStartValues(const Document& doc, DefaultParams& startValues);

  /**
   * Applies any \c imageEdits[].dpi overrides in \p doc to \p files before DPI validation in
   * folder or project mode. Returns false with \p error if an image selector with a \c dpi
   * override fails to resolve.
   */
  static bool applyImageDpisToFiles(const Document& doc,
                                    std::vector<ImageFileInfo>* files,
                                    QString* error,
                                    std::set<ImageId>* dpiAppliedImages = nullptr);

  /**
   * Validates image and page selectors before mutating anything, then applies \c project,
   * \c defaults, \c imageEdits, and \c edits to \p session. On error, \p session is left unmodified.
   * When \p renameOutputFiles is true, changing \c project.layoutDirection also renames existing
   * split-page output files to match the new direction.
   */
  static bool applyToSession(const Document& doc,
                             ProjectSession& session,
                             bool existingProject,
                             ApplyReport* report,
                             QString* error,
                             bool renameOutputFiles = true);
};

#endif  // SCANTAILOR_CORE_PROJECTEDITAPPLIER_H_
