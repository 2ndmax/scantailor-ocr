// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ProjectRelinker.h"

#include <QHashFunctions>
#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "AbstractRelinker.h"
#include "RelinkablePath.h"

namespace {
class RelinkerImpl : public AbstractRelinker {
 public:
  void addMapping(const QString& from, const QString& to) {
    m_mappings[from] = to;
    m_targets.insert(to);
  }

  QString substitutionPathFor(const RelinkablePath& origPath) const override {
    const QString& normalizedPath = origPath.normalizedPath();
    const auto it = m_mappings.find(normalizedPath);
    if (it != m_mappings.end()) {
      return it->second;
    }
    if (m_targets.count(normalizedPath) != 0) {
      // Keep unmapped entries (e.g. from removed pages) from colliding with relinked targets,
      // matching RelinkingModel::Relinker::substitutionPathFor().
      return normalizedPath + QLatin1String("|removed");
    }
    return normalizedPath;
  }

 private:
  std::unordered_map<QString, QString> m_mappings;
  std::unordered_set<QString> m_targets;
};

#ifdef _WIN32
constexpr Qt::CaseSensitivity kPathCase = Qt::CaseInsensitive;
#else
constexpr Qt::CaseSensitivity kPathCase = Qt::CaseSensitive;
#endif
}  // namespace

bool ProjectRelinker::replaceDirPrefix(QString& path, const QString& oldDir, const QString& newDir) {
  if (path.compare(oldDir, kPathCase) == 0) {
    path = newDir;
    return true;
  }
  QString slashPrefix = oldDir;
  if (!slashPrefix.endsWith(QChar('/'))) {
    slashPrefix += QChar('/');
  }
  if (!path.startsWith(slashPrefix, kPathCase)) {
    return false;
  }
  const QString suffix = path.mid(slashPrefix.length());
  if (newDir.endsWith(QChar('/'))) {
    path = newDir + suffix;
  } else {
    path = newDir + QChar('/') + suffix;
  }
  return true;
}

bool ProjectRelinker::addPath(const RelinkablePath& path) {
  if (path.normalizedPath().isEmpty()) {
    return false;
  }
  const auto ins = m_origPathSet.insert(path.normalizedPath());
  if (!ins.second) {
    return false;
  }

  if (path.type() == RelinkablePath::Dir) {
    if (m_hasOutputDir) {
      return false;
    }
    m_hasOutputDir = true;
    m_origOutputDir = path.normalizedPath();
    m_outputDir = m_origOutputDir;
    return true;
  }

  m_files.push_back(FileItem{path.normalizedPath(), path.normalizedPath()});
  return true;
}

bool ProjectRelinker::replacePrefix(const QString& oldPrefix,
                                    const QString& newPrefix,
                                    Merge* merge,
                                    const PrefixMatch match,
                                    std::vector<size_t>* changedFileIndices) {
  if (merge) {
    *merge = Merge{};
  }
  if (changedFileIndices) {
    changedFileIndices->clear();
  }
  const QString oldNorm = RelinkablePath::normalize(oldPrefix);
  const QString newNorm = RelinkablePath::normalize(newPrefix);
  if (oldNorm.isEmpty() || newNorm.isEmpty()) {
    return false;
  }

  std::vector<QString> newFilePaths;
  newFilePaths.reserve(m_files.size());
  bool exactFileMatch = false;
  for (const FileItem& item : m_files) {
    QString path = item.path;
    if (match == PrefixMatch::Dir) {
      replaceDirPrefix(path, oldNorm, newNorm);
    } else if (path.compare(oldNorm, kPathCase) == 0) {
      path = newNorm;
      exactFileMatch = true;
    } else if (match == PrefixMatch::Auto) {
      replaceDirPrefix(path, oldNorm, newNorm);
    }
    newFilePaths.push_back(std::move(path));
  }

  if (findMerge(newFilePaths, merge)) {
    return false;
  }

  for (size_t i = 0; i < m_files.size(); ++i) {
    if (m_files[i].path != newFilePaths[i]) {
      m_files[i].path = std::move(newFilePaths[i]);
      if (changedFileIndices) {
        changedFileIndices->push_back(i);
      }
    }
  }

  if (m_hasOutputDir && (match != PrefixMatch::File) && !exactFileMatch) {
    replaceDirPrefix(m_outputDir, oldNorm, newNorm);
  }
  return true;
}

void ProjectRelinker::setOutputDir(const QString& newOutDir) {
  if (!m_hasOutputDir) {
    return;
  }
  const QString normalized = RelinkablePath::normalize(newOutDir);
  if (!normalized.isEmpty()) {
    m_outputDir = normalized;
  }
}

std::shared_ptr<AbstractRelinker> ProjectRelinker::buildRelinker() const {
  auto relinker = std::make_shared<RelinkerImpl>();
  for (const FileItem& item : m_files) {
    if (item.origPath != item.path) {
      relinker->addMapping(item.origPath, item.path);
    }
  }
  if (m_hasOutputDir && (m_origOutputDir != m_outputDir)) {
    relinker->addMapping(m_origOutputDir, m_outputDir);
  }
  return relinker;
}

bool ProjectRelinker::findMerge(const std::vector<QString>& newPaths, Merge* merge) const {
  struct Path {
    QString key;
    QString newPath;
    QString origPath;

    bool operator<(const Path& other) const { return key < other.key; }
  };

  std::vector<Path> paths;
  paths.reserve(m_files.size());
  for (size_t i = 0; i < m_files.size(); ++i) {
    const QString& newPath = newPaths[i];
#ifdef _WIN32
    paths.push_back({newPath.toLower(), newPath, m_files[i].origPath});
#else
    paths.push_back({newPath, newPath, m_files[i].origPath});
#endif
  }
  std::sort(paths.begin(), paths.end());

  Merge found;
  for (size_t i = 1; i < paths.size(); ++i) {
    if ((paths[i].key != paths[i - 1].key) || ((i >= 2) && (paths[i].key == paths[i - 2].key))) {
      continue;
    }
    if (found.count == 0) {
      found.origPath1 = paths[i - 1].origPath;
      found.origPath2 = paths[i].origPath;
      found.newPath = paths[i].newPath;
    }
    ++found.count;
  }

  if (merge) {
    *merge = found;
  }
  return found.count > 0;
}
