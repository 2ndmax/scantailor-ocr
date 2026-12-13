// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OutputImage.h"

#include <imageproc/Dpm.h>
#include <imageproc/ImageCombination.h>
#include <imageproc/Posterizer.h>

#include <utility>

using namespace imageproc;

namespace output {
OutputImage::OutputImage(QImage image) : m_image(std::move(image)) {}

OutputImage::OutputImage(QImage image, BinaryImage foregroundMask, ForegroundType foregroundType)
    : m_image(std::move(image)),
      m_foregroundMask(std::move(foregroundMask)),
      m_foregroundType(foregroundType),
      m_hasSplitLayers(true) {}

OutputImage::OutputImage(QImage image,
                         BinaryImage foregroundMask,
                         ForegroundType foregroundType,
                         BinaryImage backgroundMask)
    : m_image(std::move(image)),
      m_foregroundMask(std::move(foregroundMask)),
      m_backgroundMask(std::move(backgroundMask)),
      m_foregroundType(foregroundType),
      m_hasSplitLayers(true),
      m_hasOriginalBackground(true) {}

bool OutputImage::isNull() const {
  return m_image.isNull() || (m_hasSplitLayers && m_foregroundMask.isNull())
         || (m_hasOriginalBackground && m_backgroundMask.isNull());
}

void OutputImage::setDpm(const Dpm& dpm) {
  m_image.setDotsPerMeterX(dpm.horizontal());
  m_image.setDotsPerMeterY(dpm.vertical());
}

QImage OutputImage::getForegroundImage() const {
  QImage foreground = m_image;
  applyMask(foreground, m_foregroundMask);
  switch (m_foregroundType) {
    case ForegroundType::BINARY:
      return foreground.convertToFormat(QImage::Format_Mono);
    case ForegroundType::INDEXED:
      return Posterizer::convertToIndexed(foreground);
    case ForegroundType::COLOR:
      return foreground;
  }
  return foreground;
}

QImage OutputImage::getBackgroundImage() const {
  QImage background = m_image;
  applyMask(background, m_foregroundMask.inverted());
  if (m_hasOriginalBackground) {
    applyMask(background, m_backgroundMask);
  }
  return background;
}

QImage OutputImage::getOriginalBackgroundImage() const {
  QImage originalBackground = m_image;
  applyMask(originalBackground, m_foregroundMask.inverted());
  applyMask(originalBackground, m_backgroundMask.inverted(), BLACK);
  return originalBackground;
}

QImage OutputImage::composeSplitLayers(const QImage& foreground,
                                       const QImage& background,
                                       const QImage& originalBackground) {
  if (foreground.isNull() || background.isNull()) {
    return {};
  }
  if (!originalBackground.isNull()) {
    const BinaryImage foregroundMask = BinaryImage(originalBackground, BinaryThreshold(255)).inverted();
    const BinaryImage backgroundMask = BinaryImage(originalBackground, BinaryThreshold(1));
    QImage image(originalBackground);
    combineImages(image, foreground, foregroundMask);
    combineImages(image, background, backgroundMask);
    return image;
  }
  QImage image(background);
  combineImages(image, foreground);
  return image;
}
}  // namespace output
