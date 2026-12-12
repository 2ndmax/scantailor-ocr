// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_PREVIEWRENDERER_H_
#define SCANTAILOR_CORE_PREVIEWRENDERER_H_

#include <QImage>
#include <QString>
#include <optional>
#include <utility>
#include <vector>

#include "ProcessingStep.h"

class PageInfo;
struct ProjectSession;

/**
 * Widget-free (QImage + QPainter) preview renderer for all six processing steps.
 * Renders each step in its own coordinate space with GUI-analog overlays (D-16, D-19).
 */
class PreviewRenderer {
 public:
  enum Step {
    FIX_ORIENTATION = processing::FIX_ORIENTATION,
    SPLIT_PAGES = processing::SPLIT_PAGES,
    DESKEW = processing::DESKEW,
    SELECT_CONTENT = processing::SELECT_CONTENT,
    MARGINS = processing::MARGINS,
    OUTPUT = processing::OUTPUT
  };

  struct Options {
    /** Step to render; unset picks OUTPUT if the output file exists, else the latest computed step. */
    std::optional<Step> step;
    /** Maximum width/height in pixels of the rendered preview image. */
    int maxSize = 1200;
    /** Whether to draw GUI-analog overlays (split lines, deskew grid, content box, margins). */
    bool overlay = true;
  };

  struct Result {
    QImage image;
    Step renderedStep = FIX_ORIENTATION;
    QString error;

    bool ok() const { return !image.isNull() && error.isEmpty(); }
  };

  static QString stepName(Step step);

  static bool parseStep(const QString& name, Step* step);

  static Result render(const ProjectSession& session, const PageInfo& page, const Options& options);

  struct ContactSheetOptions {
    std::optional<Step> step;
    int tileSize = 360;
    int columns = 4;
    bool overlay = true;
  };

  struct ContactSheetTile {
    int row = 0;
    int col = 0;
    int pageIndex = 0;
    Step renderedStep = FIX_ORIENTATION;
    int width = 0;
    int height = 0;
  };

  struct ContactSheetResult {
    QImage image;
    int columns = 0;
    int rows = 0;
    std::vector<ContactSheetTile> tiles;
    QString error;

    bool ok() const { return !image.isNull() && error.isEmpty(); }
  };

  /**
   * Renders multiple pages into a single grid PNG without using fonts/QGuiApplication.
   */
  static ContactSheetResult renderContactSheet(const ProjectSession& session,
                                               const std::vector<std::pair<int, PageInfo>>& pages,
                                               const ContactSheetOptions& options);
};

#endif  // SCANTAILOR_CORE_PREVIEWRENDERER_H_
