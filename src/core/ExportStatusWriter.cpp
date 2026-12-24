// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ExportStatusWriter.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>

#include "CliJsonHelpers.h"
#include "ExportStatus.h"
#include "PdfCompression.h"

namespace export_status {
namespace {

using cli_json::nativePath;
using cli_json::nativePaths;

QString kindName(const ExportPage::Kind kind) {
  switch (kind) {
    case ExportPage::MISSING:
      return QStringLiteral("missing");
    case ExportPage::BITONAL:
      return QStringLiteral("bitonal");
    case ExportPage::MRC:
      return QStringLiteral("mrc");
    case ExportPage::IMAGE:
      return QStringLiteral("image");
    case ExportPage::PALETTE:
      return QStringLiteral("palette");
  }
  return QStringLiteral("missing");
}

QString collisionKindName(const ExportPaths::ProjectCollision::Kind kind) {
  switch (kind) {
    case ExportPaths::ProjectCollision::Kind::NONE:
      return QStringLiteral("none");
    case ExportPaths::ProjectCollision::Kind::PROJECT_FILE:
      return QStringLiteral("project-file");
    case ExportPaths::ProjectCollision::Kind::PROJECT_IMAGE:
      return QStringLiteral("project-image");
  }
  return QStringLiteral("none");
}

QString readinessName(const ExportStatus::Readiness readiness) {
  switch (readiness) {
    case ExportStatus::Readiness::READY:
      return QStringLiteral("ready");
    case ExportStatus::Readiness::UNVERIFIED:
      return QStringLiteral("unverified");
    case ExportStatus::Readiness::BLOCKED:
      return QStringLiteral("blocked");
  }
  return QStringLiteral("blocked");
}

QString bucketName(const int part) {
  switch (part) {
    case 0:
      return QStringLiteral("color-grayscale");
    case 1:
      return QStringLiteral("palette");
    case 2:
      return QStringLiteral("bitonal");
    default:
      return QStringLiteral("other");
  }
}

QJsonObject serializeFormats(const ExportStatus& status) {
  QJsonObject obj;
  obj["pdf"] = status.formats.pdf;
  obj["txt"] = status.formats.txt;
  obj["hocr"] = status.formats.hocr;
  obj["alto"] = status.formats.alto;
  obj["textLayer"] = status.textLayer;
  return obj;
}

QJsonObject serializeSummary(const ExportStatus::Summary& summary) {
  QJsonObject obj;
  obj["selectedPages"] = summary.selectedPages;
  obj["upToDate"] = summary.upToDate;
  obj["missing"] = summary.missing;
  obj["outdated"] = summary.outdated;
  obj["unverifiable"] = summary.unverifiable;
  return obj;
}

QJsonObject serializeTargets(const ExportStatus::TargetStatus& targets) {
  QJsonObject obj;
  obj["exportFolder"] = nativePath(targets.exportFolder);
  obj["outputs"] = nativePaths(targets.outputs);
  obj["folderExists"] = targets.folderExists;
  obj["folderWritable"] = targets.folderWritable ? QJsonValue(*targets.folderWritable) : QJsonValue(QJsonValue::Null);
  obj["folderWritableState"] = targets.folderWritableState;

  QJsonArray existingArr;
  for (const ExportStatus::ExistingTarget& item : targets.existing) {
    QJsonObject entry;
    entry["path"] = nativePath(item.path);
    entry["isDir"] = item.isDir;
    if (item.fileCount) {
      entry["fileCount"] = *item.fileCount;
    }
    existingArr.append(entry);
  }
  obj["existing"] = existingArr;

  QJsonObject collisionObj;
  collisionObj["kind"] = collisionKindName(targets.projectCollision.kind);
  if (targets.projectCollision.exists()) {
    collisionObj["targetPath"] = nativePath(targets.projectCollision.targetPath);
  }
  obj["projectCollision"] = collisionObj;
  return obj;
}

QJsonObject serializePrerequisites(const ExportStatus& status) {
  QJsonObject obj;
  if (status.readiness == ExportStatus::Readiness::READY) {
    obj["readyForExportOnly"] = true;
  } else if (status.readiness == ExportStatus::Readiness::BLOCKED) {
    obj["readyForExportOnly"] = false;
  } else {
    obj["readyForExportOnly"] = QJsonValue(QJsonValue::Null);
  }
  obj["readiness"] = readinessName(status.readiness);
  obj["blockers"] = QJsonArray::fromStringList(status.blockers);
  obj["unverified"] = QJsonArray::fromStringList(status.unverified);

  QJsonObject ocrObj;
  ocrObj["required"] = status.ocr.required;
  ocrObj["languages"] = QJsonArray::fromStringList(status.ocr.languages);
  ocrObj["missing"] = QJsonArray::fromStringList(status.ocr.missing);
  ocrObj["commonDirFound"] = status.ocr.commonDirFound;
  ocrObj["wouldGatherFiles"] = status.ocr.wouldGatherFiles;
  obj["ocr"] = ocrObj;
  return obj;
}

QJsonObject serializeQualitySummary(const ExportQuality::QualitySummary& quality) {
  QJsonObject obj;
  obj["pages"] = quality.pages;
  obj["tiffLossyPages"] = quality.tiffLossyPages;
  obj["twiceLossyPages"] = quality.twiceLossyPages;
  obj["posterizedAsJpegPages"] = quality.posterizedAsJpegPages;

  QJsonObject tiffCounts;
  QJsonObject pdfCounts;
  for (int part = 0; part < 3; ++part) {
    const QString key = bucketName(part);
    QJsonObject methods;
    for (const auto& [compression, count] : quality.tiffCounts[part]) {
      methods[ExportPage::tiffCompressionName(compression)] = count;
    }
    tiffCounts[key] = methods;
    pdfCounts[key] = quality.pdfCounts[part];
  }
  obj["tiffCounts"] = tiffCounts;
  obj["pdfCounts"] = pdfCounts;
  return obj;
}

QJsonArray serializePages(const std::vector<ExportStatus::PageEntry>& pages) {
  QJsonArray arr;
  for (const ExportStatus::PageEntry& entry : pages) {
    QJsonObject obj = cli_json::pageIdentity(entry.pageInfo);
    obj["pageIndex"] = entry.pageIndex;
    obj["outputFile"] = nativePath(entry.exportPage.mainFile());
    obj["kind"] = kindName(entry.exportPage.kind());
    obj["status"] = statusName(entry.exportPage.status());
    if (!entry.exportPage.statusReason().isEmpty()) {
      obj["reason"] = entry.exportPage.statusReason();
    }
    obj["warnings"] = QJsonArray::fromStringList(entry.warnings);
    obj["notes"] = QJsonArray::fromStringList(entry.notes);
    obj["withoutSplitOutput"] = entry.exportPage.isWithoutSplitOutput();
    if (entry.exportPage.kind() != ExportPage::MISSING) {
      obj["pictureCompression"] = ExportPage::tiffCompressionName(entry.exportPage.pictureCompression());
      if (entry.exportPage.kind() == ExportPage::MRC) {
        obj["textCompression"] = ExportPage::tiffCompressionName(entry.exportPage.textCompression());
      }
    }
    arr.append(obj);
  }
  return arr;
}

}  // namespace

QString statusName(const ExportPage::Status status) {
  switch (status) {
    case ExportPage::Status::UP_TO_DATE:
      return QStringLiteral("up-to-date");
    case ExportPage::Status::MISSING:
      return QStringLiteral("missing");
    case ExportPage::Status::OUTDATED:
      return QStringLiteral("outdated");
    case ExportPage::Status::UNVERIFIABLE:
      return QStringLiteral("unverifiable");
  }
  return QStringLiteral("unverifiable");
}

QJsonObject toJson(const ExportStatus& status) {
  QJsonObject root;
  root["schemaVersion"] = 1;
  root["mode"] = QStringLiteral("export-status");
  root["projectFile"] = nativePath(status.projectFile);
  root["outputFolder"] = nativePath(status.outputFolder);
  root["exportBase"] = nativePath(status.targets.exportBase);
  root["formats"] = serializeFormats(status);
  root["summary"] = serializeSummary(status.summary);
  root["targets"] = serializeTargets(status.targets);
  root["prerequisites"] = serializePrerequisites(status);
  root["quality"] = serializeQualitySummary(status.qualitySummary);
  root["pages"] = serializePages(status.pages);
  return root;
}

void writeExportStatus(const ExportStatus& status, QTextStream& out) {
  out << QJsonDocument(toJson(status)).toJson(QJsonDocument::Indented);
}

}  // namespace export_status
