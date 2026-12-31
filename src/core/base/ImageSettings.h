// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_IMAGESETTINGS_H_
#define SCANTAILOR_CORE_IMAGESETTINGS_H_

#include <foundation/NonCopyable.h>
#include <imageproc/BinaryThreshold.h>

#include <QtCore/QMutex>
#include <QtXml/QDomDocument>
#include <memory>
#include <unordered_map>

#include "PageId.h"

class AbstractRelinker;
class ProjectIdReader;

class ImageSettings {
  DECLARE_NON_COPYABLE(ImageSettings)
 public:
  class PageParams {
   public:
    PageParams();

    PageParams(const imageproc::BinaryThreshold& bwThreshold, bool blackOnWhite);

    explicit PageParams(const QDomElement& el);

    QDomElement toXml(QDomDocument& doc, const QString& name) const;

    const imageproc::BinaryThreshold& getBwThreshold() const;

    void setBwThreshold(const imageproc::BinaryThreshold& bwThreshold);

    bool isBlackOnWhite() const;

    void setBlackOnWhite(bool blackOnWhite);

   private:
    imageproc::BinaryThreshold m_bwThreshold;
    bool m_blackOnWhite;
  };

  ImageSettings() = default;

  virtual ~ImageSettings() = default;

  void clear();

  /**
   * Replaces the settings with those of the project file's <image-settings> element of a filter.
   */
  void load(const ProjectIdReader& reader, const QDomElement& imageSettingsEl);

  void performRelinking(const AbstractRelinker& relinker);

  void setPageParams(const PageId& pageId, const PageParams& params);

  std::unique_ptr<PageParams> getPageParams(const PageId& pageId) const;

  /** Returns stored params for any sub-page of \p imageId (SINGLE, LEFT, RIGHT), or null if absent. */
  std::unique_ptr<PageParams> getAnyPageParams(const ImageId& imageId) const;

 private:
  using PerPageParams = std::unordered_map<PageId, PageParams>;

  mutable QMutex m_mutex;
  PerPageParams m_perPageParams;
};


inline const imageproc::BinaryThreshold& ImageSettings::PageParams::getBwThreshold() const {
  return m_bwThreshold;
}

inline void ImageSettings::PageParams::setBwThreshold(const imageproc::BinaryThreshold& bwThreshold) {
  PageParams::m_bwThreshold = bwThreshold;
}

inline bool ImageSettings::PageParams::isBlackOnWhite() const {
  return m_blackOnWhite;
}

inline void ImageSettings::PageParams::setBlackOnWhite(bool blackOnWhite) {
  PageParams::m_blackOnWhite = blackOnWhite;
}

#endif  // SCANTAILOR_CORE_IMAGESETTINGS_H_
