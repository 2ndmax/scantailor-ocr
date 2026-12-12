// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_PAGE_SPLIT_FILTER_H_
#define SCANTAILOR_PAGE_SPLIT_FILTER_H_

#include <QCoreApplication>
#include <memory>
#include <set>

#include "Settings.h"
#include "SettingsFilter.h"

namespace page_split {
class PageSplitParams;
}
#include "FilterResult.h"
#include "NonCopyable.h"
#include "PageOrderOption.h"
#include "PageView.h"

class ImageId;
class PageInfo;
class ProjectPages;
class OrthogonalRotation;

namespace deskew {
class Task;
class CacheDrivenTask;
}  // namespace deskew

namespace page_split {
class Task;
class CacheDrivenTask;

class Params;

class Filter : public SettingsFilter<Settings> {
  DECLARE_NON_COPYABLE(Filter)

  Q_DECLARE_TR_FUNCTIONS(page_split::Filter)
 public:
  Filter(std::shared_ptr<ProjectPages> pageSequence);

  QString getName() const override;

  QDomElement saveSettings(const ProjectIdWriter& writer, QDomDocument& doc) const override;

  void loadDefaultSettings(const PageInfo& pageInfo, const page_split::PageSplitParams& defaults);

  std::shared_ptr<Task> createTask(const PageInfo& pageInfo,
                                   std::shared_ptr<deskew::Task> nextTask,
                                   bool batchProcessing,
                                   bool debug);

  std::shared_ptr<CacheDrivenTask> createCacheDrivenTask(std::shared_ptr<deskew::CacheDrivenTask> nextTask);

  void pageOrientationUpdate(const ImageId& imageId, const OrthogonalRotation& orientation);

  // For the options panel, which FilterUi builds from them.
  const std::shared_ptr<ProjectPages>& pages() const { return m_pages; }

 private:
  void writeImageSettings(QDomDocument& doc, QDomElement& filterEl, const ImageId& imageId, int numericId) const;

  std::shared_ptr<ProjectPages> m_pages;
};
}  // namespace page_split
#endif  // ifndef SCANTAILOR_PAGE_SPLIT_FILTER_H_
