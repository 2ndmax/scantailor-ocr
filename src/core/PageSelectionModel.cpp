// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "PageSelectionModel.h"

#include <algorithm>
#include <utility>

namespace {
bool matchesSelection(const std::set<PageId>& ids, const PageId& id) {
  if (ids.count(id)) {
    return true;
  }
  const auto& image = id.imageId();
  if (id.subPage() != PageId::SINGLE_PAGE) {
    return ids.count(PageId(image)) != 0;
  }
  return ids.count(PageId(image, PageId::LEFT_PAGE)) || ids.count(PageId(image, PageId::RIGHT_PAGE));
}
}  // namespace

void PageSelectionModel::reset(const PageSequence& pages,
                               bool keepSelection,
                               std::shared_ptr<const PageOrderProvider> order) {
  m_order = std::move(order);
  m_beforeMove.reset();
  m_pages.clear();
  m_index.clear();
  m_index.reserve(pages.numPages());
  m_pages.reserve(pages.numPages());
  const auto old = std::exchange(m_selected, {});
  const auto leader = std::exchange(m_leader, {});
  PageId last;
  for (const auto& page : pages) {
    const auto& id = page.id();
    if (!m_index.emplace(id, m_pages.size()).second) {
      continue;
    }
    m_pages.push_back({page});
    // A single selected scan stays a single selection after splitting.
    if (!keepSelection || old.empty() || (old.size() == 1 && !m_selected.empty()) || !matchesSelection(old, id)) {
      continue;
    }
    m_selected.insert(id);
    last = id;
    if (id == leader || (m_leader.isNull() && id.imageId() == leader.imageId())) {
      m_leader = id;
    }
  }
  if (m_leader.isNull()) {
    m_leader = last;
  }
}

PageSequence PageSelectionModel::toPageSequence() const {
  PageSequence pages;
  for (const auto& entry : m_pages) {
    pages.append(entry.info);
  }
  return pages;
}

PageInfo PageSelectionModel::page(const PageId& id) const {
  const auto it = m_index.find(id);
  return it == m_index.end() ? PageInfo() : m_pages[it->second].info;
}

PageInfo PageSelectionModel::neighbour(const PageId& id, Direction direction, bool selectedOnly) const {
  const bool forward = direction == Direction::Next;
  const auto pos = m_index.find(id);
  if (pos == m_index.end()) {
    return {};
  }
  if (!selectedOnly && m_beforeMove && m_beforeMove->page == id) {
    // An empty ID marks the original end of the sequence. A removed neighbour falls back to current order.
    const auto& old = forward ? m_beforeMove->next : m_beforeMove->previous;
    if (old.isNull() || m_index.count(old)) {
      return page(old);
    }
  }
  size_t i = pos->second;
  while (forward ? i + 1 < m_pages.size() : i > 0) {
    i = forward ? i + 1 : i - 1;
    if (!selectedOnly || isSelected(m_pages[i].id())) {
      return m_pages[i].info;
    }
  }
  return {};
}

void PageSelectionModel::reindex(size_t first) {
  for (size_t i = first; i < m_pages.size(); ++i) {
    m_index[m_pages[i].id()] = i;
  }
}

void PageSelectionModel::setIncomplete(const PageId& id, bool incomplete) {
  m_pages[m_index.at(id)].incomplete = incomplete;
}

void PageSelectionModel::sort() {
  m_beforeMove.reset();
  if (!m_order) {
    return;
  }
  // Workers can change the underlying settings during a sort. Compare a single snapshot.
  std::vector<PageId> ids;
  ids.reserve(m_pages.size());
  for (const auto& entry : m_pages) {
    ids.push_back(entry.id());
  }
  const auto precedes = m_order->snapshot(ids);
  std::stable_sort(m_pages.begin(), m_pages.end(), [&](const Entry& a, const Entry& b) {
    return precedes(a.id(), a.incomplete, b.id(), b.incomplete);
  });
  reindex();
}

size_t PageSelectionModel::insertionIndex(const Entry& page, size_t hint, bool moving) const {
  if (!m_order) {
    return hint;
  }
  const auto precedes
      = [&](const Entry& a, const Entry& b) { return m_order->precedes(a.id(), a.incomplete, b.id(), b.incomplete); };
  // Keep the hint among ties. When moving, skip the page itself.
  size_t pos = hint;
  while (pos > 0 && precedes(page, m_pages[pos - 1])) {
    --pos;
  }
  if (pos < hint) {
    return pos;
  }
  const size_t offset = moving ? 1 : 0;
  while (pos + offset < m_pages.size() && precedes(m_pages[pos + offset], page)) {
    ++pos;
  }
  return pos;
}

void PageSelectionModel::update(const PageInfo& page, bool incomplete) {
  const auto index = m_index.at(page.id());
  m_pages[index] = {page, incomplete};
  const auto dest = insertionIndex(m_pages[index], index, true);
  if (index == dest) {
    return;
  }
  // Repeated edits of one page should still navigate from the position before the first edit.
  if (!m_beforeMove || m_beforeMove->page != page.id()) {
    m_beforeMove = Neighbours{page.id(), index ? m_pages[index - 1].id() : PageId(),
                              index + 1 < m_pages.size() ? m_pages[index + 1].id() : PageId()};
  }
  const auto start = m_pages.begin();
  if (dest < index) {
    std::rotate(start + dest, start + index, start + index + 1);
  } else {
    std::rotate(start + index, start + index + 1, start + dest + 1);
  }
  reindex(std::min(index, dest));
}

bool PageSelectionModel::insert(const PageInfo& page, BeforeOrAfter side, const ImageId& reference) {
  if (m_index.count(page.id())) {
    return false;
  }
  auto it = m_pages.end();
  if (side != BEFORE || !reference.isNull()) {
    it = std::find_if(m_pages.begin(), m_pages.end(),
                      [&](const Entry& entry) { return entry.info.imageId() == reference; });
    if (it == m_pages.end()) {
      return false;
    }
    if (side == AFTER) {
      ++it;
      // In document order both halves of a scan belong together.
      while (!m_order && it != m_pages.end() && it->info.imageId() == reference) {
        ++it;
      }
    }
  }
  const Entry entry{page, true};
  const auto index = insertionIndex(entry, it - m_pages.begin(), false);
  m_pages.insert(m_pages.begin() + index, entry);
  reindex(index);
  return true;
}

void PageSelectionModel::remove(const std::set<PageId>& ids) {
  const auto end = std::remove_if(m_pages.begin(), m_pages.end(), [&](const Entry& page) {
    if (!ids.count(page.id())) {
      return false;
    }
    m_selected.erase(page.id());
    m_index.erase(page.id());
    if (page.id() == m_leader) {
      m_leader = {};
    }
    if (m_beforeMove && page.id() == m_beforeMove->page) {
      m_beforeMove.reset();
    }
    return true;
  });
  m_pages.erase(end, m_pages.end());
  reindex();
}

void PageSelectionModel::add(const PageId& id, Change& change) {
  if (m_selected.insert(id).second) {
    change.changed.push_back(id);
  }
}

void PageSelectionModel::promote(const PageId& id, Change& change) {
  if (id == m_leader) {
    change.notify = Change::SameLeader;
    return;
  }
  if (m_beforeMove && m_beforeMove->page != id) {
    m_beforeMove.reset();
  }
  if (isSelected(m_leader)) {
    change.changed.push_back(m_leader);
  }
  m_leader = id;
  m_selected.insert(id);
  change.changed.push_back(id);
  change.notify = Change::NewLeader;
}

PageSelectionModel::Change PageSelectionModel::select(PageId id, bool keepSelection) {
  if (!m_index.count(id)) {
    return {};
  }
  Change change;
  if (!keepSelection) {
    for (const auto& selected : m_selected) {
      if (selected != id) {
        change.changed.push_back(selected);
      }
    }
    m_selected.clear();
    m_selected.insert(id);
  }
  promote(id, change);
  return change;
}

PageSelectionModel::Change PageSelectionModel::selectPages(const std::set<PageId>& ids, const PageId& preferred) {
  const PageId leader = ids.count(m_leader) ? m_leader : preferred;
  if (!ids.count(leader) || !m_index.count(leader)) {
    return {};
  }
  Change change;
  for (auto it = m_selected.begin(); it != m_selected.end();) {
    if (ids.count(*it)) {
      ++it;
    } else {
      change.changed.push_back(*it);
      it = m_selected.erase(it);
    }
  }
  for (const auto& id : ids) {
    if (id != leader && m_index.count(id)) {
      add(id, change);
    }
  }
  promote(leader, change);
  return change;
}

PageSelectionModel::Change PageSelectionModel::toggle(PageId id) {
  const auto it = m_index.find(id);
  if (it == m_index.end()) {
    return {};
  }
  Change change;
  if (!isSelected(id) || m_selected.size() == 1) {
    promote(id, change);
    return change;
  }
  m_selected.erase(id);
  change.changed.push_back(id);
  if (id != m_leader) {
    return change;
  }

  // Prefer the preceding page when two remaining pages are equally close.
  const auto i = it->second;
  for (size_t d = 1; d < m_pages.size(); ++d) {
    if (d <= i && isSelected(m_pages[i - d].id())) {
      promote(m_pages[i - d].id(), change);
      break;
    }
    if (i + d < m_pages.size() && isSelected(m_pages[i + d].id())) {
      promote(m_pages[i + d].id(), change);
      break;
    }
  }
  change.notify = Change::Promoted;
  return change;
}

PageSelectionModel::Change PageSelectionModel::extendTo(const PageId& id) {
  if (m_leader.isNull()) {
    return select(id, false);
  }
  if (id == m_leader || !m_index.count(id)) {
    return {};
  }
  const auto from = m_index.at(m_leader);
  const auto to = m_index.at(id);
  Change change;
  for (size_t i = std::min(from, to) + 1; i < std::max(from, to); ++i) {
    add(m_pages[i].id(), change);
  }
  promote(id, change);
  return change;
}

PageSelectionModel::Change PageSelectionModel::extendBy(const std::vector<PageId>& hits) {
  Change change;
  PageId leader;
  for (const auto& id : hits) {
    if (!m_index.count(id)) {
      continue;
    }
    if (leader.isNull() || id == m_leader) {
      leader = id;
    }
  }
  if (!leader.isNull()) {
    for (const auto& id : hits) {
      if (id != leader && m_index.count(id)) {
        add(id, change);
      }
    }
    promote(leader, change);
  }
  return change;
}
