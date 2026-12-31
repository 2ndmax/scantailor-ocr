// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_STAGESEQUENCE_H_
#define SCANTAILOR_CORE_STAGESEQUENCE_H_

#include <QStringList>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <vector>

#include "AbstractFilter.h"
#include "BackgroundTask.h"
#include "Dpi.h"
#include "ExportPage.h"
#include "NonCopyable.h"
#include "PageId.h"
#include "PageInfo.h"
#include "PageView.h"
#include "ProcessingStep.h"
#include "filters/deskew/Filter.h"
#include "filters/fix_orientation/Filter.h"
#include "filters/output/Filter.h"
#include "filters/output/OutputGeometry.h"
#include "filters/page_layout/Filter.h"
#include "filters/page_split/Filter.h"
#include "filters/select_content/Filter.h"

class DefaultParams;
struct PageJob;
struct ProjectProfile;
class ProjectPages;
class ProjectReader;
class AbstractRelinker;
class OutputFileNameGenerator;
class ThumbnailDataBase;
class ThumbnailPixmapCache;

class StageSequence {
  DECLARE_NON_COPYABLE(StageSequence)

 public:
  /**
   * Tracks estimated working-set RAM for concurrent batch pages so large scans throttle
   * page-level concurrency automatically while ThreadBudget gives spare threads to active filters.
   */
  class BatchMemoryBudget {
   public:
    struct PageMemoryProfile {
      QSize sourceSize;
      Dpi sourceDpi;
      Dpi outputDpi;
      bool splitSubPage = false;
      bool outputPass = false;
      bool colorOrMixedOutput = true;
    };

    BatchMemoryBudget(uint64_t availableBytes, bool outputPass);

    static uint64_t estimatePageBytes(const PageMemoryProfile& profile);

    uint64_t budgetBytes() const { return m_budgetBytes; }

    uint64_t inFlightBytes() const { return m_inFlightBytes; }

    bool outputPass() const { return m_outputPass; }

    bool canAdmit(uint64_t nextPageBytes, int runningCount) const;

    void onStarted(uint64_t pageBytes);

    void onFinished(uint64_t pageBytes);

   private:
    uint64_t m_budgetBytes = 0;
    uint64_t m_inFlightBytes = 0;
    bool m_outputPass = false;
  };

  using FilterPtr = std::shared_ptr<AbstractFilter>;

  /**
   * A page that processAll() couldn't process, and why.
   */
  struct PageFailure {
    enum Kind {
      /** The image file couldn't be loaded. */
      LOAD_FAILED,
      /** The image was loaded, but processing it failed with an unexpected error. */
      PROCESSING_FAILED,
      /** The output page would exceed ImageSizeLimit with the current settings. */
      OUTPUT_TOO_LARGE,
      /** The output file couldn't be written. */
      OUTPUT_NOT_WRITTEN
    };

    PageId page;
    Kind kind = PROCESSING_FAILED;
    /** Why, as the step that failed reports it; empty for OUTPUT_NOT_WRITTEN. */
    QStringList reasons;
  };

  struct ProcessAllResult {
    /** The pages that failed, in the order they were processed. */
    std::vector<PageFailure> failures;
    /**
     * Whether the Output step ran through all pages. A page can still fail in it (e.g. its file
     * was removed in the meantime), so check failures as well.
     */
    bool output = false;
    /** Whether processing was cancelled; pages output before that keep their output files. */
    bool cancelled = false;
  };

  /**
   * The progress of one page in a pass of processAll(): the step the pages are processed up to, how
   * many of the pages of this pass are done, the page itself, and whether it succeeded, failed (with
   * the PageFailure) or was skipped.
   */
  struct PageProgress {
    int lastFilterIdx = 0;
    int done = 0;
    int total = 0;
    PageInfo page;
    enum Status { OK, FAILED, SKIPPED };
    Status status = OK;
    PageFailure failure;  // valid when status == FAILED
  };

  /**
   * Called by processAll() after each page with that page and its result. Returning false cancels
   * processing before the next page, so no output file is left half-written.
   */
  using ProgressCallback = std::function<bool(const PageProgress&)>;

  /**
   * Called by processAll() after the Margins pass, before the Output pass, when the run reaches
   * the Margins step. It can use the geometry of all pages without a second run; a caller may
   * change the settings of the pages here, so that the Output pass sees them. Returning false
   * cancels processing before the Output pass.
   */
  using AfterMarginsCallback = std::function<bool()>;

  StageSequence(const std::shared_ptr<ProjectPages>& pages);

  virtual ~StageSequence() = default;

  void performRelinking(const AbstractRelinker& relinker);

  /**
   * Sets up a new project: its settings and start values are taken from \p startValues.
   */
  void startNewProject(const ProjectProfile& startValues);

  /**
   * Loads the settings, start values and page parameters of a saved project.
   * What an older project lacks is taken from \p fallback.
   */
  void loadProject(const ProjectReader& reader, const ProjectProfile& fallback);

  /**
   * Gives each step the start values for \p page if it has no parameters of its own yet.
   */
  void loadDefaultSettings(const PageInfo& page) const;

  /**
   * Passes each image's stored rotation to Split Pages so it can update page splitting if needed.
   */
  void propagateOrientations() const;

  /**
   * Builds the parameter bundle for running \p page up to \p lastFilterIdx.
   */
  PageJob buildPageJob(const PageInfo& page,
                       int lastFilterIdx,
                       const std::shared_ptr<ThumbnailPixmapCache>& thumbnailCache,
                       const OutputFileNameGenerator& outFileNameGen,
                       const std::shared_ptr<ProjectPages>& pages,
                       bool batch,
                       bool debug) const;

  /**
   * The task that loads \p page and processes it up to the step \p lastFilterIdx.
   */
  BackgroundTaskPtr createTask(const PageInfo& page,
                               int lastFilterIdx,
                               const std::shared_ptr<ThumbnailPixmapCache>& thumbnailCache,
                               const OutputFileNameGenerator& outFileNameGen,
                               const std::shared_ptr<ProjectPages>& pages,
                               bool batch,
                               bool debug) const;

  /**
   * Processes all pages through the steps of the chain up to \p lastFilterIdx in this thread, as
   * batch processing in the app does step by step. Which images have two pages is only known after
   * the step that splits them, so the images are processed up to that step first. The pages get
   * the same size, which is only known once the content of all pages is, so all pages go through
   * the Margins step before any is output. The pages are those the steps were created with.
   *
   * \p lastFilterIdx is one of the filters of the chain (fix orientation, split pages, deskew,
   * select content, Margins, Output): the Output step runs for the output filter, none of it for
   * an earlier bound.
   *
   * An image that fails to load or to process is left out of the later passes, and no page is
   * output, even if the sizes of all pages are known from an earlier run. The steps before the
   * output still store their results and update the thumbnails, also when no page is output.
   * Running out of memory ends processing with a PROCESSING_FAILED entry for that page.
   *
   * \param thumbnailCache Where the thumbnails are updated; may be null if none are needed.
   * \param outFileNameGen Where the output goes.
   * \param lastFilterIdx The step of the chain the run ends with, see above.
   * \param progress Optional; see ProgressCallback.
   * \param afterMargins Optional; see AfterMarginsCallback. It is called even without an Output
   * pass, as long as the run reaches the Margins step.
   */
  ProcessAllResult processAll(const std::shared_ptr<ThumbnailPixmapCache>& thumbnailCache,
                              const OutputFileNameGenerator& outFileNameGen,
                              int lastFilterIdx,
                              const ProgressCallback& progress = {},
                              const AfterMarginsCallback& afterMargins = {},
                              const std::set<PageId>* selectedPages = nullptr,
                              int firstFilterIdx = 0) const;

  std::unique_ptr<ThumbnailDataBase> cachedThumbnail(const PageInfo& page,
                                                     int lastFilterIdx,
                                                     const OutputFileNameGenerator& outFileNameGen) const;

  std::optional<output::OutputGeometry> cachedOutputGeometry(const PageInfo& page) const;

  bool isOutputUpToDate(const PageInfo& page, const OutputFileNameGenerator& outFileNameGen) const;

  /**
   * Like isOutputUpToDate(), but does not mutate ProjectPages in memory and distinguishes
   * missing intermediate/output parameters (UNVERIFIABLE) from changed parameters (OUTDATED).
   */
  ExportPage::Status outputStatus(const PageInfo& page,
                                  const OutputFileNameGenerator& outFileNameGen,
                                  QString* reason = nullptr) const;

  void propagateContentBoxes() const;

  /**
   * The output files of the pages for the export, in the order of the project.
   * They are already analyzed (see ExportPage::analyze()), so they can be exported as they are,
   * and pages whose output no longer matches their settings are marked (ExportPage::isOutdated()).
   */
  std::vector<ExportPage> pdfExportPages(const ProjectPages& pages,
                                         const OutputFileNameGenerator& outFileNameGen) const;

  /**
   * The settings of the project that apply to all its pages, shared with the steps that use them.
   * Changes apply to the tasks created afterwards.
   */
  const std::shared_ptr<ProcessingOptions>& processingOptions() const { return m_processingOptions; }

  /**
   * The start values of the project: a copy of the default parameters, which pages without
   * parameters of their own start with. Its processing options aren't used; those of the project
   * are processingOptions().
   */
  const std::shared_ptr<DefaultParams>& defaultParams() const { return m_defaultParams; }

  // Keep the concrete types here so the GUI can select the right factory at compile time.
  template <typename Visitor>
  void forEachFilter(Visitor visit) const {
    visit(processing::FIX_ORIENTATION, m_fixOrientationFilter);
    visit(processing::SPLIT_PAGES, m_pageSplitFilter);
    visit(processing::DESKEW, m_deskewFilter);
    visit(processing::SELECT_CONTENT, m_selectContentFilter);
    visit(processing::MARGINS, m_pageLayoutFilter);
    visit(processing::OUTPUT, m_outputFilter);
  }

  const std::vector<FilterPtr>& filters() const { return m_filters; }

  int count() const { return static_cast<int>(m_filters.size()); }

  const FilterPtr& filterAt(int idx) const { return m_filters[idx]; }

  int findFilter(const FilterPtr& filter) const;

  const std::shared_ptr<fix_orientation::Filter>& fixOrientationFilter() const { return m_fixOrientationFilter; }

  const std::shared_ptr<page_split::Filter>& pageSplitFilter() const { return m_pageSplitFilter; }

  const std::shared_ptr<deskew::Filter>& deskewFilter() const { return m_deskewFilter; }

  const std::shared_ptr<select_content::Filter>& selectContentFilter() const { return m_selectContentFilter; }

  const std::shared_ptr<page_layout::Filter>& pageLayoutFilter() const { return m_pageLayoutFilter; }

  const std::shared_ptr<output::Filter>& outputFilter() const { return m_outputFilter; }

  static constexpr int fixOrientationFilterIdx() { return processing::FIX_ORIENTATION; }

  static constexpr int pageSplitFilterIdx() { return processing::SPLIT_PAGES; }

  static constexpr int deskewFilterIdx() { return processing::DESKEW; }

  static constexpr int selectContentFilterIdx() { return processing::SELECT_CONTENT; }

  static constexpr int pageLayoutFilterIdx() { return processing::MARGINS; }

  static constexpr int outputFilterIdx() { return processing::OUTPUT; }

 private:
  /**
   * Processes the pages of \p view up to \p lastFilterIdx, several at once, and adds their failures to
   * \p result in the order of the pages. Returns false if it stopped early: cancelled or out of memory.
   * An exception of a page task is thrown again here, after the other running pages are done.
   */
  bool processPass(PageView view,
                   int lastFilterIdx,
                   const std::shared_ptr<ThumbnailPixmapCache>& thumbnailCache,
                   const OutputFileNameGenerator& outFileNameGen,
                   std::set<ImageId>& failedImages,
                   ProcessAllResult& result,
                   const ProgressCallback& progress,
                   const std::set<PageId>* selectedPages = nullptr) const;

  /**
   * Runs Split Pages and the following pre-output steps (up to \p marginsLast) in a single
   * image-grouped pass so each source image is decoded once, then replays the Margins progress
   * callbacks in canonical PAGE_VIEW order.
   */
  bool processSplitAndMarginsPass(int marginsLast,
                                  const std::shared_ptr<ThumbnailPixmapCache>& thumbnailCache,
                                  const OutputFileNameGenerator& outFileNameGen,
                                  std::set<ImageId>& failedImages,
                                  ProcessAllResult& result,
                                  const ProgressCallback& progress,
                                  const std::set<PageId>* selectedPages) const;

  std::shared_ptr<ProjectPages> m_pages;
  // Before the filters, which get it when they are created.
  std::shared_ptr<ProcessingOptions> m_processingOptions;
  std::shared_ptr<DefaultParams> m_defaultParams;
  std::shared_ptr<fix_orientation::Filter> m_fixOrientationFilter;
  std::shared_ptr<page_split::Filter> m_pageSplitFilter;
  std::shared_ptr<deskew::Filter> m_deskewFilter;
  std::shared_ptr<select_content::Filter> m_selectContentFilter;
  std::shared_ptr<page_layout::Filter> m_pageLayoutFilter;
  std::shared_ptr<output::Filter> m_outputFilter;
  std::vector<FilterPtr> m_filters;
};


#endif  // ifndef SCANTAILOR_CORE_STAGESEQUENCE_H_
