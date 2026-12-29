// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ExportJob.h"

#include <QDir>
#include <QFileInfo>

#include "ImageFileInfo.h"
#include "OcrLanguages.h"
#include "ProcessingOptions.h"
#include "ProjectPages.h"

ExportPaths ExportPaths::fromBase(const QString& base) {
  ExportPaths paths;
  paths.pdf = base + QStringLiteral(".pdf");
  paths.txt = base + QStringLiteral(".txt");
  paths.hocr = base + QStringLiteral(".hocr");
  paths.altoDir = base + QStringLiteral("_alto");
  return paths;
}

QString ExportPaths::withoutFormatExtension(const QString& base) {
  for (const QLatin1String extension :
       {QLatin1String(".pdf"), QLatin1String(".txt"), QLatin1String(".hocr"), QLatin1String(".xml")}) {
    if (base.endsWith(extension, Qt::CaseInsensitive)) {
      return base.chopped(extension.size());
    }
  }
  return base;
}

QString ExportPaths::nameFromInput(const QString& typed) {
  return withoutFormatExtension(typed.trimmed());
}

ExportPaths ExportPaths::forPdfFile(const QString& pdfFile) {
  const QString extension = QStringLiteral(".pdf");
  ExportPaths paths
      = fromBase(pdfFile.endsWith(extension, Qt::CaseInsensitive) ? pdfFile.chopped(extension.size()) : pdfFile);
  paths.pdf = pdfFile;
  return paths;
}

QStringList ExportPaths::selectedFiles(const ProcessingOptions::Formats& formats) const {
  QStringList files;
  if (formats.pdf) {
    files.push_back(pdf);
  }
  if (formats.txt) {
    files.push_back(txt);
  }
  if (formats.hocr) {
    files.push_back(hocr);
  }
  return files;
}

QStringList ExportPaths::selectedOutputs(const ProcessingOptions::Formats& formats) const {
  QStringList outputs = selectedFiles(formats);
  if (formats.alto) {
    outputs.push_back(altoDir);
  }
  return outputs;
}

ExportPaths::ProjectCollision ExportPaths::checkProjectCollision(const ProcessingOptions::Formats& formats,
                                                                 const QString& projectFile,
                                                                 const ProjectPages* pages) const {
  const std::vector<ImageFileInfo> images
      = (pages != nullptr) ? pages->toImageFileInfo() : std::vector<ImageFileInfo>{};
  const auto replaces = [&](const QString& path, const bool asFolderOfTheFile) -> ProjectCollision {
    const QFileInfo target(path);
    const auto hits = [&](const QFileInfo& file) {
      const QFileInfo other = asFolderOfTheFile ? QFileInfo(file.absolutePath()) : file;
      return target.exists() && other.exists() && (target == other);
    };
    if (!projectFile.isEmpty() && hits(QFileInfo(projectFile))) {
      return {ProjectCollision::Kind::PROJECT_FILE, path};
    }
    for (const ImageFileInfo& file : images) {
      if (hits(file.fileInfo())) {
        return {ProjectCollision::Kind::PROJECT_IMAGE, path};
      }
    }
    return {};
  };

  const auto files = selectedFiles(formats);
  for (const QString& file : files) {
    if (const ProjectCollision collision = replaces(file, false); collision.exists()) {
      return collision;
    }
  }
  if (formats.alto) {
    if (const ProjectCollision collision = replaces(altoDir, false); collision.exists()) {
      return collision;
    }
    // The ALTO folder is replaced as a whole, with everything in it.
    if (const ProjectCollision collision = replaces(altoDir, true); collision.exists()) {
      return collision;
    }
  }
  return {};
}

QString ExportPaths::collisionMessage(const ProjectCollision& collision) {
  switch (collision.kind) {
    case ProjectCollision::Kind::NONE:
      return QString();
    case ProjectCollision::Kind::PROJECT_FILE:
      return ExportJob::tr("The export would replace the project file: %1")
          .arg(QDir::toNativeSeparators(collision.targetPath));
    case ProjectCollision::Kind::PROJECT_IMAGE:
      return ExportJob::tr("The export would replace an image of the project: %1")
          .arg(QDir::toNativeSeparators(collision.targetPath));
  }
  return QString();
}

ExportOptions ExportOptions::fromProject(const ProcessingOptions& options) {
  ExportOptions result;
  result.formats = options.formats;
  result.pdf = options.pdf;
  return result;
}

ExportOptions::OcrSetup ExportOptions::setUpOcr(const QStringList& languages, const int pageLayout, QString* error) {
  if (languages.isEmpty()) {
    return OcrSetup::NO_LANGUAGE;
  }
  QString dataDir = OcrLanguages::commonDir(languages);
  if (dataDir.isEmpty()) {
    dataDir = OcrLanguages::gatherInUserDir(languages, error);
    if (dataDir.isEmpty()) {
      return OcrSetup::NOT_GATHERED;
    }
  }
  ocr = true;
  ocrDataDir = dataDir;
  ocrLanguages = languages.join('+');
  ocrPageLayout = pageLayout;
  return OcrSetup::DONE;
}

QString ExportOptions::ocrNotGatheredMessage(const QString& detail, const QString& separator) {
  const QString base = ExportJob::tr(
      "The files of the selected languages are in different folders, and they could not be "
      "copied into one folder, which text recognition needs.");
  return detail.isEmpty() ? base : (base + separator + detail);
}
