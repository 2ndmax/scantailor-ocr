// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "PageSpec.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <optional>
#include <vector>

#include "PageSequence.h"

namespace page_spec {

namespace {

struct PageSpecToken {
  enum Kind { INDEX_RANGE, FILE_MATCH };
  Kind kind = INDEX_RANGE;
  int startIndex = 0;  // 1-based
  int endIndex = 0;    // 1-based
  QString filePattern;
  std::optional<PageId::SubPage> subPage;
  QString raw;
};

QString trCli(const char* text) {
  return QCoreApplication::translate("CommandLineRun", text);
}

bool setError(QString* error, const QString& msg) {
  if (error) {
    *error = msg;
  }
  return false;
}

bool parseIndexRangeToken(const QString& part,
                          const QRegularExpressionMatch& idxMatch,
                          PageSpecToken* tok,
                          QString* error) {
  bool okStart = false;
  const int start = idxMatch.captured(1).toInt(&okStart);
  int end = start;
  bool okEnd = true;
  if (!idxMatch.captured(2).isEmpty()) {
    end = idxMatch.captured(2).toInt(&okEnd);
  }
  if (!okStart || !okEnd || (start < 1) || (end < start)) {
    return setError(error, trCli("Invalid page range in --pages: %1").arg(part));
  }
  tok->kind = PageSpecToken::INDEX_RANGE;
  tok->startIndex = start;
  tok->endIndex = end;
  return true;
}

bool parseSideSuffix(const QString& part, QString* filePart, std::optional<PageId::SubPage>* subPage, QString* error) {
  // Optionally strip :L / :R / :left / :right suffix (avoiding Windows drive colon like C:\...).
  const qsizetype lastColon = part.lastIndexOf(QLatin1Char(':'));
  if (lastColon <= 1) {
    return true;
  }
  const QString suffix = part.mid(lastColon + 1).toLower();
  if (suffix.isEmpty()) {
    return setError(error, trCli("Invalid side suffix in --pages: %1").arg(part));
  }
  if ((suffix == QLatin1String("l")) || (suffix == QLatin1String("left"))) {
    *subPage = PageId::LEFT_PAGE;
    *filePart = part.left(lastColon);
  } else if ((suffix == QLatin1String("r")) || (suffix == QLatin1String("right"))) {
    *subPage = PageId::RIGHT_PAGE;
    *filePart = part.left(lastColon);
  } else if (!filePart->contains(QLatin1Char('/')) && !filePart->contains(QLatin1Char('\\'))) {
    return setError(error, trCli("Unknown side suffix after ':' in --pages: %1 (use :L or :R).").arg(part));
  }
  return true;
}

bool parseFileMatchToken(const QString& part, PageSpecToken* tok, QString* error) {
  QString filePart = part;
  std::optional<PageId::SubPage> subPage;
  if (!parseSideSuffix(part, &filePart, &subPage, error)) {
    return false;
  }
  if (filePart.trimmed().isEmpty() || filePart.startsWith(QLatin1Char('-'))) {
    return setError(error, trCli("Invalid entry in --pages: %1").arg(part));
  }
  tok->kind = PageSpecToken::FILE_MATCH;
  tok->filePattern = filePart;
  tok->subPage = subPage;
  return true;
}

bool parsePageSpecTokens(const QString& spec, std::vector<PageSpecToken>* tokens, QString* error) {
  const QString trimmed = spec.trimmed();
  if (trimmed.isEmpty()) {
    return setError(error, trCli("The value after --pages is empty."));
  }
  static const QRegularExpression sep(QStringLiteral("[,;]"));
  static const QRegularExpression indexRe(QStringLiteral("^(\\d+)(?:-(\\d+))?$"));
  const QStringList parts = trimmed.split(sep);
  for (const QString& rawPart : parts) {
    const QString part = rawPart.trimmed();
    if (part.isEmpty()) {
      return setError(error, trCli("Empty entry in --pages: %1").arg(spec));
    }
    PageSpecToken tok;
    tok.raw = part;
    const QRegularExpressionMatch idxMatch = indexRe.match(part);
    const bool ok = idxMatch.hasMatch() ? parseIndexRangeToken(part, idxMatch, &tok, error)
                                        : parseFileMatchToken(part, &tok, error);
    if (!ok) {
      return false;
    }
    tokens->push_back(std::move(tok));
  }
  return true;
}

bool resolveIndexRangeToken(const PageSpecToken& tok,
                            const PageSequence& pages,
                            std::set<PageId>* result,
                            QString* error) {
  const int count = static_cast<int>(pages.numPages());
  if (tok.endIndex > count) {
    return setError(error,
                    trCli("Page index out of range in --pages: %1 (project has %2 page(s)).").arg(tok.raw).arg(count));
  }
  for (int idx = tok.startIndex; idx <= tok.endIndex; ++idx) {
    result->insert(pages.pageAt(static_cast<size_t>(idx - 1)).id());
  }
  return true;
}

bool resolveFileMatchToken(const PageSpecToken& tok,
                           const PageSequence& pages,
                           std::set<PageId>* result,
                           QString* error) {
  if (!matchPages(pages, tok.filePattern, tok.subPage, result)) {
    return setError(error, trCli("No page in the project matches \"%1\" in --pages.").arg(tok.raw));
  }
  return true;
}

}  // namespace

FilePattern::FilePattern(const QString& pattern)
    : m_hasPath(pattern.contains(QLatin1Char('/')) || pattern.contains(QLatin1Char('\\'))),
      m_pattern(m_hasPath ? QDir::cleanPath(QFileInfo(pattern).absoluteFilePath()) : pattern) {}

bool FilePattern::matches(const ImageId& image) const {
  const QFileInfo info(image.filePath());
  const QString candidate = m_hasPath ? QDir::cleanPath(info.absoluteFilePath()) : info.fileName();
#ifdef Q_OS_WIN
  return QString::compare(candidate, m_pattern, Qt::CaseInsensitive) == 0;
#else
  return candidate == m_pattern;
#endif
}

bool matchPages(const PageSequence& pages,
                const QString& file,
                std::optional<PageId::SubPage> side,
                std::set<PageId>* result) {
  if (file.contains(QChar(0))) {
    return false;
  }
  const FilePattern pattern(file);
  bool found = false;
  for (const PageInfo& page : pages) {
    if ((!side || page.id().subPage() == *side) && pattern.matches(page.imageId())) {
      result->insert(page.id());
      found = true;
    }
  }
  return found;
}

bool matchImages(const PageSequence& images, const QString& file, std::optional<int> page, std::set<ImageId>* result) {
  if (file.contains(QChar(0))) {
    return false;
  }
  const FilePattern pattern(file);
  bool found = false;
  for (const PageInfo& image : images) {
    if ((!page || image.imageId().page() == *page) && pattern.matches(image.imageId())) {
      result->insert(image.imageId());
      found = true;
    }
  }
  return found;
}

bool validate(const QString& spec, QString* error) {
  std::vector<PageSpecToken> tokens;
  return parsePageSpecTokens(spec, &tokens, error);
}

bool resolve(const QString& spec, const PageSequence& pages, std::set<PageId>* selected, QString* error) {
  std::vector<PageSpecToken> tokens;
  if (!parsePageSpecTokens(spec, &tokens, error)) {
    return false;
  }
  std::set<PageId> result;
  for (const PageSpecToken& tok : tokens) {
    const bool ok = (tok.kind == PageSpecToken::INDEX_RANGE) ? resolveIndexRangeToken(tok, pages, &result, error)
                                                             : resolveFileMatchToken(tok, pages, &result, error);
    if (!ok) {
      return false;
    }
  }
  *selected = std::move(result);
  return true;
}

bool isPageInSelection(const PageId& pageId, const std::set<PageId>* selectedPages) {
  if (!selectedPages) {
    return true;
  }
  if (selectedPages->count(pageId) != 0) {
    return true;
  }
  return (pageId.subPage() != PageId::SINGLE_PAGE)
         && (selectedPages->count(PageId(pageId.imageId(), PageId::SINGLE_PAGE)) != 0);
}

}  // namespace page_spec
