// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_SELECT_CONTENT_UIDATA_H_
#define SCANTAILOR_SELECT_CONTENT_UIDATA_H_

#include <AutoManualMode.h>
#include <QRectF>
#include <QSizeF>
#include <optional>

#include "Dependencies.h"
#include "DetectionOptions.h"
#include "PhysSizeCalc.h"

namespace select_content {
/**
 * What processing a page found, for the options panel to show.
 */
class UiData {
  // Member-wise copying is OK.
 public:
  UiData() = default;

  ~UiData() = default;

  void setSizeCalc(const PhysSizeCalc& calc) { m_sizeCalc = calc; }

  void setContentRect(const QRectF& contentRect) { m_contentRect = contentRect; }

  void setPageRect(const QRectF& pageRect) { m_pageRect = pageRect; }

  const QRectF& contentRect() const { return m_contentRect; }

  const QRectF& pageRect() const { return m_pageRect; }

  QSizeF contentSizeMM() const { return m_sizeCalc.sizeMM(m_contentRect); }

  void setDependencies(const Dependencies& deps) { m_deps = deps; }

  const Dependencies& dependencies() const { return m_deps; }

  void setContentDetectionMode(AutoManualMode mode) { m_contentDetectionMode = mode; }

  void setPageDetectionMode(AutoManualMode mode) { m_pageDetectionMode = mode; }

  bool isFineTuningCornersEnabled() const { return m_fineTuneCornersEnabled; }

  void setFineTuneCornersEnabled(bool fineTune) { m_fineTuneCornersEnabled = fineTune; }

  AutoManualMode contentDetectionMode() const { return m_contentDetectionMode; }

  AutoManualMode pageDetectionMode() const { return m_pageDetectionMode; }

  /** Those of the page, see Params::detectionOptions(). */
  const std::optional<DetectionOptions>& detectionOptions() const { return m_detectionOptions; }

  void setDetectionOptions(const std::optional<DetectionOptions>& options) { m_detectionOptions = options; }

 private:
  QRectF m_contentRect;  // In virtual image coordinates.
  QRectF m_pageRect;
  PhysSizeCalc m_sizeCalc;
  Dependencies m_deps;
  AutoManualMode m_contentDetectionMode = MODE_AUTO;
  AutoManualMode m_pageDetectionMode = MODE_DISABLED;
  bool m_fineTuneCornersEnabled = false;
  std::optional<DetectionOptions> m_detectionOptions;
};
}  // namespace select_content
#endif  // SCANTAILOR_SELECT_CONTENT_UIDATA_H_
