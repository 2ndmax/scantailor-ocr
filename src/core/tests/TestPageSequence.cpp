// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <ImageId.h>
#include <PageId.h>
#include <PageInfo.h>
#include <PageSelectionModel.h>
#include <PageSequence.h>

#include <boost/test/unit_test.hpp>
#include <map>
#include <memory>
#include <set>
#include <vector>

namespace Tests {

static PageInfo makePage(const char* path, const int imageIdx) {
  PageInfo info;
  info.setId(PageId(ImageId(path, imageIdx), PageId::SINGLE_PAGE));
  return info;
}

BOOST_AUTO_TEST_SUITE(PageSequenceTestSuite)

BOOST_AUTO_TEST_CASE(select_every_other_goes_both_ways_from_base) {
  PageSequence seq;
  std::vector<PageInfo> pages;
  for (int i = 0; i < 7; ++i) {
    pages.push_back(makePage("/scan", i));
    seq.append(pages.back());
  }

  const std::set<PageId> result = seq.selectEveryOther(pages[3].id());

  BOOST_CHECK_EQUAL(result.size(), 3u);
  for (int i = 1; i < 7; i += 2) {
    BOOST_CHECK(result.count(pages[static_cast<size_t>(i)].id()) == 1);
  }
  BOOST_CHECK(seq.selectEveryOther(makePage("/other", 0).id()).empty());
}

BOOST_AUTO_TEST_CASE(select_this_page_and_following_every_other_from_first) {
  PageSequence seq;
  std::vector<PageInfo> pages;
  for (int i = 0; i < 75; ++i) {
    pages.push_back(makePage("/scan", i));
    seq.append(pages.back());
  }

  const PageId base = pages[0].id();
  const std::set<PageId> result = seq.selectThisPageAndFollowingEveryOther(base);

  BOOST_CHECK_EQUAL(result.size(), 38u);
  for (int i = 0; i < 75; i += 2) {
    BOOST_CHECK(result.count(pages[static_cast<size_t>(i)].id()) == 1);
  }
  for (int i = 1; i < 75; i += 2) {
    BOOST_CHECK(result.count(pages[static_cast<size_t>(i)].id()) == 0);
  }
}

BOOST_AUTO_TEST_CASE(select_this_page_and_following_every_other_from_second) {
  PageSequence seq;
  std::vector<PageInfo> pages;
  for (int i = 0; i < 75; ++i) {
    pages.push_back(makePage("/scan", i));
    seq.append(pages.back());
  }

  const PageId base = pages[1].id();
  const std::set<PageId> result = seq.selectThisPageAndFollowingEveryOther(base);

  BOOST_CHECK_EQUAL(result.size(), 37u);
  for (int i = 1; i < 75; i += 2) {
    BOOST_CHECK(result.count(pages[static_cast<size_t>(i)].id()) == 1);
  }
  for (int i = 0; i < 75; i += 2) {
    BOOST_CHECK(result.count(pages[static_cast<size_t>(i)].id()) == 0);
  }
}

BOOST_AUTO_TEST_CASE(select_this_page_and_following_every_other_partitions_75_pages) {
  PageSequence seq;
  std::vector<PageInfo> pages;
  for (int i = 0; i < 75; ++i) {
    pages.push_back(makePage("/scan", i));
    seq.append(pages.back());
  }

  const std::set<PageId> oddFromFirst = seq.selectThisPageAndFollowingEveryOther(pages[0].id());
  const std::set<PageId> evenFromSecond = seq.selectThisPageAndFollowingEveryOther(pages[1].id());

  for (int i = 0; i < 75; ++i) {
    const bool inOdd = oddFromFirst.count(pages[static_cast<size_t>(i)].id()) != 0;
    const bool inEven = evenFromSecond.count(pages[static_cast<size_t>(i)].id()) != 0;
    BOOST_CHECK(inOdd != inEven);
  }
}

BOOST_AUTO_TEST_CASE(select_every_other_in_subset_goes_both_ways_and_over_gaps) {
  PageSequence seq;
  std::vector<PageInfo> pages;
  for (int i = 0; i < 12; ++i) {
    pages.push_back(makePage("/scan", i));
    seq.append(pages.back());
  }
  // Selected: 0..3 and 7..10 (a gap of three pages), base in the second block.
  std::set<PageId> subset;
  for (int i : {0, 1, 2, 3, 7, 8, 9, 10}) {
    subset.insert(pages[static_cast<size_t>(i)].id());
  }

  // Positions in the subset: 0 1 2 3 | 7 8 9 10 -> 7 is at position 4, so 0, 2, 7, 9.
  const std::set<PageId> result = seq.selectEveryOtherInSubset(pages[7].id(), subset);
  const std::set<PageId> expected = {pages[0].id(), pages[2].id(), pages[7].id(), pages[9].id()};
  BOOST_CHECK(result == expected);

  // The other half of the subset.
  const std::set<PageId> other = seq.selectEveryOtherInSubset(pages[8].id(), subset);
  const std::set<PageId> expectedOther = {pages[1].id(), pages[3].id(), pages[8].id(), pages[10].id()};
  BOOST_CHECK(other == expectedOther);

  // A base outside the subset selects nothing.
  BOOST_CHECK(seq.selectEveryOtherInSubset(pages[5].id(), subset).empty());
}

BOOST_AUTO_TEST_CASE(selection_range_toggle_and_leader_follow_display_order) {
  using Change = PageSelectionModel::Change;
  using Direction = PageSelectionModel::Direction;
  PageSequence pages;
  for (int i = 1; i <= 5; ++i) {
    pages.append(makePage("scan", i));
  }
  const auto id = [&](size_t i) { return pages.pageAt(i).id(); };
  PageSelectionModel model;
  model.reset(pages, false);
  BOOST_CHECK(model.select(id(3), false).notify == Change::NewLeader);
  model.extendTo(id(1));
  BOOST_CHECK(model.selected() == (std::set<PageId>{id(1), id(2), id(3)}));
  BOOST_CHECK(model.leader() == id(1));
  model.select(id(2), true);
  BOOST_CHECK(model.toggle(id(2)).notify == Change::Promoted);
  BOOST_CHECK(model.leader() == id(1));
  BOOST_CHECK(model.neighbour(id(1), Direction::Next, true).id() == id(3));
  BOOST_CHECK(model.neighbour(id(3), Direction::Previous, true).id() == id(1));
  BOOST_CHECK(model.toggle(id(3)).notify == Change::None);
  BOOST_CHECK(model.toggle(id(1)).notify == Change::SameLeader);
  BOOST_CHECK_EQUAL(model.selected().size(), 1u);

  model.extendBy({id(0), id(1)});
  BOOST_CHECK(model.leader() == id(1));
  model.extendBy({id(3), id(4)});
  BOOST_CHECK(model.leader() == id(3));
  model.selectPages({id(0), id(3)}, id(0));
  BOOST_CHECK(model.leader() == id(3));
  BOOST_CHECK(model.selected() == (std::set<PageId>{id(0), id(3)}));
  model.remove({id(3)});
  BOOST_CHECK(model.leader().isNull());
  BOOST_CHECK(model.select(id(3), false).notify == Change::None);
  BOOST_CHECK(model.selected() == std::set<PageId>{id(0)});
}

BOOST_AUTO_TEST_CASE(selection_survives_splitting_and_merging_in_reading_order) {
  const auto scan = makePage("scan", 1);
  const auto other = makePage("scan", 2);
  PageInfo right = scan, left = scan;
  right.setId(PageId(scan.imageId(), PageId::RIGHT_PAGE));
  left.setId(PageId(scan.imageId(), PageId::LEFT_PAGE));
  PageSequence whole, split;
  whole.append(scan);
  whole.append(other);
  split.append(right);
  split.append(left);
  split.append(other);

  PageSelectionModel model;
  model.reset(whole, false);
  model.select(scan.id(), false);
  model.reset(split, true);
  BOOST_CHECK(model.selected() == std::set<PageId>{right.id()});
  BOOST_CHECK(model.leader() == right.id());
  model.reset(whole, true);
  BOOST_CHECK(model.leader() == scan.id());
  model.select(other.id(), true);
  model.reset(split, true);
  BOOST_CHECK(model.selected() == split.selectAll());
  BOOST_CHECK(model.leader() == other.id());
  const auto inserted = makePage("scan", 3);
  BOOST_REQUIRE(model.insert(inserted, AFTER, scan.imageId()));
  BOOST_CHECK(model.entries()[2].id() == inserted.id());
  BOOST_CHECK(!model.insert(inserted, BEFORE, ImageId()));
  model.reset(whole, false);
  BOOST_CHECK(model.selected().empty());
  BOOST_CHECK(model.leader().isNull());
}

BOOST_AUTO_TEST_CASE(navigation_remembers_neighbours_from_before_the_first_reorder) {
  struct Order : PageOrderProvider {
    std::map<PageId, int> rank;
    bool precedes(const PageId& a, bool, const PageId& b, bool) const override { return rank.at(a) < rank.at(b); }
  };
  using Direction = PageSelectionModel::Direction;
  const auto a = makePage("a", 0), b = makePage("b", 0), c = makePage("c", 0);
  auto order = std::make_shared<Order>();
  order->rank = {{a.id(), 1}, {b.id(), 2}, {c.id(), 3}};
  PageSequence pages;
  pages.append(c);
  pages.append(a);
  pages.append(b);
  PageSelectionModel model;
  model.reset(pages, false, order);
  model.sort();
  model.selectPages(pages.selectAll(), b.id());
  order->rank[b.id()] = 4;
  model.update(b, false);
  BOOST_CHECK(model.entries().back().id() == b.id());
  order->rank[b.id()] = 0;
  model.update(b, false);
  BOOST_CHECK(model.entries().front().id() == b.id());
  BOOST_CHECK(model.neighbour(b.id(), Direction::Previous).id() == a.id());
  BOOST_CHECK(model.neighbour(b.id(), Direction::Next).id() == c.id());
  BOOST_CHECK(model.neighbour(b.id(), Direction::Next, true).id() == a.id());
  model.remove({c.id()});
  BOOST_CHECK(model.neighbour(b.id(), Direction::Next).id() == a.id());
  model.select(a.id(), false);
  BOOST_CHECK(model.neighbour(b.id(), Direction::Previous).isNull());
}

BOOST_AUTO_TEST_SUITE_END()

}  // namespace Tests
