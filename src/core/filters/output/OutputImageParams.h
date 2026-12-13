// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_OUTPUTIMAGEPARAMS_H_
#define SCANTAILOR_OUTPUT_OUTPUTIMAGEPARAMS_H_

#include <DistortionModel.h>
#include <ImageTransformation.h>

#include <QRect>
#include <QSize>

#include "OutputProcessingParams.h"
#include "Params.h"

class ImageTransformation;
class QDomDocument;
class QDomElement;
class QTransform;

namespace output {
/**
 * \brief Parameters of the output image used to determine if we need to re-generate it.
 */
class OutputImageParams {
 public:
  OutputImageParams(const QSize& outImageSize,
                    const QRect& contentRect,
                    ImageTransformation xform,
                    const Params& params,
                    const OutputProcessingParams& processing);

  explicit OutputImageParams(const QDomElement& el);

  const Params& params() const { return m_params; }

  void setDistortionModel(const dewarping::DistortionModel& model) { m_params.setDistortionModel(model); }
  void setBlackOnWhite(bool blackOnWhite) { m_params.setBlackOnWhite(blackOnWhite); }
  void setOutputProcessingParams(const OutputProcessingParams& processing) { m_outputProcessingParams = processing; }

  QDomElement toXml(QDomDocument& doc, const QString& name) const;

  /**
   * \brief Returns true if two sets of parameters are close enough
   *        to avoid re-generating the output image.
   */
  bool matches(const OutputImageParams& other) const;

 private:
  class PartialXform {
   public:
    PartialXform();

    PartialXform(const QTransform& xform);

    explicit PartialXform(const QDomElement& el);

    QDomElement toXml(QDomDocument& doc, const QString& name) const;

    bool matches(const PartialXform& other) const;

   private:
    static bool closeEnough(double v1, double v2);

    double m_11;
    double m_12;
    double m_21;
    double m_22;
  };

  /** Pixel size of the output image. */
  QSize m_size;

  /** Content rectangle in output image coordinates. */
  QRect m_contentRect;

  /** Crop area in output image coordinates. */
  QPolygonF m_cropArea;

  /**
   * Some parameters from the transformation matrix that maps
   * source image coordinates to unscaled (disregarding dpi changes)
   * output image coordinates.
   */
  PartialXform m_partialXform;

  // Snapshot of the settings used for this image, independent of subsequent page edits.
  Params m_params;
  OutputProcessingParams m_outputProcessingParams;
};
}  // namespace output
#endif  // ifndef SCANTAILOR_OUTPUT_OUTPUTIMAGEPARAMS_H_
