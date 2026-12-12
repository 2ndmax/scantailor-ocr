// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Filter.h"
#include "PageInfo.h"

#include "page_split/CacheDrivenTask.h"
#include "page_split/Task.h"

#include <QCoreApplication>
#include <utility>

#include "CacheDrivenTask.h"
#include "FixOrientationParams.h"
#include "ImageSettings.h"
#include "ImageTrim.h"
#include "ProjectIdReader.h"
#include "ProjectIdWriter.h"
#include "Settings.h"
#include "Task.h"
#include "Utils.h"

namespace fix_orientation {
Filter::Filter() : ImageSettingsFilter("fix-orientation", IMAGE_VIEW) {}

QString Filter::getName() const {
  return QCoreApplication::translate("fix_orientation::Filter", "Import");
}

QDomElement Filter::saveSettings(const ProjectIdWriter& writer, QDomDocument& doc) const {
  QDomElement filterEl(doc.createElement(m_tag));
  writer.enumImages(
      [&](const ImageId& imageId, const int numericId) { this->writeParams(doc, filterEl, imageId, numericId); });

  saveImageSettings(writer, doc, filterEl);
  return filterEl;
}

std::shared_ptr<Task> Filter::createTask(const PageId& pageId,
                                         std::shared_ptr<page_split::Task> nextTask,
                                         const bool batchProcessing) {
  return std::make_shared<Task>(pageId, std::static_pointer_cast<Filter>(shared_from_this()), m_settings,
                                m_imageSettings, std::move(nextTask), batchProcessing);
}

std::shared_ptr<CacheDrivenTask> Filter::createCacheDrivenTask(std::shared_ptr<page_split::CacheDrivenTask> nextTask) {
  return std::make_shared<CacheDrivenTask>(m_settings, std::move(nextTask));
}

void Filter::writeParams(QDomDocument& doc, QDomElement& filterEl, const ImageId& imageId, int numericId) const {
  // A rotation of 0 is saved too: an image without one gets the default rotation when loaded.
  const bool hasRotation = !m_settings->isRotationNull(imageId);
  const ImageTrim trim(m_settings->getTrim(imageId));

  if (!hasRotation && !trim.enabled) {
    return;
  }

  QDomElement imageEl(doc.createElement("image"));
  imageEl.setAttribute("id", numericId);
  if (hasRotation) {
    imageEl.appendChild(m_settings->getRotationFor(imageId).toXml(doc, "rotation"));
  }
  if (trim.enabled) {
    QDomElement trimEl(doc.createElement("trim"));
    trimEl.setAttribute("enabled", "1");
    trimEl.setAttribute("left", QString::number(trim.left));
    trimEl.setAttribute("right", QString::number(trim.right));
    trimEl.setAttribute("top", QString::number(trim.top));
    trimEl.setAttribute("bottom", QString::number(trim.bottom));
    imageEl.appendChild(trimEl);
  }
  filterEl.appendChild(imageEl);
}

void Filter::loadDefaultSettings(const PageInfo& pageInfo, const FixOrientationParams& defaults) {
  if (!m_settings->isRotationNull(pageInfo.id().imageId()))
    return;

  m_settings->applyRotation(pageInfo.id().imageId(), Utils::getDefaultOrthogonalRotation(defaults));
}

}  // namespace fix_orientation
