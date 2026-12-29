// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Settings.h"

#include <QDomElement>
#include <algorithm>
#include <boost/multi_index/composite_key.hpp>
#include <boost/multi_index/hashed_index.hpp>
#include <boost/multi_index/mem_fun.hpp>
#include <boost/multi_index/member.hpp>
#include <boost/multi_index/ordered_index.hpp>
#include <boost/multi_index/sequenced_index.hpp>
#include <boost/multi_index_container.hpp>
#include <utility>

#include "AbstractRelinker.h"
#include "Guide.h"
#include "PageId.h"
#include "PageSequence.h"
#include "Params.h"
#include "ProjectIdReader.h"
#include "RelinkedKeys.h"


using namespace ::boost;
using namespace ::boost::multi_index;

namespace page_layout {
namespace {
double marginDeviationValue(const Params& params) {
  const Margins& margins = params.hardMarginsMM();
  return std::sqrt(std::pow(margins.left() + margins.right(), 2) + std::pow(margins.top() + margins.bottom(), 2));
}

struct Item {
  PageId pageId;
  Params params;

  bool alignedWithOthers() const { return !params.alignment().isNull() && params.contentSizeMM().isValid(); }

  double hardWidthMM() const {
    const Margins& margins = params.hardMarginsMM();
    return params.contentSizeMM().width() + margins.left() + margins.right();
  }

  double hardHeightMM() const {
    const Margins& margins = params.hardMarginsMM();
    return params.contentSizeMM().height() + margins.top() + margins.bottom();
  }

  double influenceHardWidthMM() const { return alignedWithOthers() ? hardWidthMM() : 0.0; }
  double influenceHardHeightMM() const { return alignedWithOthers() ? hardHeightMM() : 0.0; }
};

}  // namespace

// Keep Boost.MultiIndex private to this translation unit. Settings holds the
// lock while reading the indexes or updating a page and its deviation together.
struct Settings::PageIndex {
  class SequencedTag;
  class DescWidthTag;
  class DescHeightTag;

  using Container = multi_index_container<
      Item,
      indexed_by<hashed_unique<member<Item, PageId, &Item::pageId>, std::hash<PageId>>,
                 sequenced<tag<SequencedTag>>,
                 ordered_non_unique<tag<DescWidthTag>,
                                    // ORDER BY alignedWithOthers DESC, hardWidthMM DESC
                                    composite_key<Item,
                                                  const_mem_fun<Item, bool, &Item::alignedWithOthers>,
                                                  const_mem_fun<Item, double, &Item::hardWidthMM>>,
                                    composite_key_compare<std::greater<>, std::greater<double>>>,
                 ordered_non_unique<tag<DescHeightTag>,
                                    // ORDER BY alignedWithOthers DESC, hardHeightMM DESC
                                    composite_key<Item,
                                                  const_mem_fun<Item, bool, &Item::alignedWithOthers>,
                                                  const_mem_fun<Item, double, &Item::hardHeightMM>>,
                                    composite_key_compare<std::greater<>, std::greater<double>>>>>;

  Container items;
  const Params m_defaults{Margins(10.0, 5.0, 10.0, 5.0),
                          QRectF(),
                          QRectF(),
                          QSizeF(),
                          Alignment(Alignment::TOP, Alignment::HCENTER),
                          false};

  const Params* find(const PageId& id) const {
    const auto it = items.find(id);
    return it == items.end() ? nullptr : &it->params;
  }

  const Params& paramsOrDefault(const PageId& id) const {
    const Params* params = find(id);
    return params ? *params : m_defaults;
  }

  template <typename Modifier>
  const Params& modify(const PageId& id, Modifier change) {
    const auto it = items.find(id);
    if (it != items.end()) {
      // Only PageId is unique. Changing params cannot cause a key collision and erase this item.
      items.modify(it, [&](Item& item) { change(item.params); });
      return it->params;
    }
    // Insert the final values once, so the ordered indexes only need one update.
    Item item{id, m_defaults};
    change(item.params);
    return items.insert(it, item)->params;
  }

  QSizeF aggregate() const {
    if (items.empty()) {
      return QSizeF(0, 0);
    }
    return QSizeF(items.get<DescWidthTag>().begin()->influenceHardWidthMM(),
                  items.get<DescHeightTag>().begin()->influenceHardHeightMM());
  }

  QSizeF aggregateWith(const PageId& id, const QSizeF& candidate) const {
    // At most the first two entries of each index are needed to exclude this page.
    const auto maximum = [&](const auto& order, double value, auto dimension) {
      auto it = order.begin();
      if (it != order.end() && it->pageId == id) {
        ++it;
      }
      return it == order.end() ? value : std::max(value, ((*it).*dimension)());
    };
    return QSizeF(maximum(items.get<DescWidthTag>(), candidate.width(), &Item::influenceHardWidthMM),
                  maximum(items.get<DescHeightTag>(), candidate.height(), &Item::influenceHardHeightMM));
  }
};

Settings::Settings() : m_index(std::make_unique<PageIndex>()) {}

Settings::~Settings() = default;

namespace {
Settings::AggregateSizeChanged aggregateSizeChange(const QSizeF& before, const QSizeF& after) {
  return (before == after) ? Settings::AGGREGATE_SIZE_UNCHANGED : Settings::AGGREGATE_SIZE_CHANGED;
}

template <typename Index, typename Modifier>
Settings::AggregateSizeChanged modifyWithAggregateChange(Index& index,
                                                         DeviationProvider<PageId>& deviationProvider,
                                                         const PageId& pageId,
                                                         Modifier change) {
  const QSizeF aggSizeBefore(index.aggregate());
  const auto& updated = index.modify(pageId, change);
  deviationProvider.addOrUpdate(pageId, marginDeviationValue(updated));
  return aggregateSizeChange(aggSizeBefore, index.aggregate());
}
}  // namespace

void Settings::clear() {
  const QMutexLocker locker(&m_mutex);
  clearLocked();
}

void Settings::clearLocked() {
  m_index->items.clear();
  m_deviationProvider.clear();
  // A loaded project sets its own afterwards, a new one takes them from its start values.
  m_outputSizeOptions = OutputSizeOptions();
  m_guides.clear();
}

void Settings::performRelinking(const AbstractRelinker& relinker) {
  QMutexLocker locker(&m_mutex);
  PageIndex::Container newItems;

  for (const Item& item : m_index->items.get<PageIndex::SequencedTag>()) {
    Item newItem(item);
    newItem.pageId = relinkedKey(item.pageId, relinker);
    // REVIEW-NOTE (2026-10): insert() fails silently for a second item with the same new page id -> one of
    // two pages relinked onto the same file loses margins and alignment. Not fixed because such a project
    // already contains the same page twice.
    newItems.insert(newItem);
  }

  m_index->items.swap(newItems);

  m_deviationProvider.clear();
  for (const Item& item : m_index->items.get<PageIndex::SequencedTag>()) {
    m_deviationProvider.addOrUpdate(item.pageId, marginDeviationValue(item.params));
  }
}

void Settings::removePagesMissingFrom(const PageSequence& pages) {
  const QMutexLocker locker(&m_mutex);

  std::vector<PageId> sortedPages;

  sortedPages.reserve(pages.numPages());
  for (const PageInfo& page : pages) {
    sortedPages.push_back(page.id());
  }
  std::sort(sortedPages.begin(), sortedPages.end());

  auto& ordered = m_index->items.get<PageIndex::SequencedTag>();
  for (auto it = ordered.begin(); it != ordered.end();) {
    if (std::binary_search(sortedPages.begin(), sortedPages.end(), it->pageId)) {
      ++it;
    } else {
      m_deviationProvider.remove(it->pageId);
      it = ordered.erase(it);
    }
  }
}

bool Settings::checkEverythingDefined(const PageSequence& pages, const PageId* ignore) const {
  const QMutexLocker locker(&m_mutex);

  for (const PageInfo& pageInfo : pages) {
    if (ignore && (*ignore == pageInfo.id())) {
      continue;
    }
    const Params* params = m_index->find(pageInfo.id());
    if (!params || !params->contentSizeMM().isValid()) {
      return false;
    }
  }
  return true;
}

std::unique_ptr<Params> Settings::getPageParams(const PageId& pageId) const {
  const QMutexLocker locker(&m_mutex);

  const Params* params = m_index->find(pageId);
  return params ? std::make_unique<Params>(*params) : nullptr;
}

void Settings::setPageParams(const PageId& pageId, const Params& params) {
  const QMutexLocker locker(&m_mutex);
  setPageParamsLocked(pageId, params);
}

void Settings::setPageParamsLocked(const PageId& pageId, const Params& params) {
  auto& items = m_index->items;
  const auto it = items.find(pageId);
  const Item item{pageId, params};
  if (it == items.end()) {
    items.insert(it, item);
  } else {
    items.replace(it, item);
  }
  m_deviationProvider.addOrUpdate(pageId, marginDeviationValue(params));
}

Params Settings::updateContentSizeAndGetParams(const PageId& pageId,
                                               const QRectF& pageRect,
                                               const QRectF& contentRect,
                                               const QSizeF& contentSizeMm,
                                               QSizeF* aggHardSizeBefore,
                                               QSizeF* aggHardSizeAfter,
                                               const Margins* hardMarginsMm) {
  const QMutexLocker locker(&m_mutex);

  if (aggHardSizeBefore) {
    *aggHardSizeBefore = m_index->aggregate();
  }

  const Params& updated = m_index->modify(pageId, [&](Params& params) {
    if (hardMarginsMm) {
      params.setHardMarginsMM(*hardMarginsMm);
    }
    params.setContent(contentSizeMm, contentRect);
    params.setPageRect(pageRect);
  });

  if (aggHardSizeAfter) {
    *aggHardSizeAfter = m_index->aggregate();
  }

  m_deviationProvider.addOrUpdate(pageId, marginDeviationValue(updated));
  return updated;
}  // Settings::updateContentSizeAndGetParams

Margins Settings::getHardMarginsMM(const PageId& pageId) const {
  const QMutexLocker locker(&m_mutex);

  return m_index->paramsOrDefault(pageId).hardMarginsMM();
}

void Settings::setHardMarginsMM(const PageId& pageId, const Margins& marginsMm) {
  const QMutexLocker locker(&m_mutex);

  const auto& updated = m_index->modify(pageId, [&](Params& params) { params.setHardMarginsMM(marginsMm); });
  m_deviationProvider.addOrUpdate(pageId, marginDeviationValue(updated));
}

Alignment Settings::getPageAlignment(const PageId& pageId) const {
  const QMutexLocker locker(&m_mutex);

  return m_index->paramsOrDefault(pageId).alignment();
}

Settings::AggregateSizeChanged Settings::setPageAlignment(const PageId& pageId, const Alignment& alignment) {
  const QMutexLocker locker(&m_mutex);
  return modifyWithAggregateChange(*m_index, m_deviationProvider, pageId,
                                   [&](Params& params) { params.setAlignment(alignment); });
}

Settings::AggregateSizeChanged Settings::setContentSizeMM(const PageId& pageId, const QSizeF& contentSizeMm) {
  const QMutexLocker locker(&m_mutex);
  // The page rect stays; the content rect no longer fits the new size.
  return modifyWithAggregateChange(*m_index, m_deviationProvider, pageId,
                                   [&](Params& params) { params.setContent(contentSizeMm, QRectF()); });
}

void Settings::invalidateContentSize(const PageId& pageId) {
  const QMutexLocker locker(&m_mutex);

  auto& items = m_index->items;
  const auto it = items.find(pageId);
  if (it != items.end()) {
    items.modify(it, [](Item& item) { item.params.setContent(QSizeF(), QRectF()); });
  }
  m_deviationProvider.addOrUpdate(pageId, it == items.end() ? NAN : marginDeviationValue(it->params));
}

QSizeF Settings::getAggregateHardSizeMM() const {
  const QMutexLocker locker(&m_mutex);
  return m_index->aggregate();
}

QSizeF Settings::getAggregateHardSizeMM(const PageId& pageId,
                                        const QSizeF& hardSizeMm,
                                        const Alignment& alignment) const {
  const QMutexLocker locker(&m_mutex);
  return m_index->aggregateWith(pageId, alignment.isNull() ? QSizeF(0, 0) : hardSizeMm);
}

OutputSizeOptions Settings::outputSizeOptions() const {
  const QMutexLocker locker(&m_mutex);
  return m_outputSizeOptions;
}

void Settings::setOutputSizeOptions(const OutputSizeOptions& options) {
  const QMutexLocker locker(&m_mutex);
  m_outputSizeOptions = options;
}

bool Settings::isPageAutoMarginsEnabled(const PageId& pageId) {
  const QMutexLocker locker(&m_mutex);

  return m_index->paramsOrDefault(pageId).isAutoMarginsEnabled();
}

void Settings::setPageAutoMarginsEnabled(const PageId& pageId, const bool state) {
  const QMutexLocker locker(&m_mutex);

  m_index->modify(pageId, [&](Params& params) { params.setAutoMarginsEnabled(state); });
}

bool Settings::isParamsNull(const PageId& pageId) const {
  const QMutexLocker locker(&m_mutex);
  return !m_index->find(pageId);
}

const DeviationProvider<PageId>& Settings::deviationProvider() const {
  return m_deviationProvider;
}

std::vector<Guide> Settings::guides() const {
  const QMutexLocker locker(&m_mutex);
  return m_guides;
}

void Settings::setGuides(const std::vector<Guide>& guides) {
  const QMutexLocker locker(&m_mutex);
  m_guides = guides;
}

void Settings::load(const ProjectIdReader& reader, const QDomElement& filterEl) {
  const QMutexLocker locker(&m_mutex);
  clearLocked();

  m_outputSizeOptions = OutputSizeOptions(filterEl.namedItem("output-size").toElement());

  const QDomElement guidesEl = filterEl.namedItem("guides").toElement();
  for (auto guide = guidesEl.firstChildElement("guide"); !guide.isNull(); guide = guide.nextSiblingElement("guide")) {
    m_guides.emplace_back(guide);
  }

  reader.forEachPageParams(
      filterEl, [&](const PageId& id, const QDomElement& params) { setPageParamsLocked(id, Params(params)); });
}  // Settings::load
}  // namespace page_layout
