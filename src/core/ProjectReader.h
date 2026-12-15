// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_PROJECTREADER_H_
#define SCANTAILOR_CORE_PROJECTREADER_H_

#include <QCoreApplication>
#include <QDomDocument>
#include <QString>
#include <QStringList>
#include <Qt>
#include <memory>
#include <unordered_map>
#include <vector>

#include "ImageId.h"
#include "ImageInfo.h"
#include "ImageMetadata.h"
#include "PageId.h"
#include "ProcessingOptions.h"
#include "ProjectIdReader.h"
#include "SelectedPage.h"

class QDomElement;
class ProjectPages;
class FileNameDisambiguator;
class AbstractFilter;
class DefaultParams;

class ProjectReader : public ProjectIdReader {
  Q_DECLARE_TR_FUNCTIONS(ProjectReader)

 public:
  using FilterPtr = std::shared_ptr<AbstractFilter>;

  /** Why readFile() could not read a project file. */
  enum class FileError { NONE, CANNOT_OPEN, DAMAGED, INCOMPATIBLE_VERSION, UNREADABLE };

  struct FileResult {
    /** Null if the file could not be read. */
    std::unique_ptr<ProjectReader> reader;
    FileError error = FileError::NONE;
  };

  struct OpenDiagnostics {
    QStringList uncPaths;
    bool olderVersion = false;
    int damagedImages = 0;
    bool emptyProject = false;
    bool hasMissingDpis = false;

    bool needsBackupConfirmation() const { return olderVersion || (damagedImages > 0); }
  };

  explicit ProjectReader(const QDomDocument& doc, const QString& projectFilePath = QString());

  ~ProjectReader();

  /** Reads the project file \p projectFilePath. The caller tells the user what went wrong. */
  static FileResult readFile(const QString& projectFilePath);

  /** What went wrong in readFile(), as a sentence for the user; empty for NONE. */
  static QString errorMessage(FileError error);

  OpenDiagnostics inspect() const;

  /**
   * Whether the project was saved by ScanTailor Advanced or an older version of this program,
   * which process some settings differently.
   */
  bool isFromOlderVersion() const;

  void readFilterSettings(const std::vector<FilterPtr>& filters) const;

  /**
   * The settings of the project that apply to all its pages. Projects from before they were
   * stored, also those of ScanTailor Advanced, take the missing ones from \p fallback.
   */
  ProcessingOptions readProcessingOptions(const ProcessingOptions& fallback) const;

  /** The start values of the pages; null for projects from before they were stored. */
  std::unique_ptr<DefaultParams> readDefaultParams() const;

  bool success() const { return (m_pages != nullptr); }

  /**
   * The number of images in the file that can't be read, e.g. after it was edited by hand. pages() leaves them
   * out, so saving the project removes them from the file.
   */
  int numDamagedImages() const { return m_numDamagedImages; }

  const QString& outputDirectory() const { return m_outDir; }

  const QString& getVersion() const { return m_version; }

  /** Whether project files of this version are read: this program's and those of ScanTailor Advanced. */
  static bool isSupportedVersion(const QString& version);

  const std::shared_ptr<ProjectPages>& pages() const { return m_pages; }

  const SelectedPage& selectedPage() const { return m_selectedPage; }

  const std::shared_ptr<FileNameDisambiguator>& namingDisambiguator() const { return m_disambiguator; }

  /**
   * The directories in the project file, in the order of their ids. An empty
   * project has its input directory there.
   */
  std::vector<QString> directories() const;

  /**
   * Returns true if \p path is a network (UNC) or Win32 device-namespace path
   * (starts with two slashes/backslashes followed by a host or prefix character).
   */
  static bool isUncPath(const QString& path);

  /**
   * Returns deduplicated network (UNC) paths referenced by this project's output
   * directory or image directories, in encounter order.
   */
  QStringList uncPaths() const;

  ImageId imageId(int numericId) const override;

  PageId pageId(int numericId) const override;

 private:
  struct FileRecord {
    QString filePath;
    bool compatMultiPage;  // Backwards compatibility.

    FileRecord() : compatMultiPage(false) {}

    FileRecord(const QString& filePath, bool compatMultiPage) : filePath(filePath), compatMultiPage(compatMultiPage) {}
  };

  using DirMap = std::unordered_map<int, QString>;
  using FileMap = std::unordered_map<int, FileRecord>;
  using ImageMap = std::unordered_map<int, ImageInfo>;
  using PageMap = std::unordered_map<int, PageId>;

  void processDirectories(const QDomElement& dirsEl);

  void processFiles(const QDomElement& filesEl);

  void processImages(const QDomElement& imagesEl, Qt::LayoutDirection layoutDirection);

  ImageMetadata processImageMetadata(const QDomElement& imageEl);

  void processPages(const QDomElement& pagesEl);

  QString getDirPath(int id) const;

  FileRecord getFileRecord(int id) const;

  QString expandFilePath(const QString& pathShorthand) const;

  ImageInfo getImageInfo(int id) const;

  QString resolvePath(const QString& path) const;

  QDomDocument m_doc;
  QString m_projectDirPath;
  QString m_outDir;
  QString m_version;
  DirMap m_dirMap;
  FileMap m_fileMap;
  ImageMap m_imageMap;
  PageMap m_pageMap;
  SelectedPage m_selectedPage;
  std::shared_ptr<ProjectPages> m_pages;
  int m_numDamagedImages = 0;
  std::shared_ptr<FileNameDisambiguator> m_disambiguator;
};


#endif  // ifndef SCANTAILOR_CORE_PROJECTREADER_H_
