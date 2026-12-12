// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_SELECT_CONTENT_PARAMS_H_
#define SCANTAILOR_SELECT_CONTENT_PARAMS_H_

#include <AutoManualMode.h>

#include <QRectF>
#include <QSizeF>
#include <optional>

#include "Dependencies.h"
#include "DetectionOptions.h"

class QDomDocument;
class QDomElement;
class QString;

namespace select_content {
class Params {
 public:
  // Member-wise copying is OK.

  explicit Params(const Dependencies& deps);

  Params(const QRectF& contentRect,
         const QSizeF& sizeMm,
         const QRectF& pageRect,
         const Dependencies& deps,
         AutoManualMode contentDetectionMode,
         AutoManualMode pageDetectionMode,
         bool fineTuneCorners);

  explicit Params(const QDomElement& filterEl);

  QDomElement toXml(QDomDocument& doc, const QString& name) const;

  ~Params();

  const QRectF& contentRect() const { return m_contentRect; }

  const QRectF& pageRect() const { return m_pageRect; }

  const QSizeF& contentSizeMM() const { return m_contentSizeMM; }

  const Dependencies& dependencies() const { return m_deps; }

  AutoManualMode contentDetectionMode() const { return m_contentDetectionMode; }

  AutoManualMode pageDetectionMode() const { return m_pageDetectionMode; }

  bool isFineTuningEnabled() const { return m_fineTuneCorners; }

  void setContentDetectionMode(const AutoManualMode mode) { m_contentDetectionMode = mode; }

  void setPageDetectionMode(const AutoManualMode mode) { m_pageDetectionMode = mode; }

  void setContentRect(const QRectF& rect) { m_contentRect = rect; }

  void setPageRect(const QRectF& rect) { m_pageRect = rect; }

  void setContentSizeMM(const QSizeF& size) { m_contentSizeMM = size; }

  void setDependencies(const Dependencies& deps) { m_deps = deps; }

  void setFineTuneCornersEnabled(bool fineTuneCorners) { m_fineTuneCorners = fineTuneCorners; }

  /**
   * The settings of the automatic content detection of the page. Pages of projects from before
   * have none until they are detected again; the start values of the project apply then.
   */
  const std::optional<DetectionOptions>& detectionOptions() const { return m_detectionOptions; }

  void setDetectionOptions(const std::optional<DetectionOptions>& options) { m_detectionOptions = options; }

 private:
  QRectF m_contentRect;
  QRectF m_pageRect;
  QSizeF m_contentSizeMM;
  Dependencies m_deps;
  AutoManualMode m_contentDetectionMode;
  AutoManualMode m_pageDetectionMode;
  bool m_fineTuneCorners;
  // REVIEW-NOTE (2026-10): the detection options are stored here and in m_deps, also twice in the
  // project file -> looks like duplicated data. Not fixed because the two have different roles:
  // these are the wanted options (options panel), m_deps holds the ones the box was detected with,
  // and Task detects again when they differ. The detection modes follow the same pattern.
  std::optional<DetectionOptions> m_detectionOptions;
};
}  // namespace select_content
#endif  // ifndef SCANTAILOR_SELECT_CONTENT_PARAMS_H_
