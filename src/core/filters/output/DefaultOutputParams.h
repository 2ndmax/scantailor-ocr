// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_DEFAULTOUTPUTPARAMS_H_
#define SCANTAILOR_OUTPUT_DEFAULTOUTPUTPARAMS_H_

#include "OutputOptions.h"

namespace output {
class DefaultOutputParams {
 public:
  DefaultOutputParams() = default;

  DefaultOutputParams(const Dpi& dpi,
                      const ColorParams& colorParams,
                      const SplittingOptions& splittingOptions,
                      const PictureShapeOptions& pictureShapeOptions,
                      const DepthPerception& depthPerception,
                      const DewarpingOptions& dewarpingOptions,
                      double despeckleLevel);

  explicit DefaultOutputParams(const QDomElement& el);

  QDomElement toXml(QDomDocument& doc, const QString& name) const;

  const Dpi& getDpi() const { return m_options.dpi; }

  void setDpi(const Dpi& dpi) { m_options.dpi = dpi; }

  const ColorParams& getColorParams() const { return m_options.colorParams; }

  void setColorParams(const ColorParams& colorParams) { m_options.colorParams = colorParams; }

  const SplittingOptions& getSplittingOptions() const { return m_options.splittingOptions; }

  void setSplittingOptions(const SplittingOptions& splittingOptions) { m_options.splittingOptions = splittingOptions; }

  const PictureShapeOptions& getPictureShapeOptions() const { return m_options.pictureShapeOptions; }

  void setPictureShapeOptions(const PictureShapeOptions& pictureShapeOptions) { m_options.pictureShapeOptions = pictureShapeOptions; }

  const DepthPerception& getDepthPerception() const { return m_options.depthPerception; }

  void setDepthPerception(const DepthPerception& depthPerception) { m_options.depthPerception = depthPerception; }

  const DewarpingOptions& getDewarpingOptions() const { return m_options.dewarpingOptions; }

  void setDewarpingOptions(const DewarpingOptions& dewarpingOptions) { m_options.dewarpingOptions = dewarpingOptions; }

  double getDespeckleLevel() const { return m_options.despeckleLevel; }

  void setDespeckleLevel(double despeckleLevel) { m_options.despeckleLevel = despeckleLevel; }

  const OutputOptions& options() const { return m_options; }
  OutputOptions& options() { return m_options; }

 private:
  OutputOptions m_options;
};
}  // namespace output

#endif  // ifndef SCANTAILOR_OUTPUT_DEFAULTOUTPUTPARAMS_H_
