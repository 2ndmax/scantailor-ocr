// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_SELECT_CONTENT_SETTINGS_H_
#define SCANTAILOR_SELECT_CONTENT_SETTINGS_H_

#include "PageSettings.h"
#include "Params.h"

class AbstractRelinker;
class ProjectIdReader;
class QDomElement;

namespace select_content {
class Settings : public core::PageSettings<Params> {
 public:
  Settings();

  virtual ~Settings() = default;

  void clear();

  /**
   * Replaces the settings with those of the project file's element of this filter.
   */
  void load(const ProjectIdReader& reader, const QDomElement& filterEl);

  void performRelinking(const AbstractRelinker& relinker);

  using PageSettings::clearPageParams;

  void setPageParams(const PageId& id, const Params& params);

  QSizeF pageDetectionBox() const;

  void setPageDetectionBox(QSizeF size);

  double pageDetectionTolerance() const;

  void setPageDetectionTolerance(double tolerance);

 private:
  QSizeF m_pageDetectionBox;
  double m_pageDetectionTolerance;
};
}  // namespace select_content
#endif  // ifndef SCANTAILOR_SELECT_CONTENT_SETTINGS_H_
