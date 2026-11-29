// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_PREVIEWRENDERER_H_
#define SCANTAILOR_CORE_PREVIEWRENDERER_H_

#include <QImage>
#include <QString>
#include <optional>

class PageInfo;
struct ProjectSession;

/**
 * Widget-free (QImage + QPainter) preview renderer for all six processing steps.
 * Renders each step in its own coordinate space with GUI-analog overlays (D-16, D-19).
 */
class PreviewRenderer {
 public:
  enum Step { FIX_ORIENTATION, SPLIT_PAGES, DESKEW, SELECT_CONTENT, MARGINS, OUTPUT };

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
};

#endif  // SCANTAILOR_CORE_PREVIEWRENDERER_H_
