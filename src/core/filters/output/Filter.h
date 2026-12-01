// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_FILTER_H_
#define SCANTAILOR_OUTPUT_FILTER_H_

#include <QCoreApplication>
#include <QImage>
#include <memory>
#include <optional>

#include "AbstractFilter.h"

namespace output {
class DefaultOutputParams;
}
#include "ColorModeDetector.h"
#include "ColorParams.h"
#include "DefaultOutputParams.h"
#include "FilterResult.h"
#include "NonCopyable.h"
#include "PageView.h"
#include "ProcessingOptions.h"

class PageInfo;
class TaskStatus;
class ThumbnailPixmapCache;
class OutputFileNameGenerator;
class QString;

namespace output {
class LastImageViewTab;
class Task;
class CacheDrivenTask;
class Settings;
class GeometryCollector;

class Filter : public AbstractFilter {
  DECLARE_NON_COPYABLE(Filter)

  Q_DECLARE_TR_FUNCTIONS(output::Filter)
 public:
  Filter(std::shared_ptr<ProcessingOptions> processingOptions);

  ~Filter() override;

  QString getName() const override;

  PageView getView() const override;

  void performRelinking(const AbstractRelinker& relinker) override;

  QDomElement saveSettings(const ProjectIdWriter& writer, QDomDocument& doc) const override;

  void loadSettings(const ProjectIdReader& reader, const QDomElement& filtersEl) override;

  void loadDefaultSettings(const PageInfo& pageInfo, const DefaultOutputParams& defaults);

  std::shared_ptr<Task> createTask(const PageId& pageId,
                                   std::shared_ptr<ThumbnailPixmapCache> thumbnailCache,
                                   const OutputFileNameGenerator& outFileNameGen,
                                   bool batch,
                                   bool debug);

  std::shared_ptr<CacheDrivenTask> createCacheDrivenTask(const OutputFileNameGenerator& outFileNameGen);

  const std::shared_ptr<Settings>& settings() const { return m_settings; }

  /** Whether the page is set to the "Mixed" colour mode. Used by the PDF export. */
  bool isMixedMode(const PageId& pageId) const;

  /** The color mode the page has in the project, whether set by the user or detected. */
  ColorMode colorMode(const PageId& pageId) const;

  /**
   * Whether the output files of the page were written. The Output step removes the parameters
   * they were written with if it can't write them.
   */
  bool hasOutputParams(const PageId& pageId) const;

  struct DewarpingSummary {
    QString mode;
    bool isOff = true;
    bool modelValid = false;
    bool noModelFound = false;
  };

  /** Dewarping status of the page for reporting. */
  DewarpingSummary dewarpingSummary(const PageId& pageId) const;

  struct PageSettingsSummary {
    int dpiX = 600;
    int dpiY = 600;
    ColorMode colorMode = BLACK_AND_WHITE;
    QString binarizationMethod;
    int thresholdAdjustment = 0;
    double despeckleLevel = 0.0;
    QString dewarpingMode;
    bool fillOffcut = true;
    bool fillOutsidePageBox = false;
    bool fillMargins = true;
    FillingColor fillingColor = FILL_BACKGROUND;
    bool normalizeIlluminationBW = false;
    bool normalizeIlluminationColor = false;
    bool grayscaleOutput = false;
    bool dewarpingPostDeskew = true;
    bool dewarpingEvenOutLetterWidths = false;
    double depthPerception = DepthPerception::defaultValue();
    bool blackOnWhite = true;
    PictureShapeOptions pictureShape;
    SplittingOptions splitting;
    PhotoAdjustments photoAdjustments;
    ColorCommonOptions colorCommon;
    BlackWhiteOptions blackWhite;
  };

  /** Output settings of the page for --project-info. */
  PageSettingsSummary pageSettingsSummary(const PageId& pageId) const;

  struct PictureShapePatch {
    std::optional<PictureShape> shape;
    std::optional<int> sensitivity;
    std::optional<bool> higherSearchSensitivity;
  };

  struct SplittingPatch {
    std::optional<bool> splitOutput;
    std::optional<SplittingMode> mode;
    std::optional<bool> originalBackground;
  };

  struct PhotoAdjustmentsPatch {
    std::optional<int> temperature;
    std::optional<int> tint;
    std::optional<double> exposure;
    std::optional<int> contrast;
    std::optional<int> highlights;
    std::optional<int> shadows;
    std::optional<int> whites;
    std::optional<int> blacks;
    std::optional<bool> keepWhite;
  };

  struct WienerPatch {
    std::optional<double> coef;
    std::optional<int> windowSize;
  };

  struct SubtractBackgroundPatch {
    std::optional<double> coef;
    std::optional<int> radius;
    std::optional<bool> white;
  };

  struct ChromaDenoisePatch {
    std::optional<bool> enabled;
    std::optional<int> radius;
    std::optional<int> grayLimit;
  };

  struct KnnPatch {
    std::optional<double> coef;
    std::optional<int> radius;
  };

  struct SharpenPatch {
    std::optional<double> coef;
    std::optional<int> radius;
  };

  struct PosterizationPatch {
    std::optional<bool> enabled;
    std::optional<int> level;
    std::optional<bool> normalizationEnabled;
    std::optional<bool> forceBlackAndWhite;
  };

  struct ColorSegmenterPatch {
    std::optional<bool> enabled;
    std::optional<int> noiseReduction;
    std::optional<int> redThresholdAdjustment;
    std::optional<int> greenThresholdAdjustment;
    std::optional<int> blueThresholdAdjustment;
    std::optional<bool> posterize;
    std::optional<bool> kmeans;
    std::optional<int> kmeansColors;
    std::optional<bool> kmeansBlackFixed;
  };

  struct PageSettingsPatch {
    std::optional<int> dpi;
    std::optional<int> dpiY;
    std::optional<ColorMode> colorMode;
    std::optional<BinarizationMethod> binarizationMethod;
    std::optional<int> thresholdAdjustment;
    std::optional<double> despeckleLevel;
    std::optional<DewarpingMode> dewarpingMode;
    std::optional<bool> fillOffcut;
    std::optional<bool> fillOutsidePageBox;
    std::optional<bool> fillMargins;
    std::optional<FillingColor> fillingColor;
    std::optional<bool> normalizeIlluminationBW;
    std::optional<bool> normalizeIlluminationColor;
    std::optional<bool> grayscaleOutput;
    std::optional<bool> dewarpingPostDeskew;
    std::optional<bool> dewarpingEvenOutLetterWidths;
    std::optional<double> depthPerception;
    std::optional<bool> blackOnWhite;
    std::optional<PictureShapePatch> pictureShape;
    std::optional<SplittingPatch> splitting;
    std::optional<PhotoAdjustmentsPatch> photoAdjustments;
    std::optional<WienerPatch> wiener;
    std::optional<SubtractBackgroundPatch> subtractBackground;
    std::optional<ChromaDenoisePatch> chromaDenoise;
    std::optional<KnnPatch> knn;
    std::optional<SharpenPatch> sharpen;
    std::optional<PosterizationPatch> posterization;
    std::optional<bool> savitzkyGolaySmoothing;
    std::optional<bool> morphologicalSmoothing;
    std::optional<double> methodCoef;
    std::optional<int> methodWindowSize;
    std::optional<int> lowerBound;
    std::optional<int> upperBound;
    std::optional<double> coloredDimming;
    std::optional<ColorSegmenterPatch> colorSegmenter;
  };

  /** Applies partial V1 output settings to \p pageId (used by --apply). */
  void applyPageSettings(const PageId& pageId, const PageSettingsPatch& patch);

  /** Applies a partial PictureShapePatch to \p target. */
  static void applyPictureShapePatch(const PictureShapePatch& patch, PictureShapeOptions& target);

  /** Applies a partial SplittingPatch to \p target. */
  static void applySplittingPatch(const SplittingPatch& patch, SplittingOptions& target);

  /** Applies a partial PhotoAdjustmentsPatch to \p target. */
  static void applyPhotoAdjustmentsPatch(const PhotoAdjustmentsPatch& patch, PhotoAdjustments& target);

  /** Applies BlackWhiteOptions fields from \p patch to \p cp (no-op if none set). */
  static void applyBlackWhitePatch(const PageSettingsPatch& patch, ColorParams& cp);

  /** Applies ColorCommonOptions fields from \p patch to \p cp (no-op if none set). */
  static void applyColorCommonPatch(const PageSettingsPatch& patch, ColorParams& cp);

  /** Formats a binarization method name (e.g. "otsu", "sauvola"). */
  static QString formatBinarizationMethodName(BinarizationMethod method);

  /** Parses a binarization method name (e.g. "otsu", "sauvola"); false if unknown. */
  static bool parseBinarizationMethodName(const QString& name, BinarizationMethod* out);

  /** Formats a filling color name ("background", "white", "black"). */
  static QString formatFillingColorName(FillingColor color);

  /** Parses a filling color name ("background", "white", "black"); false if unknown. */
  static bool parseFillingColorName(const QString& name, FillingColor* out);

  /** Formats a picture shape name ("off", "free", "rectangular"). */
  static QString formatPictureShapeName(PictureShape shape);

  /** Formats a splitting mode name ("bw", "color"). */
  static QString formatSplittingModeName(SplittingMode mode);

  /**
   * Detects the color mode of a page and sets it. The geometry comes from the steps before (see
   * GeometryCollector), so no image but the source is processed. Returns false if the source could
   * not be loaded.
   */
  bool detectColorMode(const PageInfo& pageInfo,
                       const GeometryCollector& geometry,
                       const ColorModeDetector::Options& options,
                       const TaskStatus& status,
                       ColorMode* detectedMode = nullptr);

  // For the options panel, which FilterUi builds from them.
  const std::shared_ptr<ProcessingOptions>& processingOptions() const { return m_processingOptions; }

  const std::shared_ptr<LastImageViewTab>& lastTab() const { return m_lastTab; }

 private:
  void writePageSettings(QDomDocument& doc, QDomElement& filterEl, const PageId& pageId, int numericId) const;

  std::shared_ptr<Settings> m_settings;
  std::shared_ptr<ProcessingOptions> m_processingOptions;
  // The tab the options panel shows; tasks prepare what it needs.
  std::shared_ptr<LastImageViewTab> m_lastTab;
};
}  // namespace output
#endif  // ifndef SCANTAILOR_OUTPUT_FILTER_H_
