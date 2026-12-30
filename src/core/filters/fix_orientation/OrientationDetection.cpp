// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OrientationDetection.h"

#include <QSize>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <set>

#include "Dpi.h"
#include "Dpm.h"
#include "ImageLoader.h"
#include "OrientationDetector.h"
#include "OrthogonalRotation.h"
#include "Settings.h"

namespace fix_orientation {

namespace {

// Minimum number of decided images before a book rotation is accepted at all.
constexpr int kMinDecidedForBookRotation = 5;
// A rotation is the book rotation only if at least this share of the decided
// images agree (60 %).
constexpr int kBookRotationMajorityPercent = 60;
// An undecided image keeps its book neighbours' rotation only when its size is
// within this many percent of the book's format on both sides.
constexpr int kMaxSizeDifferencePercent = 5;

bool similarSize(const QSize& a, const QSize& b) {
  if ((a.width() <= 0) || (a.height() <= 0) || (b.width() <= 0) || (b.height() <= 0)) {
    return false;
  }
  const int64_t dw = std::abs(static_cast<int64_t>(a.width()) - b.width());
  const int64_t dh = std::abs(static_cast<int64_t>(a.height()) - b.height());
  return dw * 100 <= static_cast<int64_t>(b.width()) * kMaxSizeDifferencePercent
         && dh * 100 <= static_cast<int64_t>(b.height()) * kMaxSizeDifferencePercent;
}

int majorityAngle(const std::vector<OrientationDetection::Detection>& scans, const std::function<bool(size_t)>& pick) {
  int votes[4] = {0, 0, 0, 0};
  int total = 0;
  for (size_t i = 0; i < scans.size(); ++i) {
    if (pick(i) && scans[i].decided) {
      const int normalized = ((scans[i].angle % 360) + 360) % 360;
      if ((normalized % 90) == 0) {
        ++votes[normalized / 90];
        ++total;
      }
    }
  }
  int best = 0;
  for (int k = 1; k < 4; ++k) {
    if (votes[k] > votes[best]) {
      best = k;
    }
  }
  if (total == 0) {
    return -1;
  }
  if (votes[best] >= kMinDecidedForBookRotation && votes[best] * 100 >= total * kBookRotationMajorityPercent) {
    return best * 90;
  }
  return -1;
}

QSize bookSize(const std::vector<OrientationDetection::Detection>& scans) {
  std::map<std::pair<int, int>, int> sizes;
  for (const auto& s : scans) {
    if (s.decided) {
      ++sizes[{s.width, s.height}];
    }
  }
  QSize best;
  int count = 0;
  for (const auto& kv : sizes) {
    if (kv.second > count) {
      count = kv.second;
      best = QSize(kv.first.first, kv.first.second);
    }
  }
  return best;
}

bool across(int a, int b) {
  return (a - b + 360) % 180 != 0;
}

Dpi effectiveDpi(const Dpi& metadataDpi, const QImage& image) {
  if (!metadataDpi.isNull()) {
    return metadataDpi;
  }
  const Dpm dpm(image);
  const Dpi storedDpi(dpm);
  if (!storedDpi.isNull()) {
    return storedDpi;
  }
  return Dpi(300, 300);
}

int findSameParityNeighborAngle(const std::vector<OrientationDetection::Detection>& scans, int startIndex, int step) {
  const int n = static_cast<int>(scans.size());
  for (int j = startIndex + step; j >= 0 && j < n; j += step) {
    if (scans[j].decided) {
      return scans[j].angle;
    }
  }
  return -1;
}

struct PageScan {
  bool processed = false;
  bool failed = false;
  OrientationDetector::Result detection;
  QSize imageSize;
};

std::set<ImageId> collectSelectedImages(const std::set<PageId>& selection) {
  // Selection is matched by image, so a page selected in the page view (left or
  // right half of a double page) still selects its whole image.
  std::set<ImageId> selectedImages;
  for (const PageId& id : selection) {
    selectedImages.insert(id.imageId());
  }
  return selectedImages;
}

std::optional<std::vector<PageScan>> detectPages(const std::vector<PageInfo>& pages,
                                                 const std::set<ImageId>& selectedImages,
                                                 bool bookRule,
                                                 const TaskStatus& status,
                                                 const std::function<bool(int)>& progress) {
  const int total = static_cast<int>(pages.size());
  std::vector<PageScan> scans(total);

  for (int i = 0; i < total; ++i) {
    status.throwIfCancelled();
    if (progress && !progress(i)) {
      return std::nullopt;
    }

    const PageInfo& page = pages[i];
    if (!bookRule && selectedImages.count(page.imageId()) == 0) {
      continue;
    }

    PageScan& scan = scans[i];
    scan.processed = true;

    QImage image = ImageLoader::load(page.imageId());
    if (image.isNull()) {
      scan.failed = true;
      continue;
    }

    scan.detection = OrientationDetector::detect(image, effectiveDpi(page.metadata().dpi(), image));
    scan.imageSize = image.size();
  }

  status.throwIfCancelled();
  if (progress && !progress(total)) {
    return std::nullopt;
  }

  return scans;
}

std::vector<OrientationDetection::Detection> buildBookRuleInputs(const std::vector<PageInfo>& pages,
                                                                 const std::vector<PageScan>& scans) {
  std::vector<OrientationDetection::Detection> detections(scans.size());
  for (size_t i = 0; i < scans.size(); ++i) {
    if (!scans[i].processed) {
      // In book mode all pages are processed, but guard anyway.
      continue;
    }
    const bool failed = scans[i].failed;
    detections[i].decided = !failed && scans[i].detection.decided;
    detections[i].angle = failed ? 0 : scans[i].detection.angle;
    // Need sizes for all pages, including failed ones, from metadata.
    const QSize size = failed ? pages[i].metadata().size() : scans[i].imageSize;
    detections[i].width = size.width();
    detections[i].height = size.height();
  }
  return detections;
}

std::vector<OrientationDetection::PageResult> resolveWithBookRule(const std::vector<PageInfo>& pages,
                                                                  const std::vector<PageScan>& scans) {
  const std::vector<OrientationDetection::Detection> detections = buildBookRuleInputs(pages, scans);
  const std::vector<OrientationDetection::BookDecision> decisions = OrientationDetection::applyBookRule(detections);

  std::vector<OrientationDetection::PageResult> resolved(scans.size());
  for (size_t i = 0; i < scans.size(); ++i) {
    if (!scans[i].processed) {
      continue;
    }
    if (scans[i].failed) {
      resolved[i] = {OrientationDetection::PageResult::FAILED, 0};
      continue;
    }
    switch (decisions[i].source) {
      case OrientationDetection::BookDecision::DETECTED:
        resolved[i] = {OrientationDetection::PageResult::DETECTED, decisions[i].angle};
        break;
      case OrientationDetection::BookDecision::BOOK_RULE:
        resolved[i] = {OrientationDetection::PageResult::BOOK_RULE, decisions[i].angle};
        break;
      default:
        resolved[i] = {OrientationDetection::PageResult::UNDECIDED, 0};
        break;
    }
  }
  return resolved;
}

std::vector<OrientationDetection::PageResult> resolveDirect(const std::vector<PageScan>& scans) {
  std::vector<OrientationDetection::PageResult> resolved(scans.size());
  for (size_t i = 0; i < scans.size(); ++i) {
    if (!scans[i].processed) {
      continue;
    }
    if (scans[i].failed) {
      resolved[i] = {OrientationDetection::PageResult::FAILED, 0};
    } else if (scans[i].detection.decided) {
      resolved[i] = {OrientationDetection::PageResult::DETECTED, scans[i].detection.angle};
    } else {
      resolved[i] = {OrientationDetection::PageResult::UNDECIDED, 0};
    }
  }
  return resolved;
}

bool hasResolvedAngle(OrientationDetection::PageResult::Status status) {
  return status == OrientationDetection::PageResult::DETECTED || status == OrientationDetection::PageResult::BOOK_RULE;
}

void recordPageStatus(OrientationDetection::Result& result, OrientationDetection::PageResult::Status status) {
  switch (status) {
    case OrientationDetection::PageResult::DETECTED:
      ++result.detected;
      break;
    case OrientationDetection::PageResult::BOOK_RULE:
      ++result.bookRule;
      break;
    case OrientationDetection::PageResult::UNDECIDED:
      ++result.undecided;
      break;
    case OrientationDetection::PageResult::FAILED:
      ++result.failed;
      break;
  }
}

bool applyRotationIfSelected(const std::shared_ptr<Settings>& settings,
                             const std::set<ImageId>& selectedImages,
                             const PageInfo& page,
                             const OrientationDetection::PageResult& pageResult) {
  if (!settings || !hasResolvedAngle(pageResult.status) || selectedImages.count(page.imageId()) == 0) {
    return false;
  }
  const int stored = settings->getRotationFor(page.imageId()).toDegrees();
  settings->applyRotation(page.imageId(), OrthogonalRotation(pageResult.angle));
  return stored != pageResult.angle;
}

}  // namespace

std::vector<OrientationDetection::BookDecision> OrientationDetection::applyBookRule(
    const std::vector<Detection>& scans) {
  const int n = static_cast<int>(scans.size());
  std::vector<BookDecision> out(n);
  for (int i = 0; i < n; ++i) {
    out[i].decided = scans[i].decided;
    out[i].angle = scans[i].angle;
    out[i].source = scans[i].decided ? BookDecision::DETECTED : BookDecision::UNDECIDED;
  }

  const QSize size = bookSize(scans);
  const int bookAngle = majorityAngle(scans, [](size_t) { return true; });

  for (int i = 0; i < n; ++i) {
    if (scans[i].decided) {
      if (bookAngle >= 0 && across(scans[i].angle, bookAngle)) {
        out[i].decided = true;
        out[i].angle = bookAngle;
        out[i].source = BookDecision::BOOK_RULE;
      }
      continue;
    }

    if (!similarSize(QSize(scans[i].width, scans[i].height), size)) {
      continue;
    }

    const int before = findSameParityNeighborAngle(scans, i, -2);
    const int after = findSameParityNeighborAngle(scans, i, 2);

    if (before >= 0 && before == after) {
      out[i].decided = true;
      out[i].angle = before;
      out[i].source = BookDecision::BOOK_RULE;
    } else if (before >= 0 && after >= 0) {
      // Neighbours disagree: leave undecided.
    } else if (bookAngle >= 0) {
      out[i].decided = true;
      out[i].angle = bookAngle;
      out[i].source = BookDecision::BOOK_RULE;
    }
  }

  return out;
}

OrientationDetection::Result OrientationDetection::run(const std::shared_ptr<Settings>& settings,
                                                       const std::vector<PageInfo>& pages,
                                                       const std::set<PageId>& selection,
                                                       bool bookRule,
                                                       const TaskStatus& status,
                                                       const std::function<bool(int)>& progress,
                                                       const PageResultCallback& pageResult) {
  const std::set<ImageId> selectedImages = collectSelectedImages(selection);
  const std::optional<std::vector<PageScan>> scans = detectPages(pages, selectedImages, bookRule, status, progress);
  if (!scans) {
    Result cancelledResult;
    cancelledResult.cancelled = true;
    return cancelledResult;
  }

  const std::vector<PageResult> resolved = bookRule ? resolveWithBookRule(pages, *scans) : resolveDirect(*scans);

  Result result;
  for (size_t i = 0; i < pages.size(); ++i) {
    if (!(*scans)[i].processed) {
      continue;
    }
    const PageInfo& page = pages[i];
    const PageResult& pr = resolved[i];

    recordPageStatus(result, pr.status);
    result.results.emplace_back(page.id(), pr);
    if (pageResult) {
      pageResult(page, pr);
    }
    if (applyRotationIfSelected(settings, selectedImages, page, pr)) {
      ++result.changed;
    }
  }

  result.cancelled = false;
  return result;
}

QString OrientationDetection::summary(const Result& result,
                                      const std::set<PageId>& selection,
                                      bool bookRule,
                                      const std::function<QString(const PageId&)>& pageName) {
  if (result.cancelled) {
    return tr("The detection was canceled. No pages were rotated.");
  }

  const std::set<ImageId> selectedImages = collectSelectedImages(selection);

  int detected = 0;
  int byBookRule = 0;
  QStringList uncertain;
  QStringList unreadable;
  for (const auto& [pageId, pageResult] : result.results) {
    if (selectedImages.find(pageId.imageId()) == selectedImages.end()) {
      continue;
    }
    switch (pageResult.status) {
      case PageResult::DETECTED:
        ++detected;
        break;
      case PageResult::BOOK_RULE:
        ++byBookRule;
        break;
      case PageResult::UNDECIDED:
        uncertain.push_back(pageName(pageId));
        break;
      case PageResult::FAILED:
        unreadable.push_back(pageName(pageId));
        break;
    }
  }

  const int rotated = result.changed;
  const int alreadyCorrect = std::max(0, detected + byBookRule - rotated);

  QString text
      = tr("Orientation detected for %n page(s): %1 rotated, %2 already correct.", nullptr, detected + byBookRule)
            .arg(rotated)
            .arg(alreadyCorrect);
  if (bookRule && byBookRule > 0) {
    text += "\n" + tr("Of these, %n matched their neighbors or the majority.", nullptr, byBookRule);
  }
  // Long lists would make the message taller than the screen; the rest is counted instead. The text
  // for the rest brings its own separator (none before "und" in German), so it is appended, not joined.
  const auto shorten = [&](const QStringList& names) {
    const int maxShown = 10;
    if (names.size() <= maxShown) {
      return names.join(QStringLiteral(", "));
    }
    return names.mid(0, maxShown).join(QStringLiteral(", "))
           + tr(", and %n more", nullptr, static_cast<int>(names.size()) - maxShown);
  };
  if (!uncertain.isEmpty()) {
    text += "\n\n"
            + tr("%n page(s) left unchanged because the orientation is uncertain: %1", nullptr,
                 static_cast<int>(uncertain.size()))
                  .arg(shorten(uncertain));
  }
  if (!unreadable.isEmpty()) {
    text += "\n\n"
            + tr("%n page(s) could not be read: %1", nullptr, static_cast<int>(unreadable.size()))
                  .arg(shorten(unreadable));
  }
  return text;
}

}  // namespace fix_orientation
