// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "PdfPageOrder.h"

#include <QHash>
#include <QSet>
#include <iterator>
#include <list>

std::vector<PdfPageOrder::Item> PdfPageOrder::merge(const std::vector<Item>& previous,
                                                    const std::vector<QString>& projectOrder) {
  // Stable iterators let each new page follow its project predecessor in constant time.
  const QSet<QString> inProject(projectOrder.begin(), projectOrder.end());
  std::list<Item> order;
  QHash<QString, std::list<Item>::iterator> positions;
  for (const Item& item : previous) {
    if (inProject.contains(item.key) && !positions.contains(item.key)) {
      positions.insert(item.key, order.insert(order.end(), item));
    }
  }

  auto next = order.begin();
  for (const QString& key : projectOrder) {
    auto it = positions.constFind(key);
    if (it == positions.cend()) {
      positions.insert(key, order.insert(next, Item{key, true}));
    } else {
      next = std::next(it.value());
    }
  }
  return {order.begin(), order.end()};
}
