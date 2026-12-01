// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "CliJsonHelpers.h"

#include <QCoreApplication>
#include <QDir>
#include <QJsonDocument>
#include <QTextStream>
#include <utility>

#include "Dpi.h"
#include "PageId.h"
#include "PageInfo.h"
#include "ProjectSession.h"

namespace cli_json {

QString nativePath(const QString& path) {
  return QDir::toNativeSeparators(path);
}

QString pageName(const PageId& page) {
  QString name = nativePath(page.imageId().filePath());
  if (page.imageId().isMultiPageFile()) {
    name
        = QCoreApplication::translate("CommandLineRun", "%1, page %2 of the file").arg(name).arg(page.imageId().page());
  }
  switch (page.subPage()) {
    case PageId::SINGLE_PAGE:
      break;
    case PageId::LEFT_PAGE:
      name = QCoreApplication::translate("CommandLineRun", "%1, left page").arg(name);
      break;
    case PageId::RIGHT_PAGE:
      name = QCoreApplication::translate("CommandLineRun", "%1, right page").arg(name);
      break;
  }
  return name;
}

QString colorModeName(const output::ColorMode mode) {
  switch (mode) {
    case output::BLACK_AND_WHITE:
      return QStringLiteral("black-and-white");
    case output::COLOR_GRAYSCALE:
      return QStringLiteral("color-grayscale");
    case output::MIXED:
      return QStringLiteral("mixed");
  }
  return QString();
}

QString autoManualModeName(const AutoManualMode mode) {
  switch (mode) {
    case MODE_AUTO:
      return QStringLiteral("auto");
    case MODE_MANUAL:
      return QStringLiteral("manual");
    case MODE_DISABLED:
      return QStringLiteral("disabled");
  }
  return QStringLiteral("auto");
}

QString pageLayoutTypeName(const page_split::PageLayout::Type type) {
  switch (type) {
    case page_split::PageLayout::SINGLE_PAGE_UNCUT:
      return QStringLiteral("single-uncut");
    case page_split::PageLayout::SINGLE_PAGE_CUT:
      return QStringLiteral("page-plus-offcut");
    case page_split::PageLayout::TWO_PAGES:
      return QStringLiteral("two-pages");
  }
  return QStringLiteral("single-uncut");
}

QString errorKindName(const StageSequence::PageFailure::Kind kind) {
  switch (kind) {
    case StageSequence::PageFailure::LOAD_FAILED:
      return QStringLiteral("LOAD_FAILED");
    case StageSequence::PageFailure::PROCESSING_FAILED:
      return QStringLiteral("PROCESSING_FAILED");
    case StageSequence::PageFailure::OUTPUT_TOO_LARGE:
      return QStringLiteral("OUTPUT_TOO_LARGE");
    case StageSequence::PageFailure::OUTPUT_NOT_WRITTEN:
      return QStringLiteral("OUTPUT_NOT_WRITTEN");
  }
  return QString();
}

QJsonObject dpiObject(const Dpi& dpi) {
  QJsonObject object;
  object["horizontal"] = dpi.horizontal();
  object["vertical"] = dpi.vertical();
  return object;
}

QJsonObject pageIdentity(const PageInfo& page) {
  QJsonObject object;
  object["file"] = nativePath(page.imageId().filePath());
  if (page.imageId().isMultiPageFile()) {
    object["page"] = page.imageId().page();
  }
  if (page.id().subPage() != PageId::SINGLE_PAGE) {
    object["subPage"] = page.id().subPage() == PageId::LEFT_PAGE ? QStringLiteral("left") : QStringLiteral("right");
  }
  return object;
}

QJsonObject basePageObject(const PageInfo& page,
                           const ProjectSession& session,
                           const QString& dpiSource,
                           const output::ColorMode colorMode) {
  QJsonObject object = pageIdentity(page);
  object["dpi"] = dpiObject(page.metadata().dpi());
  object["dpiSource"] = dpiSource;
  object["colorMode"] = colorModeName(colorMode);
  object["outputFile"] = nativePath(session.outFileNameGen.filePathFor(page.id()));
  return object;
}

QJsonArray nativePaths(const QStringList& paths) {
  QJsonArray array;
  for (const QString& path : paths) {
    array.append(nativePath(path));
  }
  return array;
}

void writeProgressLine(QTextStream& json, const QString& event, QJsonObject fields) {
  fields["schemaVersion"] = 1;
  fields["event"] = event;
  json << QJsonDocument(fields).toJson(QJsonDocument::Compact) << Qt::endl;
}

}  // namespace cli_json
