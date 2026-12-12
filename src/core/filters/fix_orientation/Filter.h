// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_FIX_ORIENTATION_FILTER_H_
#define SCANTAILOR_FIX_ORIENTATION_FILTER_H_

#include <memory>

#include "Settings.h"
#include "SettingsFilter.h"
#include "FixOrientationParams.h"
#include "NonCopyable.h"
#include "PageView.h"

class ImageId;
class QString;
class QDomDocument;
class QDomElement;

namespace page_split {
class Task;
class CacheDrivenTask;
}  // namespace page_split

namespace fix_orientation {
class Task;
class CacheDrivenTask;

/**
 * \note All methods of this class except the destructor
 *       must be called from the GUI thread only.
 */
class Filter : public ImageSettingsFilter<Settings> {
  DECLARE_NON_COPYABLE(Filter)

 public:
  Filter();

  QString getName() const override;

  QDomElement saveSettings(const ProjectIdWriter& writer, QDomDocument& doc) const override;

  void loadDefaultSettings(const PageInfo& pageInfo, const FixOrientationParams& defaults);

  std::shared_ptr<Task> createTask(const PageId& pageId,
                                   std::shared_ptr<page_split::Task> nextTask,
                                   bool batchProcessing);

  std::shared_ptr<CacheDrivenTask> createCacheDrivenTask(std::shared_ptr<page_split::CacheDrivenTask> nextTask);

 private:
  void writeParams(QDomDocument& doc, QDomElement& filterEl, const ImageId& imageId, int numericId) const;
};
}  // namespace fix_orientation
#endif  // ifndef SCANTAILOR_FIX_ORIENTATION_FILTER_H_
