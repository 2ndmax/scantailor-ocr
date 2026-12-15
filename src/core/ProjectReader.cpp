// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ProjectReader.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <algorithm>
#include <functional>
#include <limits>
#include <unordered_set>

#include "AbstractFilter.h"
#include "DefaultParams.h"
#include "FileNameDisambiguator.h"
#include "ProjectPages.h"
#include "XmlUnmarshaller.h"
#include "version.h"

ProjectReader::ProjectReader(const QDomDocument& doc, const QString& projectFilePath)
    : m_doc(doc), m_disambiguator(std::make_shared<FileNameDisambiguator>()) {
  if (!projectFilePath.isEmpty()) {
    m_projectDirPath = QFileInfo(projectFilePath).absolutePath();
  }

  QDomElement projectEl(m_doc.documentElement());

  m_version = projectEl.attribute("version");
  if (!isSupportedVersion(m_version)) {
    return;
  }

  m_outDir = resolvePath(projectEl.attribute("outputDirectory"));

  Qt::LayoutDirection layoutDirection = Qt::LeftToRight;
  if (projectEl.attribute("layoutDirection") == "RTL") {
    layoutDirection = Qt::RightToLeft;
  }

  const QDomElement dirsEl(projectEl.namedItem("directories").toElement());
  if (dirsEl.isNull()) {
    return;
  }
  processDirectories(dirsEl);

  const QDomElement filesEl(projectEl.namedItem("files").toElement());
  if (filesEl.isNull()) {
    return;
  }
  processFiles(filesEl);

  const QDomElement imagesEl(projectEl.namedItem("images").toElement());
  if (imagesEl.isNull()) {
    return;
  }
  processImages(imagesEl, layoutDirection);

  const QDomElement pagesEl(projectEl.namedItem("pages").toElement());
  if (pagesEl.isNull()) {
    // Without it, the settings of all pages would be lost unnoticed, so the file counts as broken.
    m_pages.reset();
    return;
  }
  processPages(pagesEl);
  // Load naming disambiguator. This needs to be done after processing pages.
  const QDomElement disambigEl(projectEl.namedItem("file-name-disambiguation").toElement());
  m_disambiguator = std::make_shared<FileNameDisambiguator>(
      disambigEl, std::bind(&ProjectReader::expandFilePath, this, std::placeholders::_1));
}

ProjectReader::~ProjectReader() = default;

namespace {
constexpr qint64 MAX_PROJECT_FILE_BYTES = 50LL * 1024 * 1024;
}

ProjectReader::FileResult ProjectReader::readFile(const QString& projectFilePath) {
  FileResult result;
  QFile file(projectFilePath);
  if (!file.open(QIODevice::ReadOnly)) {
    result.error = FileError::CANNOT_OPEN;
    return result;
  }
  // REVIEW-NOTE (2026-11): Qt 6 resolves no external entities and limits the expansion of internal
  // ones, and FuzzProjectReader fuzzes this parsing; cap file size at 50 MiB before DOM buffering.
  if ((file.size() < 0) || (file.size() > MAX_PROJECT_FILE_BYTES)) {
    result.error = FileError::UNREADABLE;
    return result;
  }
  QDomDocument doc;
  if (!doc.setContent(&file)) {
    result.error = FileError::DAMAGED;
    return result;
  }
  file.close();

  auto reader = std::make_unique<ProjectReader>(doc, projectFilePath);
  if (reader->success()) {
    result.reader = std::move(reader);
  } else if (!reader->getVersion().isNull() && !isSupportedVersion(reader->getVersion())) {
    result.error = FileError::INCOMPATIBLE_VERSION;
  } else {
    result.error = FileError::UNREADABLE;
  }
  return result;
}

QString ProjectReader::errorMessage(const FileError error) {
  switch (error) {
    case FileError::NONE:
      break;
    case FileError::CANNOT_OPEN:
      return tr("Unable to open the project file.");
    case FileError::DAMAGED:
      return tr("The project file is damaged.");
    case FileError::INCOMPATIBLE_VERSION:
      return tr(
          "The project file is not compatible with this version of ScanTailor OCR. Open it with a newer or "
          "matching version of ScanTailor OCR.");
    case FileError::UNREADABLE:
      return tr("Unable to interpret the project file.");
  }
  return QString();
}

ProjectReader::OpenDiagnostics ProjectReader::inspect() const {
  OpenDiagnostics diag;
  diag.uncPaths = uncPaths();
  diag.olderVersion = isFromOlderVersion();
  diag.damagedImages = m_numDamagedImages;
  diag.emptyProject = !m_pages || (m_pages->numImages() == 0);
  diag.hasMissingDpis = m_pages && !m_pages->validateDpis();
  return diag;
}

bool ProjectReader::isFromOlderVersion() const {
  return getVersion().toInt() != PROJECT_VERSION;
}

bool ProjectReader::isSupportedVersion(const QString& version) {
  if (version.isNull()) {
    return false;
  }
  const int number = version.toInt();
  return (number == PROJECT_VERSION) || (number == PROJECT_VERSION_UPSTREAM)
         || (number == PROJECT_VERSION_UPSTREAM_OLD);
}

// Absolute paths are valid: the output folder may be on another drive, so they aren't restricted to the project folder.
QString ProjectReader::resolvePath(const QString& path) const {
  if (path.isEmpty()) {
    return path;
  }
  if (m_projectDirPath.isEmpty() || QDir::isAbsolutePath(path)) {
    return path;
  }
  // cleanPath() turns "<project folder>/." into "<project folder>". Otherwise the image paths
  // contain "/./" and don't match the same paths from elsewhere, e.g. the Fix DPI dialog.
  return QDir::cleanPath(QDir(m_projectDirPath).absoluteFilePath(path));
}

void ProjectReader::readFilterSettings(const std::vector<FilterPtr>& filters) const {
  QDomElement projectEl(m_doc.documentElement());
  QDomElement filtersEl(projectEl.namedItem("filters").toElement());

  auto it(filters.begin());
  const auto end(filters.end());
  for (; it != end; ++it) {
    (*it)->loadSettings(*this, filtersEl);
  }
}

ProcessingOptions ProjectReader::readProcessingOptions(const ProcessingOptions& fallback) const {
  return ProcessingOptions(m_doc.documentElement().namedItem("processing-options").toElement(), fallback);
}

std::unique_ptr<DefaultParams> ProjectReader::readDefaultParams() const {
  const QDomElement el = m_doc.documentElement().namedItem("default-params").toElement();
  if (el.isNull()) {
    return nullptr;
  }
  return std::make_unique<DefaultParams>(el);
}

void ProjectReader::processDirectories(const QDomElement& dirsEl) {
  const QString dirTagName("directory");

  QDomNode node(dirsEl.firstChild());
  for (; !node.isNull(); node = node.nextSibling()) {
    if (!node.isElement()) {
      continue;
    }
    if (node.nodeName() != dirTagName) {
      continue;
    }
    QDomElement el(node.toElement());

    bool ok = true;
    const int id = el.attribute("id").toInt(&ok);
    if (!ok) {
      continue;
    }

    QString path(el.attribute("path"));
    if (path.isEmpty()) {
      continue;
    }
    path = resolvePath(path);

    m_dirMap.insert(DirMap::value_type(id, path));
  }
}

void ProjectReader::processFiles(const QDomElement& filesEl) {
  const QString fileTagName("file");

  QDomNode node(filesEl.firstChild());
  for (; !node.isNull(); node = node.nextSibling()) {
    if (!node.isElement()) {
      continue;
    }
    if (node.nodeName() != fileTagName) {
      continue;
    }
    QDomElement el(node.toElement());

    bool ok = true;
    const int id = el.attribute("id").toInt(&ok);
    if (!ok) {
      continue;
    }
    const int dirId = el.attribute("dirId").toInt(&ok);
    if (!ok) {
      continue;
    }

    const QString name(el.attribute("name"));
    if (name.isEmpty() || (name == QLatin1String(".")) || (name == QLatin1String(".."))
        || name.contains(QLatin1Char('/')) || name.contains(QLatin1Char('\\')) || name.contains(QLatin1Char(':'))) {
      continue;
    }

    const QString dirPath(getDirPath(dirId));
    if (dirPath.isEmpty()) {
      continue;
    }

    // Backwards compatibility.
    const bool compatMultiPage = (el.attribute("multiPage") == "1");

    const QString filePath(QDir(dirPath).filePath(name));
    const FileRecord rec(filePath, compatMultiPage);
    m_fileMap.insert(FileMap::value_type(id, rec));
  }
}  // ProjectReader::processFiles

void ProjectReader::processImages(const QDomElement& imagesEl, const Qt::LayoutDirection layoutDirection) {
  const QString imageTagName("image");

  std::vector<ImageInfo> images;
  std::unordered_set<ImageId> seenImages;
  int numImageElements = 0;

  QDomNode node(imagesEl.firstChild());
  for (; !node.isNull(); node = node.nextSibling()) {
    if (!node.isElement()) {
      continue;
    }
    if (node.nodeName() != imageTagName) {
      continue;
    }
    ++numImageElements;
    QDomElement el(node.toElement());

    bool ok = true;
    const int id = el.attribute("id").toInt(&ok);
    if (!ok) {
      continue;
    }
    const int subPages = el.attribute("subPages").toInt(&ok);
    // ProjectPages only takes images of one or two pages.
    if (!ok || (subPages < 1) || (subPages > 2)) {
      continue;
    }
    const int fileId = el.attribute("fileId").toInt(&ok);
    if (!ok) {
      continue;
    }
    const int fileImage = el.attribute("fileImage").toInt(&ok);
    if (!ok || (fileImage < 0) || (fileImage == std::numeric_limits<int>::max())) {
      continue;
    }

    const QString removed(el.attribute("removed"));
    const bool leftHalfRemoved = (removed == "L");
    const bool rightHalfRemoved = (removed == "R");

    const FileRecord fileRecord(getFileRecord(fileId));
    if (fileRecord.filePath.isEmpty()) {
      continue;
    }
    const ImageId imageId(fileRecord.filePath, fileImage + int(fileRecord.compatMultiPage));
    if (!seenImages.insert(imageId).second) {
      // ProjectPages doesn't support an image twice (a damaged or merged project file).
      continue;
    }
    const ImageMetadata metadata(processImageMetadata(el));
    const ImageInfo imageInfo(imageId, metadata, subPages, leftHalfRemoved, rightHalfRemoved);

    images.push_back(imageInfo);
    m_imageMap.insert(ImageMap::value_type(id, imageInfo));
  }

  // A project without any images is a valid empty project. If there are images,
  // but none of them could be read, the project file is broken.
  if (!images.empty() || numImageElements == 0) {
    m_pages = std::make_shared<ProjectPages>(images, layoutDirection);
  }
  m_numDamagedImages = numImageElements - static_cast<int>(images.size());
}  // ProjectReader::processImages

ImageMetadata ProjectReader::processImageMetadata(const QDomElement& imageEl) {
  QSize size;
  Dpi dpi;

  const QDomElement sizeEl(imageEl.namedItem("size").toElement());
  if (!sizeEl.isNull()) {
    size = XmlUnmarshaller::size(sizeEl);
  }
  const QDomElement dpiEl(imageEl.namedItem("dpi").toElement());
  if (!dpiEl.isNull()) {
    dpi = Dpi(dpiEl);
  }
  return ImageMetadata(size, dpi);
}

void ProjectReader::processPages(const QDomElement& pagesEl) {
  const QString pageTagName("page");

  QDomNode node(pagesEl.firstChild());
  for (; !node.isNull(); node = node.nextSibling()) {
    if (!node.isElement()) {
      continue;
    }
    if (node.nodeName() != pageTagName) {
      continue;
    }
    QDomElement el(node.toElement());

    bool ok = true;

    const int id = el.attribute("id").toInt(&ok);
    if (!ok) {
      continue;
    }

    const int imageId = el.attribute("imageId").toInt(&ok);
    if (!ok) {
      continue;
    }

    const PageId::SubPage subPage = PageId::subPageFromString(el.attribute("subPage"), &ok);
    if (!ok) {
      continue;
    }

    const ImageInfo image(getImageInfo(imageId));
    if (image.id.filePath().isEmpty()) {
      continue;
    }

    const PageId pageId(image.id, subPage);
    m_pageMap.insert(PageMap::value_type(id, pageId));

    if (el.attribute("selected") == "selected") {
      m_selectedPage.set(pageId, PAGE_VIEW);
    }
  }
}  // ProjectReader::processPages

QString ProjectReader::getDirPath(const int id) const {
  const auto it(m_dirMap.find(id));
  if (it != m_dirMap.end()) {
    return it->second;
  }
  return QString();
}

std::vector<QString> ProjectReader::directories() const {
  std::vector<std::pair<int, QString>> sorted(m_dirMap.begin(), m_dirMap.end());
  std::sort(sorted.begin(), sorted.end(), [](const std::pair<int, QString>& lhs, const std::pair<int, QString>& rhs) {
    return lhs.first < rhs.first;
  });
  std::vector<QString> dirs;
  dirs.reserve(sorted.size());
  for (const auto& entry : sorted) {
    dirs.push_back(entry.second);
  }
  return dirs;
}

bool ProjectReader::isUncPath(const QString& path) {
  if (path.size() <= 2) {
    return false;
  }
  const auto isSep = [](const QChar c) { return (c == QLatin1Char('/')) || (c == QLatin1Char('\\')); };
  return isSep(path.at(0)) && isSep(path.at(1)) && !isSep(path.at(2));
}

QStringList ProjectReader::uncPaths() const {
  QStringList out;
  auto addIfUnc = [&out](const QString& candidate) {
    if (isUncPath(candidate) && !out.contains(candidate)) {
      out.push_back(candidate);
    }
  };
  addIfUnc(m_outDir);
  for (const QString& dir : directories()) {
    addIfUnc(dir);
  }
  return out;
}

ProjectReader::FileRecord ProjectReader::getFileRecord(int id) const {
  const auto it(m_fileMap.find(id));
  if (it != m_fileMap.end()) {
    return it->second;
  }
  return FileRecord();
}

QString ProjectReader::expandFilePath(const QString& pathShorthand) const {
  bool ok = false;
  const int fileId = pathShorthand.toInt(&ok);
  if (!ok) {
    return QString();
  }
  return getFileRecord(fileId).filePath;
}

ImageInfo ProjectReader::getImageInfo(int id) const {
  auto it(m_imageMap.find(id));
  if (it != m_imageMap.end()) {
    return it->second;
  }
  return ImageInfo();
}

ImageId ProjectReader::imageId(const int numericId) const {
  auto it(m_imageMap.find(numericId));
  if (it != m_imageMap.end()) {
    return it->second.id;
  }
  return ImageId();
}

PageId ProjectReader::pageId(int numericId) const {
  auto it(m_pageMap.find(numericId));
  if (it != m_pageMap.end()) {
    return it->second;
  }
  return PageId();
}
