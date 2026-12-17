// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_PAGESELECTIONMODEL_H_
#define SCANTAILOR_CORE_PAGESELECTIONMODEL_H_

#include <memory>
#include <optional>
#include <set>
#include <unordered_map>
#include <vector>
#include "BeforeOrAfter.h"
#include "PageOrderProvider.h"
#include "PageSequence.h"

/** Display order and selection for a sequence of pages. Only page IDs survive reordering. */
class PageSelectionModel {
 public:
  struct Entry {
    PageInfo info;
    bool incomplete = false;
    const PageId& id() const { return info.id(); }
  };
  struct Change {
    // Removing a non-leading page from the selection changes its appearance without moving the leader.
    enum Notification { None, NewLeader, SameLeader, Promoted } notify = None;
    std::vector<PageId> changed;
  };
  enum class Direction { Previous, Next };

  void reset(const PageSequence& pages, bool keepSelection, std::shared_ptr<const PageOrderProvider> order = {});
  const std::vector<Entry>& entries() const { return m_pages; }
  std::shared_ptr<const PageOrderProvider> orderProvider() const { return m_order; }
  PageSequence toPageSequence() const;
  PageInfo page(const PageId& id) const;
  PageInfo neighbour(const PageId& id, Direction direction, bool selectedOnly = false) const;

  void setIncomplete(const PageId& id, bool incomplete);
  void sort();
  void update(const PageInfo& page, bool incomplete);
  bool insert(const PageInfo& page, BeforeOrAfter side, const ImageId& reference);
  void remove(const std::set<PageId>& ids);

  const PageId& leader() const { return m_leader; }
  const std::set<PageId>& selected() const { return m_selected; }
  bool isSelected(const PageId& id) const { return m_selected.count(id) != 0; }
  Change select(PageId id, bool keepSelection);
  Change selectPages(const std::set<PageId>& ids, const PageId& preferred);
  Change toggle(PageId id);
  Change extendTo(const PageId& id);
  Change extendBy(const std::vector<PageId>& hits);

 private:
  struct Neighbours {
    PageId page, previous, next;
  };
  void reindex(size_t first = 0);
  size_t insertionIndex(const Entry& page, size_t hint, bool moving) const;
  void add(const PageId& id, Change& change);
  void promote(const PageId& id, Change& change);

  std::vector<Entry> m_pages;
  std::unordered_map<PageId, size_t> m_index;
  std::shared_ptr<const PageOrderProvider> m_order;
  std::optional<Neighbours> m_beforeMove;
  std::set<PageId> m_selected;
  PageId m_leader;
};

#endif
