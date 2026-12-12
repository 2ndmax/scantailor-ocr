// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_PARAMS_H_
#define SCANTAILOR_OUTPUT_PARAMS_H_

#include <dewarping/DistortionModel.h>

#include "OutputOptions.h"

namespace output {
class Params {
 public:
  // The smallest output resolution the options panel allows, and the default one.
  static constexpr int MIN_OUTPUT_DPI = OutputOptions::MIN_DPI;
  static constexpr int DEFAULT_OUTPUT_DPI = OutputOptions::DEFAULT_DPI;

  /**
   * Reads the output resolution of a project file. One below MIN_OUTPUT_DPI (also a missing one)
   * can't come from the program; the default is taken instead, as the output step derives sizes
   * from it, which a negative resolution turns negative.
   */
  static Dpi outputDpiFromXml(const QDomElement& el) { return OutputOptions::readDpi(el); }

  Params() = default;

  explicit Params(const OutputOptions& options) : m_options(options) {}

  Params(const Dpi& dpi,
         const ColorParams& colorParams,
         const SplittingOptions& splittingOptions,
         const PictureShapeOptions& pictureShapeOptions,
         const dewarping::DistortionModel& distortionModel,
         const DepthPerception& depthPerception,
         const DewarpingOptions& dewarpingOptions,
         double despeckleLevel);

  explicit Params(const QDomElement& el);

  const Dpi& outputDpi() const { return m_options.dpi; }

  void setOutputDpi(const Dpi& dpi) { m_options.dpi = dpi; }

  const ColorParams& colorParams() const { return m_options.colorParams; }

  const PictureShapeOptions& pictureShapeOptions() const { return m_options.pictureShapeOptions; }

  void setPictureShapeOptions(const PictureShapeOptions& opt) { m_options.pictureShapeOptions = opt; }

  void setColorParams(const ColorParams& params) { m_options.colorParams = params; }

  const SplittingOptions& splittingOptions() const { return m_options.splittingOptions; }

  void setSplittingOptions(const SplittingOptions& opt) { m_options.splittingOptions = opt; }

  const DewarpingOptions& dewarpingOptions() const { return m_options.dewarpingOptions; }

  void setDewarpingOptions(const DewarpingOptions& opt) { m_options.dewarpingOptions = opt; }

  const dewarping::DistortionModel& distortionModel() const { return m_distortionModel; }

  void setDistortionModel(const dewarping::DistortionModel& model) { m_distortionModel = model; }

  const DepthPerception& depthPerception() const { return m_options.depthPerception; }

  void setDepthPerception(DepthPerception depthPerception) { m_options.depthPerception = depthPerception; }

  double despeckleLevel() const { return m_options.despeckleLevel; }

  void setDespeckleLevel(double level) { m_options.despeckleLevel = level; }

  QDomElement toXml(QDomDocument& doc, const QString& name) const;

  bool isBlackOnWhite() const { return m_blackOnWhite; }

  void setBlackOnWhite(bool isBlackOnWhite) { m_blackOnWhite = isBlackOnWhite; }

  const OutputOptions& options() const { return m_options; }
  OutputOptions& options() { return m_options; }

 private:
  OutputOptions m_options;
  dewarping::DistortionModel m_distortionModel;
  bool m_blackOnWhite = true;
};
}  // namespace output
#endif  // ifndef SCANTAILOR_OUTPUT_PARAMS_H_
