// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <DeviationProvider.h>
#include <OrderByDeviationProvider.h>

#include <algorithm>
#include <atomic>
#include <boost/test/unit_test.hpp>
#include <cmath>
#include <thread>
#include <vector>

namespace Tests {

BOOST_AUTO_TEST_SUITE(DeviationProviderTestSuite)

namespace {
// Angles around zero, as the deskew step has them. The last one is off by 0.16 degrees.
void addAngles(DeviationProvider<int>& provider) {
  const double angles[] = {0.1, 0.1, 0.1, 0.1, 0.3};
  for (int i = 0; i < 5; ++i) {
    provider.addOrUpdate(i, angles[i]);
  }
}
}  // namespace

BOOST_AUTO_TEST_CASE(test_relative_threshold) {
  DeviationProvider<int> provider;
  addAngles(provider);
  // 1 % of a mean close to zero is no threshold at all.
  BOOST_CHECK(provider.isDeviant(4, 1.5, 1.0));
  BOOST_CHECK(!provider.isDeviant(0, 1.5, 1.0));
}

BOOST_AUTO_TEST_CASE(test_absolute_threshold) {
  DeviationProvider<int> provider;
  provider.setAbsoluteThreshold(true);
  addAngles(provider);
  // Less than one degree off the mean.
  BOOST_CHECK(!provider.isDeviant(4, 1.5, 1.0));
  BOOST_CHECK(provider.isDeviant(4, 1.5, 0.1));
}

BOOST_AUTO_TEST_CASE(test_unchanged_value_does_not_invalidate_statistics) {
  struct ProbeDeviationProvider : DeviationProvider<int> {
    using DeviationProvider<int>::needsUpdate;
  };

  ProbeDeviationProvider provider;
  addAngles(provider);
  BOOST_CHECK_GE(provider.getDeviationValue(0), 0.0);
  BOOST_CHECK(!provider.needsUpdate());

  // Re-adding an identical finite value keeps cached statistics intact.
  provider.addOrUpdate(0, 0.1);
  BOOST_CHECK(!provider.needsUpdate());

  // Identical NaN updates likewise avoid dirtying cached statistics.
  provider.addOrUpdate(99, NAN);
  BOOST_CHECK(provider.needsUpdate());
  BOOST_CHECK_GE(provider.getDeviationValue(0), 0.0);
  BOOST_CHECK(!provider.needsUpdate());
  provider.addOrUpdate(99, NAN);
  BOOST_CHECK(!provider.needsUpdate());

  // A real change still triggers recomputation.
  provider.addOrUpdate(0, 0.2);
  BOOST_CHECK(provider.needsUpdate());
}

BOOST_AUTO_TEST_CASE(test_getDeviationValues_and_snapshot_isolation) {
  DeviationProvider<PageId> provider;
  const std::vector<PageId> pages = {
      PageId(ImageId(QStringLiteral("/p0.tif")), PageId::SINGLE_PAGE),
      PageId(ImageId(QStringLiteral("/p1.tif")), PageId::SINGLE_PAGE),
      PageId(ImageId(QStringLiteral("/p2.tif")), PageId::SINGLE_PAGE),
      PageId(ImageId(QStringLiteral("/p3.tif")), PageId::SINGLE_PAGE),
  };
  provider.addOrUpdate(pages[0], 0.0);
  provider.addOrUpdate(pages[1], 0.0);
  provider.addOrUpdate(pages[2], 0.0);
  provider.addOrUpdate(pages[3], 10.0);  // largest deviation initially

  const auto [d0, d3] = provider.getDeviationValues(pages[0], pages[3]);
  BOOST_CHECK_CLOSE(d0, provider.getDeviationValue(pages[0]), 1e-9);
  BOOST_CHECK_CLOSE(d3, provider.getDeviationValue(pages[3]), 1e-9);
  BOOST_CHECK_GT(d3, d0);

  const OrderByDeviationProvider order(provider);
  const PageOrderProvider::Comparator snap = order.snapshot(pages);

  // Mutate the provider after taking the snapshot so pages[0] becomes the sole outlier.
  provider.addOrUpdate(pages[0], 100.0);
  provider.addOrUpdate(pages[3], 0.0);
  BOOST_CHECK(order.precedes(pages[0], false, pages[3], false));

  // The frozen snapshot must still reflect the state at snapshot() time.
  BOOST_CHECK(snap(pages[3], false, pages[0], false));
  BOOST_CHECK(!snap(pages[0], false, pages[3], false));
  BOOST_CHECK(!snap(pages[3], false, pages[3], false));
  // Incomplete pages still sort after complete ones.
  BOOST_CHECK(snap(pages[0], false, pages[3], true));
  BOOST_CHECK(!snap(pages[3], true, pages[0], false));

  std::vector<PageId> sorted = pages;
  std::sort(sorted.begin(), sorted.end(), [&](const PageId& a, const PageId& b) { return snap(a, false, b, false); });
  BOOST_CHECK(sorted.front() == pages[3]);
}

BOOST_AUTO_TEST_CASE(test_order_by_deviation_snapshot_concurrent_updates) {
  DeviationProvider<PageId> provider;
  std::vector<PageId> pages;
  pages.reserve(32);
  for (int i = 0; i < 32; ++i) {
    pages.emplace_back(ImageId(QStringLiteral("/p%1.tif").arg(i)), PageId::SINGLE_PAGE);
    provider.addOrUpdate(pages.back(), static_cast<double>(i));
  }

  const OrderByDeviationProvider order(provider);
  std::atomic<bool> stop{false};
  std::thread writer([&]() {
    int iter = 0;
    while (!stop.load(std::memory_order_relaxed)) {
      const size_t idx = static_cast<size_t>(iter) % pages.size();
      provider.addOrUpdate(pages[idx], static_cast<double>((iter * 37) % 1000));
      ++iter;
    }
  });

  for (int round = 0; round < 50; ++round) {
    const PageOrderProvider::Comparator snap = order.snapshot(pages);
    std::vector<PageId> sorted = pages;
    std::sort(sorted.begin(), sorted.end(), [&](const PageId& a, const PageId& b) { return snap(a, false, b, false); });
    BOOST_CHECK(std::is_sorted(sorted.begin(), sorted.end(),
                               [&](const PageId& a, const PageId& b) { return snap(a, false, b, false); }));
  }

  stop.store(true, std::memory_order_relaxed);
  writer.join();
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace Tests
