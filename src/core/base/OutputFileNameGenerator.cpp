// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OutputFileNameGenerator.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <utility>

#include "AbstractRelinker.h"
#include "CoreUtils.h"
#include "PageId.h"
#include "RelinkablePath.h"

OutputFileNameGenerator::OutputFileNameGenerator()
    : m_disambiguator(std::make_shared<FileNameDisambiguator>()), m_outDir(), m_layoutDirection(Qt::LeftToRight) {}

OutputFileNameGenerator::OutputFileNameGenerator(std::shared_ptr<FileNameDisambiguator> disambiguator,
                                                 const QString& outDir,
                                                 Qt::LayoutDirection layoutDirection)
    : m_disambiguator(std::move(disambiguator)), m_outDir(outDir), m_layoutDirection(layoutDirection) {
  assert(m_disambiguator);
}

void OutputFileNameGenerator::performRelinking(const AbstractRelinker& relinker) {
  m_disambiguator->performRelinking(relinker);
  m_outDir = relinker.substitutionPathFor(RelinkablePath(m_outDir, RelinkablePath::Dir));
}

QString OutputFileNameGenerator::fileNameFor(const PageId& page) const {
  const bool ltr = (m_layoutDirection == Qt::LeftToRight);
  const PageId::SubPage subPage = page.subPage();
  const int label = m_disambiguator->getLabel(page.imageId().filePath());

  // FileNameDisambiguator chooses the labels so that the names below differ for all files; it
  // knows the suffixes added here.
  QString name(FileNameDisambiguator::outputStem(page.imageId().filePath(), label));
  if (page.imageId().isMultiPageFile()) {
    name += QString::fromLatin1("_page%1").arg(page.imageId().page(), 4, 10, QLatin1Char('0'));
  }
  if (subPage != PageId::SINGLE_PAGE) {
    name += QLatin1Char('_');
    name += QLatin1Char(ltr == (subPage == PageId::LEFT_PAGE) ? '1' : '2');
    name += QLatin1Char(subPage == PageId::LEFT_PAGE ? 'L' : 'R');
  }
  name += QString::fromLatin1(".tif");
  return name;
}

QString OutputFileNameGenerator::filePathFor(const PageId& page) const {
  const QString fileName(fileNameFor(page));
  return QDir(m_outDir).absoluteFilePath(fileName);
}

OutputPaths OutputFileNameGenerator::pathsFor(const PageId& page) const {
  const QDir root(m_outDir);
  const QString name = fileNameFor(page);
  return {root.absoluteFilePath(name),
          root.absoluteFilePath("foreground/" + name),
          root.absoluteFilePath("background/" + name),
          root.absoluteFilePath("original_background/" + name),
          root.absoluteFilePath("cache/automask/" + name),
          root.absoluteFilePath("cache/speckles/" + name)};
}

void OutputPaths::remove() const {
  const auto paths = all();
  for (const QString& path : paths) {
    QFile::remove(path);
  }
}

void OutputPaths::renameTo(const OutputPaths& destination) const {
  const auto from = all();
  const auto to = destination.all();
  for (qsizetype i = 0; i < from.size(); ++i) {
    if (from[i] != to[i] && QFile::exists(from[i]) && !core::CoreUtils::overwritingRename(from[i], to[i])) {
      qWarning().noquote() << "Failed to rename" << from[i] << "to" << to[i];
    }
  }
}
