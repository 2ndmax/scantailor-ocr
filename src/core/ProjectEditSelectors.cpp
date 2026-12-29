// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ProjectEditSelectors.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <cmath>
#include <limits>
#include <set>
#include <type_traits>
#include <utility>

#include "PageSequence.h"
#include "PageSpec.h"

namespace project_edit_detail {
namespace {

using ImageSelector = ProjectEditApplier::ImageSelector;
using PageSelector = ProjectEditApplier::PageSelector;

bool checkAllowedKeys(const QJsonObject& obj,
                      const QString& context,
                      const std::set<QString>& allowed,
                      QString* error) {
  for (auto it = obj.begin(); it != obj.end(); ++it) {
    if (allowed.count(it.key()) == 0) {
      *error = QStringLiteral("Unknown field \"%1\" in %2.").arg(it.key(), context);
      return false;
    }
  }
  return true;
}

bool isWindowsDrivePrefixColon(const QString& part, const qsizetype colonPos) {
  return (colonPos == 1) && part[0].isLetter()
         && ((part.size() <= 2) || (part[2] == QLatin1Char('/')) || (part[2] == QLatin1Char('\\')));
}

bool validateImageSpecToken(const QString& part, const QString& ctx, QString* error) {
  static const QRegularExpression indexRe(QStringLiteral("^(\\d+)(?:-(\\d+))?$"));
  const QRegularExpressionMatch idxMatch = indexRe.match(part);
  if (idxMatch.hasMatch()) {
    bool okStart = false;
    const int start = idxMatch.captured(1).toInt(&okStart);
    int end = start;
    bool okEnd = true;
    if (!idxMatch.captured(2).isEmpty()) {
      end = idxMatch.captured(2).toInt(&okEnd);
    }
    if (!okStart || !okEnd || (start < 1) || (end < start)) {
      *error = QStringLiteral("Invalid image range \"%1\" in %2.").arg(part, ctx);
      return false;
    }
    return true;
  }
  const qsizetype lastColon = part.lastIndexOf(QLatin1Char(':'));
  if ((lastColon >= 1) && !isWindowsDrivePrefixColon(part, lastColon)) {
    const QString suffix = part.mid(lastColon + 1).toLower();
    if ((suffix == QLatin1String("l")) || (suffix == QLatin1String("left")) || (suffix == QLatin1String("r"))
        || (suffix == QLatin1String("right"))) {
      *error
          = QStringLiteral("Side suffix \"%1\" in %2 is not allowed; imageEdits target whole images.").arg(part, ctx);
      return false;
    }
    *error = QStringLiteral("Invalid colon suffix \"%1\" in %2.").arg(part, ctx);
    return false;
  }
  if (part.startsWith(QLatin1Char('-'))) {
    *error = QStringLiteral("Invalid entry \"%1\" in %2.").arg(part, ctx);
    return false;
  }
  return true;
}

bool validateImageSpecString(const QString& spec, const QString& ctx, QString* error) {
  const QString trimmed = spec.trimmed();
  if (trimmed.isEmpty()) {
    *error = QStringLiteral("%1.images spec string must not be empty.").arg(ctx);
    return false;
  }
  static const QRegularExpression sep(QStringLiteral("[,;]"));
  const QStringList parts = trimmed.split(sep);
  for (const QString& rawPart : parts) {
    const QString part = rawPart.trimmed();
    if (part.isEmpty()) {
      *error = QStringLiteral("Empty entry in %1.images: %2").arg(ctx, spec);
      return false;
    }
    if (!validateImageSpecToken(part, ctx, error)) {
      return false;
    }
  }
  return true;
}

bool parseTargetDetail(const QJsonObject& obj, const QString& ctx, ImageSelector::FileTarget& target, QString* error) {
  const auto value = obj[QStringLiteral("page")];
  if (value.isUndefined()) {
    return true;
  }
  const double raw = value.toDouble(std::numeric_limits<double>::quiet_NaN());
  if (std::isfinite(raw) && raw >= 1 && raw <= std::numeric_limits<int>::max()) {
    const int rounded = static_cast<int>(std::lround(raw));
    if (std::abs(raw - rounded) <= 1e-6) {
      target.page = rounded;
      return true;
    }
  }
  *error = QStringLiteral("%1.page must be an integer >= 1.").arg(ctx);
  return false;
}

bool parseTargetDetail(const QJsonObject& obj, const QString& ctx, PageSelector::FileTarget& target, QString* error) {
  const auto value = obj[QStringLiteral("side")];
  if (value.isUndefined()) {
    return true;
  }
  if (!value.isString()) {
    *error = QStringLiteral("%1.side must be \"left\" or \"right\".").arg(ctx);
    return false;
  }
  const QString side = value.toString().trimmed().toLower();
  if (side == QLatin1String("left") || side == QLatin1String("l")) {
    target.side = PageId::LEFT_PAGE;
  } else if (side == QLatin1String("right") || side == QLatin1String("r")) {
    target.side = PageId::RIGHT_PAGE;
  } else {
    *error = QStringLiteral("Invalid side \"%1\" in %2 (expected \"left\" or \"right\").").arg(value.toString(), ctx);
    return false;
  }
  return true;
}

template <typename Selector>
bool parseSelectorImpl(const QJsonValue& val, const QString& ctx, Selector* out, QString* error) {
  constexpr bool images = std::is_same_v<Selector, ImageSelector>;
  if (val.isString()) {
    const QString spec = val.toString().trimmed();
    if (spec.compare(QStringLiteral("all"), Qt::CaseInsensitive) == 0) {
      out->kind = Selector::ALL;
      return true;
    }
    if constexpr (images) {
      if (!validateImageSpecString(spec, ctx, error)) {
        return false;
      }
    } else {
      QString detail;
      if (!page_spec::validate(spec, &detail)) {
        *error = QStringLiteral("Invalid pages selector in %1: %2").arg(ctx, detail);
        return false;
      }
    }
    out->kind = Selector::SPEC_STRING;
    out->specString = spec;
    return true;
  }

  if (!val.isArray()) {
    *error
        = images
              ? QStringLiteral("%1.images must be \"all\", an image spec string, or an array of {file, page?}.")
                    .arg(ctx)
              : QStringLiteral("%1.pages must be \"all\", a page spec string, or an array of {file, side?}.").arg(ctx);
    return false;
  }
  const QString path = ctx + (images ? QStringLiteral(".images") : QStringLiteral(".pages"));
  const QJsonArray targets = val.toArray();
  if (targets.isEmpty()) {
    *error = QStringLiteral("%1 array must not be empty.").arg(path);
    return false;
  }
  const QString detail = images ? QStringLiteral("page") : QStringLiteral("side");
  const std::set<QString> keys{QStringLiteral("file"), detail};
  out->kind = Selector::FILE_OBJECT_LIST;
  for (int i = 0; i < targets.size(); ++i) {
    const QString item = QStringLiteral("%1[%2]").arg(path).arg(i);
    if (!targets[i].isObject()) {
      *error = QStringLiteral("%1 must be an object {file, %2?}.").arg(item, detail);
      return false;
    }
    const auto obj = targets[i].toObject();
    if (!checkAllowedKeys(obj, item, keys, error)) {
      return false;
    }
    typename Selector::FileTarget target;
    target.file = obj["file"].toString().trimmed();
    if (target.file.isEmpty()) {
      *error = QStringLiteral("%1 requires a non-empty \"file\" string.").arg(item);
      return false;
    }
    if (!parseTargetDetail(obj, item, target, error)) {
      return false;
    }
    out->fileTargets.push_back(std::move(target));
  }
  return true;
}

bool resolveSpecStringSelector(const QString& specString,
                               const PageSequence& allPages,
                               const QString& ctx,
                               std::set<PageId>* matched,
                               QString* error) {
  QString specErr;
  if (!page_spec::resolve(specString, allPages, matched, &specErr)) {
    *error = QStringLiteral("%1: %2").arg(ctx, specErr);
    return false;
  }
  return true;
}

bool resolveImageSpecToken(const QString& part,
                           const PageSequence& allImages,
                           const QString& ctx,
                           std::set<ImageId>* matched,
                           QString* error) {
  static const QRegularExpression indexRe(QStringLiteral("^(\\d+)(?:-(\\d+))?$"));
  const QRegularExpressionMatch idxMatch = indexRe.match(part);
  if (idxMatch.hasMatch()) {
    const int start = idxMatch.captured(1).toInt();
    const int end = idxMatch.captured(2).isEmpty() ? start : idxMatch.captured(2).toInt();
    const int count = static_cast<int>(allImages.numPages());
    if (end > count) {
      *error
          = QStringLiteral("%1: image index out of range \"%2\" (project has %3 image(s)).").arg(ctx, part).arg(count);
      return false;
    }
    for (int idx = start; idx <= end; ++idx) {
      matched->insert(allImages.pageAt(static_cast<size_t>(idx - 1)).imageId());
    }
    return true;
  }

  if (!page_spec::matchImages(allImages, part, std::nullopt, matched)) {
    *error = QStringLiteral("%1: no image in the project matches \"%2\".").arg(ctx, part);
    return false;
  }
  return true;
}

bool resolveSpecStringSelector(const QString& spec,
                               const PageSequence& images,
                               const QString& ctx,
                               std::set<ImageId>* matched,
                               QString* error) {
  static const QRegularExpression sep(QStringLiteral("[,;]"));
  const auto parts = spec.split(sep);
  for (const QString& part : parts) {
    if (!resolveImageSpecToken(part.trimmed(), images, ctx, matched, error)) {
      return false;
    }
  }
  return true;
}

template <typename Selector, typename Target>
bool resolveSelectionImpl(const Selector& selector,
                          const PageSequence& sequence,
                          const QString& ctx,
                          std::vector<Target>* result,
                          QString* error) {
  constexpr bool images = std::is_same_v<Selector, ImageSelector>;
  std::set<std::conditional_t<images, ImageId, PageId>> matched;
  if (selector.kind == Selector::SPEC_STRING) {
    if (!resolveSpecStringSelector(selector.specString, sequence, ctx, &matched, error)) {
      return false;
    }
  } else if (selector.kind == Selector::FILE_OBJECT_LIST) {
    for (const auto& target : selector.fileTargets) {
      if constexpr (images) {
        if (!page_spec::matchImages(sequence, target.file, target.page, &matched)) {
          *error = QStringLiteral("%1: no image matches file \"%2\".").arg(ctx, target.file);
          return false;
        }
      } else if (!page_spec::matchPages(sequence, target.file, target.side, &matched)) {
        *error = QStringLiteral("%1: no page matches file \"%2\".").arg(ctx, target.file);
        return false;
      }
    }
  }
  // Apply edits in project order. "all" needs no intermediate set.
  for (const PageInfo& page : sequence) {
    if constexpr (images) {
      if (selector.kind == Selector::ALL || matched.count(page.imageId())) {
        result->push_back(page.imageId());
      }
    } else if (selector.kind == Selector::ALL || matched.count(page.id())) {
      result->push_back(page);
    }
  }
  return true;
}

}  // namespace

bool parseImageSelector(const QJsonValue& val, const QString& ctx, ImageSelector* out, QString* error) {
  return parseSelectorImpl(val, ctx, out, error);
}

bool parsePageSelector(const QJsonValue& val, const QString& ctx, PageSelector* out, QString* error) {
  return parseSelectorImpl(val, ctx, out, error);
}

bool resolveSelection(const ImageSelector& selector,
                      const PageSequence& sequence,
                      const QString& ctx,
                      std::vector<ImageId>* result,
                      QString* error) {
  return resolveSelectionImpl(selector, sequence, ctx, result, error);
}

bool resolveSelection(const PageSelector& selector,
                      const PageSequence& sequence,
                      const QString& ctx,
                      std::vector<PageInfo>* result,
                      QString* error) {
  return resolveSelectionImpl(selector, sequence, ctx, result, error);
}

}  // namespace project_edit_detail
