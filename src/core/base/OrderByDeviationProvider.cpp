// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OrderByDeviationProvider.h"

#include <span>

OrderByDeviationProvider::OrderByDeviationProvider(const DeviationProvider<PageId>& deviationProvider)
    : m_deviationProvider(&deviationProvider) {}

bool OrderByDeviationProvider::precedes(const PageId& lhsPage,
                                        bool lhsIncomplete,
                                        const PageId& rhsPage,
                                        bool rhsIncomplete) const {
  if (lhsIncomplete != rhsIncomplete) {
    // Pages we don't have a deviation value for yet go to the back.
    return rhsIncomplete;
  }
  const auto [lhsDev, rhsDev] = m_deviationProvider->getDeviationValues(lhsPage, rhsPage);
  return (lhsDev > rhsDev);
}

PageOrderProvider::Comparator OrderByDeviationProvider::snapshot(std::span<const PageId> pages) const {
  auto values
      = std::make_shared<std::unordered_map<PageId, double>>(m_deviationProvider->snapshotDeviationValues(pages));
  const DeviationProvider<PageId>* provider = m_deviationProvider;
  return [values, provider](const PageId& lhsPage, const bool lhsIncomplete, const PageId& rhsPage,
                            const bool rhsIncomplete) {
    if (lhsIncomplete != rhsIncomplete) {
      // Pages we don't have a deviation value for yet go to the back.
      return rhsIncomplete;
    }
    const auto valueAt = [&](const PageId& page) {
      const auto it = values->find(page);
      return (it != values->end()) ? it->second : provider->getDeviationValue(page);
    };
    return (valueAt(lhsPage) > valueAt(rhsPage));
  };
}
