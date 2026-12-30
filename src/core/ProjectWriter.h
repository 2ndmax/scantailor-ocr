// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_PROJECTWRITER_H_
#define SCANTAILOR_CORE_PROJECTWRITER_H_


#include <QByteArray>
#include <QHashFunctions>
#include <QString>
#include <Qt>
#include <cstddef>
#include <memory>
#include <unordered_map>
#include <vector>

#include "ImageId.h"
#include "ImageInfo.h"
#include "OutputFileNameGenerator.h"
#include "PageId.h"
#include "PageSequence.h"
#include "ProjectIdWriter.h"
#include "SelectedPage.h"

class AbstractFilter;
class ProjectPages;
class PageInfo;
struct ProcessingOptions;
class DefaultParams;
class StageSequence;
class QDomDocument;
class QDomElement;

class ProjectWriter : public ProjectIdWriter {
  DECLARE_NON_COPYABLE(ProjectWriter)

 public:
  using FilterPtr = std::shared_ptr<AbstractFilter>;

  /**
   * \p inputDir is written as a directory without files if the project has no images,
   * so that an empty project still knows its input directory.
   */
  ProjectWriter(const std::shared_ptr<ProjectPages>& pageSequence,
                const SelectedPage& selectedPage,
                const OutputFileNameGenerator& outFileNameGen,
                const QString& inputDir = QString());

  ~ProjectWriter();

  QByteArray serialize(const QString& filePath,
                       const std::vector<FilterPtr>& filters,
                       const ProcessingOptions& processingOptions,
                       const DefaultParams& defaultParams) const;

  /** Serializes the project and settings of \p stages into XML bytes. */
  QByteArray serialize(const QString& filePath, const StageSequence& stages) const;

  bool write(const QString& filePath,
             const std::vector<FilterPtr>& filters,
             const ProcessingOptions& processingOptions,
             const DefaultParams& defaultParams) const;

  /** Writes the settings of the steps in \p stages with the project. */
  bool write(const QString& filePath, const StageSequence& stages) const;

  // enumImages/enumPages are inherited from ProjectIdWriter.

 private:
  struct Directory {
    QString path;
    int numericId;

    Directory(const QString& path, int numericId) : path(path), numericId(numericId) {}
  };

  struct File {
    QString path;
    int numericId;

    File(const QString& path, int numericId) : path(path), numericId(numericId) {}
  };

  struct Image : ImageInfo {
    int numericId;

    Image(const PageInfo& pageInfo, int numericId);
  };

  struct Page {
    PageId id;
    int numericId;

    Page(const PageId& id, int numericId) : id(id), numericId(numericId) {}
  };

  template <typename Key, typename Item, auto KeyMember>
  class IndexedSequence {
   public:
    bool insert(const Item& item) {
      const Key& key = item.*KeyMember;
      if (m_index.find(key) != m_index.end()) {
        return false;
      }
      const size_t pos = m_items.size();
      m_items.push_back(item);
      m_index.emplace(key, pos);
      return true;
    }

    const Item* find(const Key& key) const {
      const auto it = m_index.find(key);
      return (it != m_index.end()) ? &m_items[it->second] : nullptr;
    }

    const std::vector<Item>& items() const { return m_items; }

   private:
    std::vector<Item> m_items;
    std::unordered_map<Key, size_t> m_index;
  };

  using MetadataByImage = std::unordered_map<ImageId, ImageMetadata>;

  using Directories = IndexedSequence<QString, Directory, &Directory::path>;
  using Files = IndexedSequence<QString, File, &File::path>;
  using Images = IndexedSequence<ImageId, Image, &ImageInfo::id>;
  using Pages = IndexedSequence<PageId, Page, &Page::id>;

  QDomElement processDirectories(QDomDocument& doc, const QString& projectDirPath) const;

  QDomElement processFiles(QDomDocument& doc) const;

  QDomElement processImages(QDomDocument& doc) const;

  QDomElement processPages(QDomDocument& doc) const;

  void writeImageMetadata(QDomDocument& doc, QDomElement& imageEl, const ImageId& imageId) const;

  int dirId(const QString& dirPath) const;

  int fileId(const QString& filePath) const;

  QString packFilePath(const QString& filePath) const;

  int imageId(const ImageId& imageId) const;

  int pageId(const PageId& pageId) const;

  void enumImagesImpl(const std::function<void(const ImageId&, int)>& out) const override;

  void enumPagesImpl(const std::function<void(const PageId&, int)>& out) const override;

  PageSequence m_pageSequence;
  OutputFileNameGenerator m_outFileNameGen;
  SelectedPage m_selectedPage;
  Directories m_dirs;
  Files m_files;
  Images m_images;
  Pages m_pages;
  MetadataByImage m_metadataByImage;
  Qt::LayoutDirection m_layoutDirection;
};


#endif  // ifndef SCANTAILOR_CORE_PROJECTWRITER_H_
