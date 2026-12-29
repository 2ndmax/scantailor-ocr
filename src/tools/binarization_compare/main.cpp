// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

// Developer tool: binarizes sample pages with our methods and with those of ScanTailor
// Experimental, and writes a web page to compare the results side by side.
//
// Usage: binarization_compare [--colors] <output folder> <image file or folder>...
// With --colors, colored text is compared instead: our color segmentation and posterization
// against K-means color reduction (an idea from ScanTailor Experimental).
// Pages already in the output folder are only computed again when the image file changed,
// so more sample pages can be added later.

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <exception>
#include <iostream>
#include <utility>

#include "ColorMethods.h"
#include "GrayImage.h"
#include "ImageLoader.h"
#include "ImageSizeLimit.h"
#include "Methods.h"
#include "Viewer.h"
#include "tools/ToolImageDpi.h"

using namespace binarization_compare;

namespace {
const QStringList kImageSuffixes = {"tif", "tiff", "png", "jpg", "jpeg", "jp2", "bmp"};
// Set by --colors.
bool gColors = false;

// A hash of this program file: it changes with every rebuild, so that a change in the code of a
// method also computes all pages again, not only a change of its id or parameters.
QString programStamp() {
  static const QString stamp = [] {
    QFile program(QCoreApplication::applicationFilePath());
    QCryptographicHash hash(QCryptographicHash::Md5);
    if (program.open(QIODevice::ReadOnly)) {
      hash.addData(&program);
    }
    return QString::fromLatin1(hash.result().toHex());
  }();
  return stamp;
}

// Changes whenever the compared methods change, so that all pages are computed again.
QString methodsStamp() {
  QStringList parts;
  parts << programStamp();
  if (gColors) {
    parts << "colors";
    for (const ColorMethod& method : colorMethods()) {
      parts << method.id << method.parameters;
    }
  } else {
    for (const Method& method : methods()) {
      parts << method.id << method.parameters;
    }
  }
  return QString::fromLatin1(QCryptographicHash::hash(parts.join('|').toUtf8(), QCryptographicHash::Md5).toHex());
}

QString pageId(const QFileInfo& file) {
  QString id = file.completeBaseName();
  static const QRegularExpression unsafeChars("[^A-Za-z0-9_.-]+");
  id.replace(unsafeChars, "_");
  // Long names (copies of copies) are shortened. A hash of the full path keeps them apart, and
  // also files of the same name from different folders.
  const QString hash = QString::fromLatin1(
      QCryptographicHash::hash(file.absoluteFilePath().toUtf8(), QCryptographicHash::Md5).toHex().left(6));
  return id.left(40) + "_" + hash;
}

bool collect(const QString& path, QList<QFileInfo>& files) {
  const QFileInfo info(path);
  if (info.isDir()) {
    const auto entries = QDir(path).entryInfoList(QDir::Files, QDir::Name);
    for (const QFileInfo& entry : entries) {
      if (kImageSuffixes.contains(entry.suffix().toLower())) {
        files << entry;
      }
    }
    return true;
  }
  if (info.isFile()) {
    files << info;
    return true;
  }
  std::cerr << "Not found: " << qPrintable(path) << std::endl;
  return false;
}

bool processPage(const QFileInfo& file, const QDir& outDir) {
  const QString id = pageId(file);
  const QString stamp
      = QString("%1|%2|%3").arg(file.size()).arg(file.lastModified().toMSecsSinceEpoch()).arg(methodsStamp());
  QDir pageDir(outDir.filePath(id));
  {
    QFile infoFile(pageDir.filePath("info.json"));
    if (infoFile.open(QIODevice::ReadOnly)
        && QJsonDocument::fromJson(infoFile.readAll()).object().value("stamp").toString() == stamp) {
      std::cout << "unchanged: " << qPrintable(file.fileName()) << std::endl;
      return true;
    }
  }

  std::cout << "page: " << qPrintable(file.fileName()) << std::endl;
  const QImage image = ImageLoader::load(file.filePath());
  if (image.isNull()) {
    std::cerr << "  could not be loaded" << std::endl;
    return false;
  }
  if (!outDir.mkpath(id)) {
    std::cerr << "  could not create " << qPrintable(QDir::toNativeSeparators(pageDir.path())) << std::endl;
    return false;
  }
  // Without info.json the page is computed again next time and the viewer leaves it out, until
  // all its images are saved.
  QFile::remove(pageDir.filePath("info.json"));
  bool saved = true;
  const imageproc::GrayImage gray(image);
  const QImage shown
      = gColors ? ((image.format() == QImage::Format_RGB32) ? image : image.convertToFormat(QImage::Format_RGB32))
                : gray.toQImage();
  saved &= shown.save(pageDir.filePath("original.jpg"), "JPG", 90);
  saved &= shown.scaledToWidth(600, Qt::SmoothTransformation).save(pageDir.filePath("overview.jpg"), "JPG", 85);

  QJsonArray results;
  if (gColors) {
    const QImage text = textOf(gray);
    for (const ColorMethod& method : colorMethods()) {
      QElapsedTimer timer;
      timer.start();
      const QImage result = method.run(shown, text);
      const qint64 ms = timer.elapsed();
      const QString fileName = method.id + ".png";
      saved &= result.save(pageDir.filePath(fileName), "PNG");
      std::cout << "  " << qPrintable(method.label) << ": " << ms << " ms" << std::endl;
      results.append(QJsonObject{{"id", method.id},
                                 {"label", method.label},
                                 {"group", method.group},
                                 {"parameters", method.parameters},
                                 {"ms", ms},
                                 {"file", fileName}});
    }
  }
  for (const Method& method : gColors ? std::vector<Method>() : methods()) {
    QElapsedTimer timer;
    timer.start();
    const QImage result = method.run(gray);
    const qint64 ms = timer.elapsed();
    const QString fileName = method.id + ((method.group == "filter") ? ".jpg" : ".png");
    saved &= result.save(pageDir.filePath(fileName), (method.group == "filter") ? "JPG" : "PNG",
                         (method.group == "filter") ? 90 : -1);
    std::cout << "  " << qPrintable(method.label) << ": " << ms << " ms" << std::endl;
    results.append(QJsonObject{{"id", method.id},
                               {"label", method.label},
                               {"group", method.group},
                               {"parameters", method.parameters},
                               {"ms", ms},
                               {"file", fileName}});
  }

  if (!saved) {
    std::cerr << "  could not save all images in " << qPrintable(QDir::toNativeSeparators(pageDir.path())) << std::endl;
    return false;
  }

  // 0 if the image has no resolution; the viewer leaves it out then.
  const int dpi = tools::storedDpi(image).horizontal();
  // Only the file name, not the folder, which may contain personal names.
  const QJsonObject info{{"id", id},
                         {"mode", viewerMode(gColors)},
                         {"file", file.fileName()},
                         {"width", gray.width()},
                         {"height", gray.height()},
                         {"dpi", dpi},
                         {"stamp", stamp},
                         {"results", results}};
  QSaveFile infoFile(pageDir.filePath("info.json"));
  const QByteArray infoBytes = QJsonDocument(info).toJson();
  return infoFile.open(QIODevice::WriteOnly) && (infoFile.write(infoBytes) == infoBytes.size()) && infoFile.commit();
}
int runMain(int argc, char** argv) {
  QCoreApplication app(argc, argv);
  ImageSizeLimit::applyQtAllocationLimit();
  gColors = false;
  QStringList positional;
  const QStringList args = app.arguments();
  for (int i = 1; i < args.size(); ++i) {
    const QString& arg = args[i];
    if (arg == QLatin1String("--colors")) {
      gColors = true;
    } else if (arg.startsWith(QLatin1Char('-'))) {
      std::cerr << "Unknown option: " << qPrintable(arg) << std::endl;
      std::cerr << "Usage: binarization_compare [--colors] <output folder> <image file or folder>..." << std::endl;
      return 2;
    } else {
      positional << arg;
    }
  }
  if (positional.size() < 2) {
    std::cerr << "Usage: binarization_compare [--colors] <output folder> <image file or folder>..." << std::endl;
    return 2;
  }
  const QDir outDir(positional[0]);
  if (!outDir.mkpath(".")) {
    std::cerr << "Cannot create " << qPrintable(positional[0]) << std::endl;
    return 1;
  }

  int failed = 0;
  QList<QFileInfo> files;
  for (int i = 1; i < positional.size(); ++i) {
    if (!collect(positional[i], files)) {
      ++failed;
    }
  }
  for (const QFileInfo& file : std::as_const(files)) {
    if (!processPage(file, outDir)) {
      ++failed;
    }
  }
  if (!writeViewer(outDir, gColors)) {
    std::cerr << "Cannot write the viewer" << std::endl;
    return 1;
  }
  std::cout << "Done: " << qPrintable(QDir::toNativeSeparators(outDir.filePath("index.html"))) << std::endl;
  return (failed == 0) ? 0 : 1;
}
}  // namespace

int main(int argc, char** argv) {
  try {
    return runMain(argc, argv);
  } catch (const std::exception& e) {
    std::cerr << "Error: " << e.what() << "\n";
    return 1;
  } catch (...) {
    std::cerr << "Error: unknown exception\n";
    return 1;
  }
}
