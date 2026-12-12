// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_BLACKWHITEOPTIONS_H_
#define SCANTAILOR_OUTPUT_BLACKWHITEOPTIONS_H_

#include <array>

class QString;
class QDomDocument;
class QDomElement;

namespace output {
enum BinarizationMethod {
  T_OTSU,
  T_SAUVOLA,
  T_WOLF,
  T_FOX,
  T_WINDOW,
  T_BRADLEY,
  T_GRAD,
  T_EDGEPLUS,
  T_BLURDIV,
  T_EDGEDIV,
  // Taken from ScanTailor Experimental.
  T_GATOS,
  T_NICK,
  T_SINGH,
  T_ROBUST,
  T_MULTISCALE
};

class BlackWhiteOptions {
 public:
  static constexpr double MIN_COLORED_DIMMING = -1.0;
  static constexpr double MAX_COLORED_DIMMING = 2.0;
  // The smallest window size the options panel allows, and the default one.
  static constexpr int MIN_WINDOW_SIZE = 3;
  static constexpr int DEFAULT_WINDOW_SIZE = 200;
  static constexpr int METHOD_COUNT = T_MULTISCALE + 1;

  class ColorSegmenterOptions {
   public:
    ColorSegmenterOptions() = default;

    explicit ColorSegmenterOptions(const QDomElement& el);

    QDomElement toXml(QDomDocument& doc, const QString& name) const;

    bool operator==(const ColorSegmenterOptions& other) const;

    bool operator!=(const ColorSegmenterOptions& other) const { return !(*this == other); }

    bool isEnabled() const { return m_isEnabled; }
    void setEnabled(bool enabled) { m_isEnabled = enabled; }

    int getNoiseReduction() const { return m_noiseReduction; }
    void setNoiseReduction(int noiseReduction) { m_noiseReduction = noiseReduction; }

    int getRedThresholdAdjustment() const { return m_redThresholdAdjustment; }
    void setRedThresholdAdjustment(int value) { m_redThresholdAdjustment = value; }

    int getGreenThresholdAdjustment() const { return m_greenThresholdAdjustment; }
    void setGreenThresholdAdjustment(int value) { m_greenThresholdAdjustment = value; }

    int getBlueThresholdAdjustment() const { return m_blueThresholdAdjustment; }
    void setBlueThresholdAdjustment(int value) { m_blueThresholdAdjustment = value; }

    /// Posterizing of the text colors, for black and white and mixed pages. Kept apart from the
    /// posterizing of whole color pages; older projects had one setting for both.
    bool isPosterizeEnabled() const { return m_posterizeEnabled; }
    void setPosterizeEnabled(bool enabled) { m_posterizeEnabled = enabled; }

    /// K-means: the letter colors are reduced to this many colors (idea from ScanTailor
    /// Experimental), instead of posterizing them. With a fixed black, one color is pure black.
    bool isKMeansEnabled() const { return m_kmeansEnabled; }
    void setKMeansEnabled(bool enabled) { m_kmeansEnabled = enabled; }

    int getKMeansColors() const { return m_kmeansColors; }
    void setKMeansColors(int colors) { m_kmeansColors = colors; }

    bool isKMeansBlackFixed() const { return m_kmeansBlackFixed; }
    void setKMeansBlackFixed(bool fixed) { m_kmeansBlackFixed = fixed; }

    static constexpr int DEFAULT_KMEANS_COLORS = 6;
    static constexpr int MIN_KMEANS_COLORS = 2;
    static constexpr int MAX_KMEANS_COLORS = 16;

   private:
    bool m_isEnabled = false;
    int m_noiseReduction = 7;
    int m_redThresholdAdjustment = 0;
    int m_greenThresholdAdjustment = 0;
    int m_blueThresholdAdjustment = 0;
    bool m_posterizeEnabled = false;
    bool m_kmeansEnabled = false;
    int m_kmeansColors = DEFAULT_KMEANS_COLORS;
    bool m_kmeansBlackFixed = true;
  };

  BlackWhiteOptions();

  explicit BlackWhiteOptions(const QDomElement& el);

  QDomElement toXml(QDomDocument& doc, const QString& name) const;

  bool operator==(const BlackWhiteOptions& other) const;

  bool operator!=(const BlackWhiteOptions& other) const { return !(*this == other); }

  /// What the threshold calculation of a binarization method is given. Each method keeps its own, so
  /// that switching to another method and back loses nothing. Otsu uses no window and no strength.
  struct MethodValues {
    int thresholdAdjustment;
    double coef;
    int windowSize;

    bool operator==(const MethodValues& other) const;

    bool operator!=(const MethodValues& other) const { return !(*this == other); }
  };

  static MethodValues defaultValues(BinarizationMethod method);

  MethodValues values(BinarizationMethod method) const;

  void setValues(BinarizationMethod method, const MethodValues& values);

  /// The values of the method set for the page.
  MethodValues values() const { return values(m_binarizationMethod); }

  bool normalizeIllumination() const { return m_normalizeIllumination; }
  void setNormalizeIllumination(bool val) { m_normalizeIllumination = val; }

  bool isSavitzkyGolaySmoothingEnabled() const { return m_savitzkyGolaySmoothingEnabled; }
  void setSavitzkyGolaySmoothingEnabled(bool value) { m_savitzkyGolaySmoothingEnabled = value; }

  bool isMorphologicalSmoothingEnabled() const { return m_morphologicalSmoothingEnabled; }
  void setMorphologicalSmoothingEnabled(bool value) { m_morphologicalSmoothingEnabled = value; }

  /// The bounds work the same with every binarization method: darker pixels are always black, lighter
  /// ones always white.
  int getLowerBound() const { return m_lowerBound; }
  void setLowerBound(int lowerBound) { m_lowerBound = lowerBound; }

  int getUpperBound() const { return m_upperBound; }
  void setUpperBound(int upperBound) { m_upperBound = upperBound; }

  /// Colored pixels are darkened (positive, up to 2) or lightened towards white (negative, down to -1)
  /// before binarization, the more the more saturated they are. 0 changes nothing.
  double getColoredDimming() const { return m_coloredDimming; }
  void setColoredDimming(double coloredDimming) { m_coloredDimming = coloredDimming; }

  BinarizationMethod getBinarizationMethod() const { return m_binarizationMethod; }
  void setBinarizationMethod(BinarizationMethod value) { m_binarizationMethod = value; }

  const ColorSegmenterOptions& getColorSegmenterOptions() const { return m_colorSegmenterOptions; }
  void setColorSegmenterOptions(const ColorSegmenterOptions& value) { m_colorSegmenterOptions = value; }

  /// Exact name as stored in a project. The CLI normalizes its input separately.
  static bool findMethod(const QString& name, BinarizationMethod* out);

  static QString formatBinarizationMethod(BinarizationMethod type);

 private:
  void setAllValuesToDefaults();

  bool m_savitzkyGolaySmoothingEnabled = true;
  bool m_morphologicalSmoothingEnabled = true;
  bool m_normalizeIllumination = true;
  std::array<MethodValues, METHOD_COUNT> m_values;
  int m_lowerBound = 1;
  int m_upperBound = 254;
  double m_coloredDimming = 0.0;
  BinarizationMethod m_binarizationMethod = T_OTSU;
  ColorSegmenterOptions m_colorSegmenterOptions;
};
}  // namespace output
#endif  // ifndef SCANTAILOR_OUTPUT_BLACKWHITEOPTIONS_H_
