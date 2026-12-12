// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_PARAMS_H_
#define SCANTAILOR_OUTPUT_PARAMS_H_

#include <dewarping/DistortionModel.h>

#include "ColorParams.h"
#include "DepthPerception.h"
#include "DespeckleLevel.h"
#include "DewarpingOptions.h"
#include "Dpi.h"
#include "PictureShapeOptions.h"

class QDomDocument;
class QDomElement;

namespace output {
class Params {
 public:
  // The smallest output resolution the options panel allows, and the default one.
  static constexpr int MIN_OUTPUT_DPI = 72;
  static constexpr int DEFAULT_OUTPUT_DPI = 600;

  /**
   * Reads the output resolution of a project file. One below MIN_OUTPUT_DPI (also a missing one)
   * can't come from the program; the default is taken instead, as the output step derives sizes
   * from it, which a negative resolution turns negative.
   */
  static Dpi outputDpiFromXml(const QDomElement& el);

  Params();

  Params(const Dpi& dpi,
         const ColorParams& colorParams,
         const SplittingOptions& splittingOptions,
         const PictureShapeOptions& pictureShapeOptions,
         const dewarping::DistortionModel& distortionModel,
         const DepthPerception& depthPerception,
         const DewarpingOptions& dewarpingOptions,
         double despeckleLevel);

  explicit Params(const QDomElement& el);

  const Dpi& outputDpi() const { return m_dpi; }

  void setOutputDpi(const Dpi& dpi) { m_dpi = dpi; }

  const ColorParams& colorParams() const { return m_colorParams; }

  const PictureShapeOptions& pictureShapeOptions() const { return m_pictureShapeOptions; }

  void setPictureShapeOptions(const PictureShapeOptions& opt) { m_pictureShapeOptions = opt; }

  void setColorParams(const ColorParams& params) { m_colorParams = params; }

  const SplittingOptions& splittingOptions() const { return m_splittingOptions; }

  void setSplittingOptions(const SplittingOptions& opt) { m_splittingOptions = opt; }

  const DewarpingOptions& dewarpingOptions() const { return m_dewarpingOptions; }

  void setDewarpingOptions(const DewarpingOptions& opt) { m_dewarpingOptions = opt; }

  const dewarping::DistortionModel& distortionModel() const { return m_distortionModel; }

  void setDistortionModel(const dewarping::DistortionModel& model) { m_distortionModel = model; }

  const DepthPerception& depthPerception() const { return m_depthPerception; }

  void setDepthPerception(DepthPerception depthPerception) { m_depthPerception = depthPerception; }

  double despeckleLevel() const { return m_despeckleLevel; }

  void setDespeckleLevel(double level) { m_despeckleLevel = level; }

  QDomElement toXml(QDomDocument& doc, const QString& name) const;

  bool isBlackOnWhite() const { return m_blackOnWhite; }

  void setBlackOnWhite(bool isBlackOnWhite) { m_blackOnWhite = isBlackOnWhite; }

 private:
  Dpi m_dpi;
  ColorParams m_colorParams;
  SplittingOptions m_splittingOptions;
  PictureShapeOptions m_pictureShapeOptions;
  dewarping::DistortionModel m_distortionModel;
  DepthPerception m_depthPerception;
  DewarpingOptions m_dewarpingOptions;
  double m_despeckleLevel;
  bool m_blackOnWhite;
};
}  // namespace output
#endif  // ifndef SCANTAILOR_OUTPUT_PARAMS_H_
