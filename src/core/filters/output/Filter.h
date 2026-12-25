// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_FILTER_H_
#define SCANTAILOR_OUTPUT_FILTER_H_

#include <QCoreApplication>
#include <QImage>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include "ColorModeDetector.h"
#include "ColorParams.h"
#include "NonCopyable.h"
#include "OutputOptions.h"
#include "PageView.h"
#include "ProcessingOptions.h"
#include "SettingsFilter.h"

namespace output {
class Settings;
}

// Keep the output settings' dewarping dependencies private to the output library.
extern template class SettingsFilter<output::Settings>;

class Dpi;
class ImageTransformation;
class PageInfo;
class TaskStatus;
class ThumbnailPixmapCache;
class OutputFileNameGenerator;
class QPolygonF;
class QString;

namespace output {
class LastImageViewTab;
class OutputImageCache;
struct OutputGeometry;

class Filter : public SettingsFilter<Settings> {
  DECLARE_NON_COPYABLE(Filter)

  Q_DECLARE_TR_FUNCTIONS(output::Filter)
 public:
  Filter(std::shared_ptr<ProcessingOptions> processingOptions);

  QString getName() const override;

  QDomElement saveSettings(const ProjectIdWriter& writer, QDomDocument& doc) const override;

  void loadDefaultSettings(const PageInfo& pageInfo, const OutputOptions& defaults);

  /** Whether the page is set to the "Mixed" colour mode. Used by the PDF export. */
  bool isMixedMode(const PageId& pageId) const;

  enum class OutputCheckStatus { UP_TO_DATE, OUTDATED, UNVERIFIABLE };

  /**
   * Scales \p xform to the page's output DPI and checks whether the existing output files still
   * match the page settings, zones, processing params, and source file.
   */
  bool isOutputUpToDate(const PageId& pageId,
                        ImageTransformation& xform,
                        const QPolygonF& contentRectPhys,
                        const OutputFileNameGenerator& outFileNameGen,
                        Dpi* outputDpi = nullptr) const;

  /**
   * Like isOutputUpToDate(), but distinguishes missing OutputParams (UNVERIFIABLE) from
   * parameter/dependency mismatches (OUTDATED).
   */
  OutputCheckStatus checkOutputStatus(const PageId& pageId,
                                      ImageTransformation& xform,
                                      const QPolygonF& contentRectPhys,
                                      const OutputFileNameGenerator& outFileNameGen,
                                      QString* reason = nullptr,
                                      Dpi* outputDpi = nullptr) const;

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
    OutputOptions options;
    bool blackOnWhite = true;
  };

  /** Output settings of the page for --project-info. */
  PageSettingsSummary pageSettingsSummary(const PageId& pageId) const;

  struct PageSettingsPatch {
    std::vector<std::function<void(OutputOptions&)>> updates;
    std::optional<bool> blackOnWhite;
    bool setsColorMode = false;

    void applyTo(OutputOptions& options) const;
  };

  /** Applies partial V1 output settings to \p pageId (used by --apply). */
  void applyPageSettings(const PageId& pageId, const PageSettingsPatch& patch);

  /** Formats a binarization method name (e.g. "otsu", "sauvola"). */
  static QString formatBinarizationMethodName(BinarizationMethod method);

  /** Parses a binarization method name (e.g. "otsu", "sauvola"); false if unknown. */
  static bool parseBinarizationMethodName(const QString& name, BinarizationMethod* out);

  /**
   * Detects the color mode of a page and sets it. The geometry comes from the steps before (see
   * OutputGeometry), so no image but the source is processed. Returns false if the source could
   * not be loaded.
   */
  bool detectColorMode(const PageInfo& pageInfo,
                       const OutputGeometry& geometry,
                       const ColorModeDetector::Options& options,
                       const TaskStatus& status,
                       ColorMode* detectedMode = nullptr);

  // For the options panel, which FilterUi builds from them.
  const std::shared_ptr<ProcessingOptions>& processingOptions() const { return m_processingOptions; }

  const std::shared_ptr<LastImageViewTab>& lastTab() const { return m_lastTab; }

  const std::shared_ptr<OutputImageCache>& imageCache() const { return m_imageCache; }

 private:
  void writePageSettings(QDomDocument& doc, QDomElement& filterEl, const PageId& pageId, int numericId) const;

  std::shared_ptr<ProcessingOptions> m_processingOptions;
  // The tab the options panel shows; tasks prepare what it needs.
  std::shared_ptr<LastImageViewTab> m_lastTab;
  // Project-scoped RAM cache for interactive Output stage views.
  std::shared_ptr<OutputImageCache> m_imageCache;
};
}  // namespace output
#endif  // ifndef SCANTAILOR_OUTPUT_FILTER_H_
