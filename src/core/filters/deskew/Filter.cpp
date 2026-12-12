// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Filter.h"
#include "PageInfo.h"

#include <OrderByDeviationProvider.h>
#include "select_content/CacheDrivenTask.h"
#include "select_content/Task.h"

#include <utility>

#include "AbstractRelinker.h"
#include "CacheDrivenTask.h"
#include "DeskewParams.h"
#include "ProjectIdReader.h"
#include "ProjectIdWriter.h"
#include "Task.h"
#include "Utils.h"

namespace deskew {
Filter::Filter(std::shared_ptr<ProcessingOptions> processingOptions, std::shared_ptr<const DeskewParams> defaultParams)
    : ImageSettingsFilter("deskew", PAGE_VIEW),
      m_processingOptions(std::move(processingOptions)),
      m_defaultParams(std::move(defaultParams)) {
  const PageOrderOption::ProviderPtr defaultOrder;
  const auto orderByDeviation = std::make_shared<OrderByDeviationProvider>(m_settings->deviationProvider());
  addPageOrderOption({tr("Natural order"), defaultOrder});
  addPageOrderOption({tr("Order by decreasing deviation"), orderByDeviation});
}

QString Filter::getName() const {
  return QCoreApplication::translate("deskew::Filter", "Deskew");
}

QDomElement Filter::saveSettings(const ProjectIdWriter& writer, QDomDocument& doc) const {
  QDomElement filterEl(doc.createElement(m_tag));

  int contentPages = 0;
  int topEdgePages = 0;
  writer.enumPages([&](const PageId& pageId, const int numericId) {
    const std::unique_ptr<Params> params(m_settings->getPageParams(pageId));
    if (!params) {
      return;
    }
    writer.appendPage(doc, filterEl, numericId, params->toXml(doc, "params"));
    if (params->detection() == DETECT_TOP_EDGE) {
      ++topEdgePages;
    } else {
      ++contentPages;
    }
  });
  // The detection method is stored per page. Other ScanTailor versions only know this project-wide
  // attribute, so it gets the method most pages use.
  filterEl.setAttribute("algoContentBased", topEdgePages > contentPages ? "0" : "1");

  saveImageSettings(writer, doc, filterEl);
  return filterEl;
}

std::shared_ptr<Task> Filter::createTask(const PageId& pageId,
                                         std::shared_ptr<select_content::Task> nextTask,
                                         const bool batchProcessing,
                                         const bool debug) {
  return std::make_shared<Task>(std::static_pointer_cast<Filter>(shared_from_this()), m_settings, m_imageSettings,
                                std::move(nextTask), pageId, m_processingOptions->blackOnWhiteDetection,
                                m_defaultParams->isAutoOblique(), m_defaultParams->getDetection(), batchProcessing,
                                debug);
}

std::shared_ptr<CacheDrivenTask> Filter::createCacheDrivenTask(
    std::shared_ptr<select_content::CacheDrivenTask> nextTask) {
  return std::make_shared<CacheDrivenTask>(m_settings, std::move(nextTask));
}

void Filter::loadDefaultSettings(const PageInfo& pageInfo, const DeskewParams& defaults) {
  if (!m_settings->isParamsNull(pageInfo.id()))
    return;

  m_settings->setPageParams(pageInfo.id(), Utils::buildDefaultParams(defaults));
}

}  // namespace deskew
