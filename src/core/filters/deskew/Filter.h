// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_DESKEW_FILTER_H_
#define SCANTAILOR_DESKEW_FILTER_H_

#include <QCoreApplication>
#include <memory>

#include "Settings.h"
#include "SettingsFilter.h"

#include "DeskewParams.h"
#include "FilterResult.h"
#include "NonCopyable.h"
#include "PageView.h"
#include "ProcessingOptions.h"

class QString;

namespace select_content {
class Task;
class CacheDrivenTask;
}  // namespace select_content

namespace deskew {
class Task;
class CacheDrivenTask;

class Filter : public ImageSettingsFilter<Settings> {
  DECLARE_NON_COPYABLE(Filter)

  Q_DECLARE_TR_FUNCTIONS(deskew::Filter)
 public:
  Filter(std::shared_ptr<ProcessingOptions> processingOptions, std::shared_ptr<const DeskewParams> defaultParams);

  QString getName() const override;

  QDomElement saveSettings(const ProjectIdWriter& writer, QDomDocument& doc) const override;

  void loadDefaultSettings(const PageInfo& pageInfo, const DeskewParams& defaults);

  std::shared_ptr<Task> createTask(const PageId& pageId,
                                   std::shared_ptr<select_content::Task> nextTask,
                                   bool batchProcessing,
                                   bool debug);

  std::shared_ptr<CacheDrivenTask> createCacheDrivenTask(std::shared_ptr<select_content::CacheDrivenTask> nextTask);

  // For the options panel, which FilterUi builds from them.
  const std::shared_ptr<const DeskewParams>& defaultParams() const { return m_defaultParams; }

 private:
  std::shared_ptr<ProcessingOptions> m_processingOptions;
  // The start values of the project.
  std::shared_ptr<const DeskewParams> m_defaultParams;
};
}  // namespace deskew
#endif  // ifndef SCANTAILOR_DESKEW_FILTER_H_
