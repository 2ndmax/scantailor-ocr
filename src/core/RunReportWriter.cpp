// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "RunReportWriter.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTextStream>
#include <cmath>
#include <map>

#include "AtomicFilePublish.h"
#include "CliJsonHelpers.h"
#include "ExportStatusWriter.h"
#include "PageSequence.h"
#include "PageSpec.h"
#include "PageView.h"
#include "ProjectPages.h"
#include "ProjectSession.h"
#include "filters/deskew/Params.h"
#include "filters/deskew/Settings.h"
#include "filters/fix_orientation/Settings.h"
#include "filters/page_layout/Params.h"
#include "filters/page_layout/Settings.h"
#include "filters/page_split/Params.h"
#include "filters/page_split/Settings.h"
#include "filters/select_content/Params.h"
#include "filters/select_content/Settings.h"

namespace run_report {
namespace {

/** The key of a page in the report: the file, the page of the file and the half of a split page. */
QString pageKey(const PageId& page) {
  return page.imageId().filePath() + QLatin1Char('#') + QString::number(page.imageId().page()) + QLatin1Char('#')
         + QString::number(static_cast<int>(page.subPage()));
}

QJsonObject thresholdObject(const CommandLineRun::Options::DeviationThreshold& t) {
  QJsonObject obj;
  obj["coef"] = t.coef;
  obj["threshold"] = t.threshold;
  return obj;
}

void appendSplitMetric(const StageSequence& stages, const ImageId& imageId, QJsonObject& metrics) {
  const page_split::Settings::Record splitRecord = stages.pageSplitFilter()->settings()->getPageRecord(imageId);
  const page_split::Params* splitParams = splitRecord.params();
  if (!splitParams) {
    return;
  }
  QJsonObject splitObj;
  splitObj["layoutType"] = cli_json::pageLayoutTypeName(splitParams->pageLayout().type());
  splitObj["mode"] = cli_json::autoManualModeName(splitParams->splitLineMode());
  metrics["split"] = splitObj;
}

bool appendDeskewMetric(const StageSequence& stages,
                        const PageId& pageId,
                        const CommandLineRun::Options::DeviationThreshold& threshold,
                        QJsonObject& metrics) {
  const auto deskewSettings = stages.deskewFilter()->settings();
  const std::unique_ptr<deskew::Params> deskewParams = deskewSettings->getPageParams(pageId);
  if (!deskewParams) {
    return false;
  }
  const bool deviant = deskewSettings->deviationProvider().isDeviant(pageId, threshold.coef, threshold.threshold);
  QJsonObject deskewObj;
  deskewObj["angleDeg"] = deskew::degreesToSpinBox(deskewParams->deskewAngle());
  deskewObj["obliqueDeg"] = deskewParams->obliqueAngle();
  deskewObj["mode"] = cli_json::autoManualModeName(deskewParams->mode());
  deskewObj["deviant"] = deviant;
  metrics["deskew"] = deskewObj;
  return deviant;
}

bool contentTouchesPageEdge(const QRectF& contentRect, const QRectF& pageRect) {
  if (contentRect.isEmpty() || pageRect.isEmpty()) {
    return false;
  }
  constexpr double edgeTolPx = 2.0;
  return (std::abs(contentRect.left() - pageRect.left()) <= edgeTolPx)
         || (std::abs(contentRect.top() - pageRect.top()) <= edgeTolPx)
         || (std::abs(pageRect.right() - contentRect.right()) <= edgeTolPx)
         || (std::abs(pageRect.bottom() - contentRect.bottom()) <= edgeTolPx);
}

bool appendSelectContentMetric(const StageSequence& stages,
                               const PageId& pageId,
                               const CommandLineRun::Options::DeviationThreshold& threshold,
                               QJsonObject& metrics) {
  const auto contentSettings = stages.selectContentFilter()->settings();
  const std::unique_ptr<select_content::Params> contentParams = contentSettings->getPageParams(pageId);
  if (!contentParams) {
    return false;
  }
  const QRectF contentRect = contentParams->contentRect();
  const bool empty = contentRect.isEmpty();
  const bool touchesEdge = contentTouchesPageEdge(contentRect, contentParams->pageRect());
  const bool deviant = contentSettings->deviationProvider().isDeviant(pageId, threshold.coef, threshold.threshold);

  QJsonObject contentObj;
  contentObj["empty"] = empty;
  contentObj["mode"] = cli_json::autoManualModeName(contentParams->contentDetectionMode());
  if (!empty) {
    contentObj["widthMM"] = contentParams->contentSizeMM().width();
    contentObj["heightMM"] = contentParams->contentSizeMM().height();
  }
  contentObj["touchesPageEdge"] = touchesEdge;
  contentObj["deviant"] = deviant;
  metrics["selectContent"] = contentObj;
  return deviant || empty || touchesEdge;
}

bool appendMarginsMetric(const StageSequence& stages,
                         const PageId& pageId,
                         const CommandLineRun::Options::DeviationThreshold& threshold,
                         QJsonObject& metrics) {
  const auto layoutSettings = stages.pageLayoutFilter()->settings();
  const std::unique_ptr<page_layout::Params> layoutParams = layoutSettings->getPageParams(pageId);
  if (!layoutParams) {
    return false;
  }
  const bool deviant = layoutSettings->deviationProvider().isDeviant(pageId, threshold.coef, threshold.threshold);
  QJsonObject marginsObj;
  marginsObj["autoMargins"] = layoutParams->isAutoMarginsEnabled();
  marginsObj["deviant"] = deviant;
  metrics["margins"] = marginsObj;
  return deviant;
}

bool appendDewarpingMetric(const StageSequence& stages,
                           const PageId& pageId,
                           const CommandLineRun::Options& options,
                           QJsonObject& metrics) {
  const output::Filter::DewarpingSummary dewarp = stages.outputFilter()->dewarpingSummary(pageId);
  if ((options.lastStep < CommandLineRun::Options::OUTPUT) && !stages.outputFilter()->hasOutputParams(pageId)
      && dewarp.isOff) {
    return false;
  }
  QJsonObject dewarpObj;
  dewarpObj["mode"] = dewarp.mode;
  dewarpObj["modelValid"] = dewarp.modelValid;
  dewarpObj["noModelFound"] = dewarp.noModelFound;
  metrics["dewarping"] = dewarpObj;
  return !dewarp.isOff && dewarp.noModelFound;
}

QString rotationDetectionName(const fix_orientation::OrientationDetection::PageResult::Status status) {
  switch (status) {
    case fix_orientation::OrientationDetection::PageResult::DETECTED:
      return QStringLiteral("detected");
    case fix_orientation::OrientationDetection::PageResult::BOOK_RULE:
      return QStringLiteral("book-rule");
    case fix_orientation::OrientationDetection::PageResult::UNDECIDED:
      return QStringLiteral("undecided");
    case fix_orientation::OrientationDetection::PageResult::FAILED:
      return QStringLiteral("failed");
  }
  return QStringLiteral("failed");
}

struct ReportLookups {
  std::map<QString, const StageSequence::PageFailure*> failuresByPage;
  std::map<QString, output::ColorMode> detectedColorModes;
  std::map<ImageId, fix_orientation::OrientationDetection::PageResult> detectedOrientations;
};

ReportLookups buildReportLookups(const ReportData& data) {
  ReportLookups lookups;
  for (const StageSequence::PageFailure& failure : data.pageFailures) {
    lookups.failuresByPage.emplace(pageKey(failure.page), &failure);
  }
  for (const auto& entry : data.detectedPages) {
    lookups.detectedColorModes.emplace(pageKey(entry.first), entry.second);
  }
  for (const auto& entry : data.detectedOrientations) {
    lookups.detectedOrientations.emplace(entry.first, entry.second);
  }
  return lookups;
}

void appendPageStatus(const PageId& pageId,
                      const ReportData& data,
                      const ReportLookups& lookups,
                      QJsonObject& pageObject) {
  const auto failure = lookups.failuresByPage.find(pageKey(pageId));
  if (failure != lookups.failuresByPage.end()) {
    pageObject["status"] = QStringLiteral("failed");
    pageObject["errorKind"] = cli_json::errorKindName(failure->second->kind);
    pageObject["reasons"] = QJsonArray::fromStringList(failure->second->reasons);
  } else if (!page_spec::isPageInSelection(pageId, data.selectedPages)) {
    pageObject["status"] = QStringLiteral("skipped");
  } else {
    pageObject["status"] = QStringLiteral("ok");
  }
}

QJsonObject buildReportPageObject(const PageInfo& page,
                                  const ReportData& data,
                                  const ReportLookups& lookups,
                                  const EffectiveDeviationThresholds& thresholds) {
  const QFileInfo file(page.imageId().filePath());
  QString dpiSource = QStringLiteral("file");
  if (data.applyDpiImages.count(page.imageId()) != 0) {
    dpiSource = QStringLiteral("apply");
  } else if (data.options.dpi || data.fixedFiles.contains(file.absoluteFilePath())) {
    dpiSource = QStringLiteral("command-line");
  }
  // Without detection, the page keeps the mode it has in the project. The flag says which of the
  // two the report shows.
  const auto detectedPage = lookups.detectedColorModes.find(pageKey(page.id()));
  const bool colorModeDetected = detectedPage != lookups.detectedColorModes.end();
  const output::ColorMode mode
      = colorModeDetected ? detectedPage->second : data.session.stages->outputFilter()->colorMode(page.id());

  QJsonObject pageObject = cli_json::basePageObject(page, data.session, dpiSource, mode);
  pageObject["colorModeDetected"] = colorModeDetected;
  pageObject["rotation"]
      = data.session.stages->fixOrientationFilter()->settings()->getRotationFor(page.imageId()).toDegrees();
  if (!data.options.orientationDetect.isEmpty()) {
    const auto orientationIt = lookups.detectedOrientations.find(page.imageId());
    if (orientationIt != lookups.detectedOrientations.end()) {
      pageObject["rotationDetection"] = rotationDetectionName(orientationIt->second.status);
    }
  }
  appendPageStatus(page.id(), data, lookups, pageObject);
  if (data.exportOnly != nullptr) {
    const auto stIt = data.exportOnly->pageStatuses.find(page.id());
    if (stIt != data.exportOnly->pageStatuses.end()) {
      pageObject["outputStatus"] = export_status::statusName(stIt->second);
    }
    const auto reasonIt = data.exportOnly->pageStatusReasons.find(page.id());
    if (reasonIt != data.exportOnly->pageStatusReasons.end() && !reasonIt->second.isEmpty()) {
      pageObject["outputStatusReason"] = reasonIt->second;
    }
  }
  pageObject["metrics"] = buildPageMetrics(page, data.session, data.options, thresholds);
  return pageObject;
}

QJsonArray buildReportPagesArray(const ReportData& data,
                                 const ReportLookups& lookups,
                                 const EffectiveDeviationThresholds& thresholds) {
  QJsonArray pages;
  for (const PageInfo& page : data.session.pages->toPageSequence(PAGE_VIEW)) {
    pages.append(buildReportPageObject(page, data, lookups, thresholds));
  }
  return pages;
}

QJsonObject buildReportRunObject(const ReportData& data, const EffectiveDeviationThresholds& thresholds) {
  QJsonObject run;
  if (data.exportOnly != nullptr) {
    run["mode"] = QStringLiteral("export-only");
  } else {
    run["mode"] = data.options.inputFolder.isEmpty() ? QStringLiteral("project") : QStringLiteral("folder");
  }
  run["projectFile"] = cli_json::nativePath(data.projectFile);
  run["profile"] = data.usedProfile;
  run["lastStep"] = CommandLineRun::Options::stepName(data.options.lastStep);
  run["exitCode"] = static_cast<int>(data.exitCode);
  run["canceled"] = data.cancelled;
  run["saved"] = data.options.saveProject;
  if (data.exportOnly != nullptr) {
    const ExportOnlyMeta& meta = *data.exportOnly;
    run["allowOutdated"] = meta.allowOutdated;
    run["overwrite"] = meta.overwrite;
    run["sourcesChangedDuringExport"] = meta.sourcesChangedDuringExport;
    QJsonObject statusObj;
    statusObj["selectedPages"] = meta.summary.selectedPages;
    statusObj["upToDate"] = meta.summary.upToDate;
    statusObj["missing"] = meta.summary.missing;
    statusObj["outdated"] = meta.summary.outdated;
    statusObj["unverifiable"] = meta.summary.unverifiable;
    run["exportStatus"] = statusObj;
    const bool exported = (data.exitCode == CommandLineRun::SUCCESS);
    run["exportedOutdatedPages"] = exported ? meta.summary.outdated : 0;
    run["exportedUnverifiablePages"] = exported ? meta.summary.unverifiable : 0;
  }
  if (data.aggregateSizeChanged) {
    run["aggregateSizeChanged"] = true;
  }
  if (!data.defaultsShadowedPages.empty()) {
    QJsonArray shadowed;
    for (const PageInfo& page : data.session.pages->toPageSequence(PAGE_VIEW)) {
      if (data.defaultsShadowedPages.count(page.id()) != 0) {
        shadowed.append(cli_json::pageIdentity(page));
      }
    }
    run["defaultsShadowedPages"] = shadowed;
  }
  QJsonObject thresholdsObj;
  thresholdsObj["deskew"] = thresholdObject(thresholds.deskew);
  thresholdsObj["selectContent"] = thresholdObject(thresholds.content);
  thresholdsObj["margins"] = thresholdObject(thresholds.margins);
  run["deviationThresholds"] = thresholdsObj;
  return run;
}

}  // namespace

EffectiveDeviationThresholds resolveDeviationThresholds(const CommandLineRun::Options& options) {
  // Fixed deterministic defaults (matching ApplicationSettings defaults) so CLI reports are
  // independent of local GUI user preferences.
  constexpr CommandLineRun::Options::DeviationThreshold kDefaultDeskew{1.5, 1.0};
  constexpr CommandLineRun::Options::DeviationThreshold kDefaultSelectContent{0.35, 1.0};
  constexpr CommandLineRun::Options::DeviationThreshold kDefaultMargins{0.35, 1.0};

  EffectiveDeviationThresholds t;
  t.deskew = options.deskewDeviation.value_or(kDefaultDeskew);
  t.content = options.contentDeviation.value_or(kDefaultSelectContent);
  t.margins = options.marginsDeviation.value_or(kDefaultMargins);
  return t;
}

QJsonObject buildPageMetrics(const PageInfo& page,
                             const ProjectSession& session,
                             const CommandLineRun::Options& options,
                             const EffectiveDeviationThresholds& thresholds) {
  QJsonObject metrics;
  const StageSequence& stages = *session.stages;
  appendSplitMetric(stages, page.imageId(), metrics);

  bool anyDeviant = false;
  if (appendDeskewMetric(stages, page.id(), thresholds.deskew, metrics)) {
    anyDeviant = true;
  }
  if (appendSelectContentMetric(stages, page.id(), thresholds.content, metrics)) {
    anyDeviant = true;
  }
  if (appendMarginsMetric(stages, page.id(), thresholds.margins, metrics)) {
    anyDeviant = true;
  }
  if (appendDewarpingMetric(stages, page.id(), options, metrics)) {
    anyDeviant = true;
  }
  metrics["deviant"] = anyDeviant;
  return metrics;
}

bool writeReportFile(const QString& reportFile, const ReportData& data, QTextStream& err, const bool allowOverwrite) {
  const ReportLookups lookups = buildReportLookups(data);
  const EffectiveDeviationThresholds deviationThresholds = resolveDeviationThresholds(data.options);

  QJsonObject report;
  report["schemaVersion"] = 1;
  report["run"] = buildReportRunObject(data, deviationThresholds);
  report["pages"] = buildReportPagesArray(data, lookups, deviationThresholds);
  report["exports"] = QJsonArray::fromStringList(data.exportedFiles);
  report["passedOver"] = cli_json::nativePaths(data.passedOver);

  atomic_publish::StagedFile file(reportFile, allowOverwrite);
  const QByteArray payload = QJsonDocument(report).toJson(QJsonDocument::Indented);
  if (!file.open() || (file.device()->write(payload) != payload.size())) {
    file.cancel();
    err << QCoreApplication::translate("CommandLineRun", "The report file could not be written: %1")
               .arg(cli_json::nativePath(reportFile))
        << Qt::endl;
    return false;
  }
  QString commitError;
  atomic_publish::PublishStatus status = atomic_publish::PublishStatus::OK;
  if (!file.commit(&commitError, &status)) {
    if (status == atomic_publish::PublishStatus::ALREADY_EXISTS) {
      err << QCoreApplication::translate("CommandLineRun", "The report file already exists: %1")
                 .arg(cli_json::nativePath(reportFile))
          << Qt::endl;
    } else if ((status == atomic_publish::PublishStatus::UNSUPPORTED) && !commitError.isEmpty()) {
      err << commitError << Qt::endl;
    } else {
      err << QCoreApplication::translate("CommandLineRun", "The report file could not be written: %1")
                 .arg(cli_json::nativePath(reportFile))
          << Qt::endl;
    }
    return false;
  }
  return true;
}

}  // namespace run_report
