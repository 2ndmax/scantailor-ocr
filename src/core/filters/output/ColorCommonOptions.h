// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_COLORCOMMONOPTIONS_H_
#define SCANTAILOR_OUTPUT_COLORCOMMONOPTIONS_H_

#include <AutoManualMode.h>

class QString;
class QDomDocument;
class QDomElement;

namespace output {
enum FillingColor { FILL_BACKGROUND, FILL_WHITE, FILL_BLACK };

class ColorCommonOptions {
 public:
  class PosterizationOptions {
   public:
    PosterizationOptions() = default;

    explicit PosterizationOptions(const QDomElement& el);

    QDomElement toXml(QDomDocument& doc, const QString& name) const;

    bool operator==(const PosterizationOptions& other) const;

    bool operator!=(const PosterizationOptions& other) const { return !(*this == other); }

    bool isEnabled() const { return m_isEnabled; }
    void setEnabled(bool enabled) { m_isEnabled = enabled; }

    int getLevel() const { return m_level; }
    void setLevel(int level) { m_level = level; }

    bool isNormalizationEnabled() const { return m_isNormalizationEnabled; }
    void setNormalizationEnabled(bool enabled) { m_isNormalizationEnabled = enabled; }

    bool isForceBlackAndWhite() const { return m_forceBlackAndWhite; }
    void setForceBlackAndWhite(bool enabled) { m_forceBlackAndWhite = enabled; }

   private:
    bool m_isEnabled = false;
    int m_level = 4;
    bool m_isNormalizationEnabled = false;
    bool m_forceBlackAndWhite = true;
  };

  ColorCommonOptions() = default;

  explicit ColorCommonOptions(const QDomElement& el);

  QDomElement toXml(QDomDocument& doc, const QString& name) const;

  bool fillOffcut() const { return m_fillOffcut; }
  void setFillOffcut(bool fillOffcut) { m_fillOffcut = fillOffcut; }

  bool fillOutsidePageBox() const { return m_fillOutsidePageBox; }
  void setFillOutsidePageBox(bool fillOutsidePageBox) { m_fillOutsidePageBox = fillOutsidePageBox; }

  bool fillMargins() const { return m_fillMargins; }
  void setFillMargins(bool val) { m_fillMargins = val; }

  bool normalizeIllumination() const { return m_normalizeIllumination; }
  void setNormalizeIllumination(bool val) { m_normalizeIllumination = val; }

  /** Treat a color source as grayscale, so color and mixed output contain no color. */
  bool isGrayscaleOutput() const { return m_grayscaleOutput; }
  void setGrayscaleOutput(bool val) { m_grayscaleOutput = val; }

  double wienerCoef() const { return m_wienerCoef; }
  void setWienerCoef(double val) { m_wienerCoef = val; }
  int wienerWindowSize() const { return m_wienerWindowSize; }
  void setWienerWindowSize(int val) { m_wienerWindowSize = val; }

  // A strength of 0 turns "Subtract background" off.
  double subtractBackgroundCoef() const { return m_subtractBackgroundCoef; }
  void setSubtractBackgroundCoef(double val) { m_subtractBackgroundCoef = val; }
  int subtractBackgroundRadius() const { return m_subtractBackgroundRadius; }
  void setSubtractBackgroundRadius(int val) { m_subtractBackgroundRadius = val; }
  bool subtractBackgroundWhite() const { return m_subtractBackgroundWhite; }
  void setSubtractBackgroundWhite(bool val) { m_subtractBackgroundWhite = val; }

  bool chromaDenoise() const { return m_chromaDenoise; }
  void setChromaDenoise(bool val) { m_chromaDenoise = val; }
  int chromaRadius() const { return m_chromaRadius; }
  void setChromaRadius(int val) { m_chromaRadius = val; }
  int chromaGrayLimit() const { return m_chromaGrayLimit; }
  void setChromaGrayLimit(int val) { m_chromaGrayLimit = val; }

  // A strength of 0 turns the KNN denoiser or sharpening off.
  double knnCoef() const { return m_knnCoef; }
  void setKnnCoef(double val) { m_knnCoef = val; }
  int knnRadius() const { return m_knnRadius; }
  void setKnnRadius(int val) { m_knnRadius = val; }
  double sharpenCoef() const { return m_sharpenCoef; }
  void setSharpenCoef(double val) { m_sharpenCoef = val; }
  int sharpenRadius() const { return m_sharpenRadius; }
  void setSharpenRadius(int val) { m_sharpenRadius = val; }

  FillingColor getFillingColor() const { return m_fillingColor; }
  void setFillingColor(FillingColor fillingColor) { m_fillingColor = fillingColor; }

  bool operator==(const ColorCommonOptions& other) const;

  bool operator!=(const ColorCommonOptions& other) const { return !(*this == other); }

  const PosterizationOptions& getPosterizationOptions() const { return m_posterizationOptions; }
  void setPosterizationOptions(const PosterizationOptions& options) { m_posterizationOptions = options; }

 private:
  static FillingColor parseFillingColor(const QString& str);

  static QString formatFillingColor(FillingColor type);

  bool m_fillOffcut = true;
  bool m_fillOutsidePageBox = false;
  bool m_fillMargins = true;
  bool m_normalizeIllumination = false;
  bool m_grayscaleOutput = false;

  double m_wienerCoef = 0.0;
  int m_wienerWindowSize = 5;
  double m_subtractBackgroundCoef = 0.0;
  int m_subtractBackgroundRadius = 45;
  bool m_subtractBackgroundWhite = false;
  bool m_chromaDenoise = false;
  int m_chromaRadius = 3;
  int m_chromaGrayLimit = 15;
  double m_knnCoef = 0.0;
  int m_knnRadius = 7;
  double m_sharpenCoef = 0.0;
  int m_sharpenRadius = 2;

  FillingColor m_fillingColor = FILL_BACKGROUND;
  PosterizationOptions m_posterizationOptions;
};

}  // namespace output
#endif  // ifndef SCANTAILOR_OUTPUT_COLORCOMMONOPTIONS_H_
