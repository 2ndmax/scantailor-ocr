// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_PROJECTEDITSELECTORS_H_
#define SCANTAILOR_CORE_PROJECTEDITSELECTORS_H_

#include <QJsonValue>
#include <QString>
#include <vector>

#include "ImageId.h"
#include "PageId.h"
#include "ProjectEditApplier.h"

class PageSequence;

namespace project_edit_detail {

template <typename Id, typename Patch>
struct ResolvedEdit {
  std::vector<Id> targets;
  const Patch& patches;
};

using ResolvedImageEdit = ResolvedEdit<ImageId, ProjectEditApplier::ImagePatches>;
using ResolvedPageEdit = ResolvedEdit<PageId, ProjectEditApplier::StepPatches>;

bool parseImageSelector(const QJsonValue& val,
                        const QString& ctx,
                        ProjectEditApplier::ImageSelector* out,
                        QString* error);

bool parsePageSelector(const QJsonValue& val,
                       const QString& ctx,
                       ProjectEditApplier::PageSelector* out,
                       QString* error);

bool resolveImageSelection(const ProjectEditApplier::ImageSelector& selector,
                           const PageSequence& sequence,
                           const QString& ctx,
                           std::vector<ImageId>* result,
                           QString* error);

bool resolvePageSelection(const ProjectEditApplier::PageSelector& selector,
                          const PageSequence& sequence,
                          const QString& ctx,
                          std::vector<PageId>* result,
                          QString* error);

inline bool resolveSelection(const ProjectEditApplier::ImageSelector& selector,
                             const PageSequence& sequence,
                             const QString& ctx,
                             std::vector<ImageId>* result,
                             QString* error) {
  return resolveImageSelection(selector, sequence, ctx, result, error);
}

inline bool resolveSelection(const ProjectEditApplier::PageSelector& selector,
                             const PageSequence& sequence,
                             const QString& ctx,
                             std::vector<PageId>* result,
                             QString* error) {
  return resolvePageSelection(selector, sequence, ctx, result, error);
}

template <typename Entry, typename Id, typename Patch, typename Select>
bool resolveEdits(const std::vector<Entry>& edits,
                  const PageSequence& sequence,
                  const QString& key,
                  std::vector<ResolvedEdit<Id, Patch>>& result,
                  QString* error,
                  Select select) {
  result.reserve(edits.size());
  for (size_t i = 0; i < edits.size(); ++i) {
    const auto* selector = select(edits[i]);
    if (!selector) {
      continue;
    }
    const QString ctx = QStringLiteral("%1[%2]").arg(key).arg(i);
    std::vector<Id> targets;
    if (!resolveSelection(*selector, sequence, ctx, &targets, error)) {
      return false;
    }
    result.push_back({std::move(targets), edits[i].patches});
  }
  return true;
}

}  // namespace project_edit_detail

#endif  // SCANTAILOR_CORE_PROJECTEDITSELECTORS_H_
