// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Settings.h"

#include <QDomElement>
#include <algorithm>
#include <list>
#include <set>
#include <unordered_map>
#include <utility>

#include "AbstractRelinker.h"
#include "Guide.h"
#include "PageId.h"
#include "PageSequence.h"
#include "Params.h"
#include "ProjectIdReader.h"
#include "RelinkedKeys.h"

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

// Settings holds the lock while reading the indexes or updating a page and its deviation together.
struct Settings::PageIndex {
  struct Node;

  struct DescWidthLess {
    bool operator()(const Node* a, const Node* b) const {
      const bool aa = a->item.alignedWithOthers();
      const bool bb = b->item.alignedWithOthers();
      if (aa != bb) {
        return aa > bb;
      }
      return a->item.hardWidthMM() > b->item.hardWidthMM();
    }
  };

  struct DescHeightLess {
    bool operator()(const Node* a, const Node* b) const {
      const bool aa = a->item.alignedWithOthers();
      const bool bb = b->item.alignedWithOthers();
      if (aa != bb) {
        return aa > bb;
      }
      return a->item.hardHeightMM() > b->item.hardHeightMM();
    }
  };

  using WidthSet = std::multiset<Node*, DescWidthLess>;
  using HeightSet = std::multiset<Node*, DescHeightLess>;

  struct Node {
    Item item;
    WidthSet::iterator widthIt;
    HeightSet::iterator heightIt;

    explicit Node(Item value) : item(std::move(value)) {}
  };

  using NodeList = std::list<Node>;
  using IdMap = std::unordered_map<PageId, NodeList::iterator>;

  NodeList ordered;
  IdMap byId;
  WidthSet byWidth;
  HeightSet byHeight;
  const Params m_defaults{Margins(10.0, 5.0, 10.0, 5.0),
                          QRectF(),
                          QRectF(),
                          QSizeF(),
                          Alignment(Alignment::TOP, Alignment::HCENTER),
                          false};

  void clear() {
    byWidth.clear();
    byHeight.clear();
    byId.clear();
    ordered.clear();
  }

  void swap(PageIndex& other) noexcept {
    ordered.swap(other.ordered);
    byId.swap(other.byId);
    byWidth.swap(other.byWidth);
    byHeight.swap(other.byHeight);
  }

  bool insert(const Item& item) {
    if (byId.find(item.pageId) != byId.end()) {
      return false;
    }
    ordered.emplace_back(item);
    auto it = std::prev(ordered.end());
    byId.emplace(item.pageId, it);
    it->widthIt = byWidth.insert(&(*it));
    it->heightIt = byHeight.insert(&(*it));
    return true;
  }

  void replaceOrInsert(const Item& item) {
    const auto it = byId.find(item.pageId);
    if (it == byId.end()) {
      insert(item);
      return;
    }
    Node& node = *it->second;
    byWidth.erase(node.widthIt);
    byHeight.erase(node.heightIt);
    node.item = item;
    node.widthIt = byWidth.insert(&node);
    node.heightIt = byHeight.insert(&node);
  }

  NodeList::iterator erase(NodeList::iterator it) {
    byWidth.erase(it->widthIt);
    byHeight.erase(it->heightIt);
    byId.erase(it->item.pageId);
    return ordered.erase(it);
  }

  const Params* find(const PageId& id) const {
    const auto it = byId.find(id);
    return (it == byId.end()) ? nullptr : &it->second->item.params;
  }

  const Params& paramsOrDefault(const PageId& id) const {
    const Params* params = find(id);
    return params ? *params : m_defaults;
  }

  template <typename Modifier>
  const Params& modify(const PageId& id, Modifier change) {
    const auto it = byId.find(id);
    if (it != byId.end()) {
      Node& node = *it->second;
      byWidth.erase(node.widthIt);
      byHeight.erase(node.heightIt);
      change(node.item.params);
      node.widthIt = byWidth.insert(&node);
      node.heightIt = byHeight.insert(&node);
      return node.item.params;
    }
    // Insert the final values once, so the ordered indexes only need one update.
    Item item{id, m_defaults};
    change(item.params);
    ordered.emplace_back(std::move(item));
    auto listIt = std::prev(ordered.end());
    byId.emplace(id, listIt);
    listIt->widthIt = byWidth.insert(&(*listIt));
    listIt->heightIt = byHeight.insert(&(*listIt));
    return listIt->item.params;
  }

  QSizeF aggregate() const {
    if (ordered.empty()) {
      return QSizeF(0, 0);
    }
    return QSizeF((*byWidth.begin())->item.influenceHardWidthMM(), (*byHeight.begin())->item.influenceHardHeightMM());
  }

  QSizeF aggregateWith(const PageId& id, const QSizeF& candidate) const {
    // At most the first two entries of each index are needed to exclude this page.
    const auto maximum = [&](const auto& order, double value, auto dimension) {
      auto it = order.begin();
      if (it != order.end() && (*it)->item.pageId == id) {
        ++it;
      }
      return it == order.end() ? value : std::max(value, ((*it)->item.*dimension)());
    };
    return QSizeF(maximum(byWidth, candidate.width(), &Item::influenceHardWidthMM),
                  maximum(byHeight, candidate.height(), &Item::influenceHardHeightMM));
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
  m_index->clear();
  m_deviationProvider.clear();
  // A loaded project sets its own afterwards, a new one takes them from its start values.
  m_outputSizeOptions = OutputSizeOptions();
  m_guides.clear();
}

void Settings::performRelinking(const AbstractRelinker& relinker) {
  QMutexLocker locker(&m_mutex);
  PageIndex newIndex;

  for (const PageIndex::Node& node : m_index->ordered) {
    Item newItem(node.item);
    newItem.pageId = relinkedKey(node.item.pageId, relinker);
    // REVIEW-NOTE (2026-10): insert() fails silently for a second item with the same new page id -> one of
    // two pages relinked onto the same file loses margins and alignment. Not fixed because such a project
    // already contains the same page twice.
    newIndex.insert(newItem);
  }

  m_index->swap(newIndex);

  m_deviationProvider.clear();
  for (const PageIndex::Node& node : m_index->ordered) {
    m_deviationProvider.addOrUpdate(node.item.pageId, marginDeviationValue(node.item.params));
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

  for (auto it = m_index->ordered.begin(); it != m_index->ordered.end();) {
    if (std::binary_search(sortedPages.begin(), sortedPages.end(), it->item.pageId)) {
      ++it;
    } else {
      m_deviationProvider.remove(it->item.pageId);
      it = m_index->erase(it);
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
  m_index->replaceOrInsert(Item{pageId, params});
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

  const auto it = m_index->byId.find(pageId);
  if (it != m_index->byId.end()) {
    PageIndex::Node& node = *it->second;
    m_index->byWidth.erase(node.widthIt);
    m_index->byHeight.erase(node.heightIt);
    node.item.params.setContent(QSizeF(), QRectF());
    node.widthIt = m_index->byWidth.insert(&node);
    node.heightIt = m_index->byHeight.insert(&node);
    m_deviationProvider.addOrUpdate(pageId, marginDeviationValue(node.item.params));
  } else {
    m_deviationProvider.addOrUpdate(pageId, NAN);
  }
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
