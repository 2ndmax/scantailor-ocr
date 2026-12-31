// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_FILTERDATA_H_
#define SCANTAILOR_CORE_FILTERDATA_H_

#include <BinaryThreshold.h>
#include <GrayImage.h>

#include <QImage>
#include <memory>
#include <mutex>

#include "ImageSettings.h"
#include "ImageTransformation.h"

class FilterData {
  // Member-wise copying is OK.
 public:
  explicit FilterData(const QImage& image);

  FilterData(const FilterData& other, const ImageTransformation& xform);

  FilterData(const FilterData& other) = default;

  FilterData& operator=(const FilterData& other) = default;

  imageproc::BinaryThreshold bwThreshold() const;

  const ImageTransformation& xform() const;

  void setXform(const ImageTransformation& xform);

  const QImage& origImage() const;

  const imageproc::GrayImage& grayImage() const;

  bool isBlackOnWhite() const;

  imageproc::BinaryThreshold bwThresholdBlackOnWhite() const;

  imageproc::GrayImage grayImageBlackOnWhite() const;

  void updateImageParams(const ImageSettings::PageParams& imageParams);

 private:
  struct GrayCache {
    std::once_flag once;
    imageproc::GrayImage image;
  };

  QImage m_origImage;
  std::shared_ptr<GrayCache> m_grayCache;
  ImageTransformation m_xform;
  ImageSettings::PageParams m_imageParams;
};


inline const ImageTransformation& FilterData::xform() const {
  return m_xform;
}

inline void FilterData::setXform(const ImageTransformation& xform) {
  m_xform = xform;
}

inline const QImage& FilterData::origImage() const {
  return m_origImage;
}

inline void FilterData::updateImageParams(const ImageSettings::PageParams& imageParams) {
  m_imageParams = imageParams;
}


#endif  // ifndef SCANTAILOR_CORE_FILTERDATA_H_
