// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_DESKEW_FILTER_H_
#define SCANTAILOR_DESKEW_FILTER_H_

#include <QCoreApplication>
#include <memory>

#include "DeskewParams.h"
#include "NonCopyable.h"
#include "PageView.h"
#include "Settings.h"
#include "SettingsFilter.h"

class QString;

namespace deskew {

class Filter : public ImageSettingsFilter<Settings> {
  DECLARE_NON_COPYABLE(Filter)

  Q_DECLARE_TR_FUNCTIONS(deskew::Filter)
 public:
  explicit Filter(std::shared_ptr<const DeskewParams> defaultParams);

  QString getName() const override;

  QDomElement saveSettings(const ProjectIdWriter& writer, QDomDocument& doc) const override;

  void loadDefaultSettings(const PageInfo& pageInfo, const DeskewParams& defaults);

  // For the options panel, which FilterUi builds from them.
  const std::shared_ptr<const DeskewParams>& defaultParams() const { return m_defaultParams; }

 private:
  // The start values of the project.
  std::shared_ptr<const DeskewParams> m_defaultParams;
};
}  // namespace deskew
#endif  // ifndef SCANTAILOR_DESKEW_FILTER_H_
