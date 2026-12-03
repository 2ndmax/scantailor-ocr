// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_SELECT_CONTENT_SELECTCONTENTPARAMS_H_
#define SCANTAILOR_SELECT_CONTENT_SELECTCONTENTPARAMS_H_

#include <AutoManualMode.h>

#include <QDomDocument>
#include <QDomElement>
#include <QSizeF>

#include "DetectionOptions.h"

namespace select_content {
class SelectContentParams {
 public:
  SelectContentParams();

  SelectContentParams(const QSizeF& pageRectSize,
                      bool contentDetectEnabled,
                      AutoManualMode pageDetectMode,
                      bool fineTuneCorners);

  explicit SelectContentParams(const QDomElement& el);

  QDomElement toXml(QDomDocument& doc, const QString& name) const;

  bool operator==(const SelectContentParams& other) const;

  bool operator!=(const SelectContentParams& other) const;

  const QSizeF& getPageRectSize() const;

  void setPageRectSize(const QSizeF& pageRectSize);

  bool isContentDetectEnabled() const;

  void setContentDetectEnabled(bool contentDetectEnabled);

  bool isFineTuneCorners() const;

  void setFineTuneCorners(bool fineTuneCorners);

  AutoManualMode getPageDetectMode() const;

  void setPageDetectMode(AutoManualMode pageDetectMode);

  const DetectionOptions& getDetectionOptions() const;

  void setDetectionOptions(const DetectionOptions& options);

  /** Expected page size in the profile's units for automatic page detection; (0, 0) means unconstrained. */
  const QSizeF& getPageDetectionBox() const;

  void setPageDetectionBox(const QSizeF& box);

  /** Allowed relative size deviation in [0.0, 1.0] for automatic page detection. */
  double getPageDetectionTolerance() const;

  void setPageDetectionTolerance(double tolerance);

 private:
  QSizeF m_pageRectSize;
  bool m_contentDetectEnabled;
  AutoManualMode m_pageDetectMode;
  bool m_fineTuneCorners;
  DetectionOptions m_detectionOptions;
  QSizeF m_pageDetectionBox = QSizeF(0.0, 0.0);
  double m_pageDetectionTolerance = 0.1;
};
}  // namespace select_content

#endif  // ifndef SCANTAILOR_SELECT_CONTENT_SELECTCONTENTPARAMS_H_
