// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_OUTPUTIMAGE_H_
#define SCANTAILOR_OUTPUT_OUTPUTIMAGE_H_

#include <imageproc/BinaryImage.h>

#include <QImage>

class Dpm;

namespace output {
enum class ForegroundType { COLOR, BINARY, INDEXED };

class OutputImage {
 public:
  OutputImage() = default;

  explicit OutputImage(QImage image);

  OutputImage(QImage image, const imageproc::BinaryImage& foregroundMask, ForegroundType foregroundType);

  OutputImage(QImage image,
              const imageproc::BinaryImage& foregroundMask,
              ForegroundType foregroundType,
              const imageproc::BinaryImage& backgroundMask);

  const QImage& toImage() const { return m_image; }

  operator QImage() const { return m_image; }

  bool isNull() const;

  void setDpm(const Dpm& dpm);

  bool hasSplitLayers() const { return m_hasSplitLayers; }

  bool hasOriginalBackground() const { return m_hasOriginalBackground; }

  QImage getForegroundImage() const;

  QImage getBackgroundImage() const;

  QImage getOriginalBackgroundImage() const;

  static QImage composeSplitLayers(const QImage& foreground,
                                   const QImage& background,
                                   const QImage& originalBackground = QImage());

 private:
  QImage m_image;
  imageproc::BinaryImage m_foregroundMask;
  imageproc::BinaryImage m_backgroundMask;
  ForegroundType m_foregroundType = ForegroundType::COLOR;
  bool m_hasSplitLayers = false;
  bool m_hasOriginalBackground = false;
};
}  // namespace output

#endif  // ifndef SCANTAILOR_OUTPUT_OUTPUTIMAGE_H_
