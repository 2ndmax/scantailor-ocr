// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#pragma once

#include <type_traits>

#include "ApplyScopeDialog.h"
#include "ConnectionManager.h"
#include "FilterOptionsWidget.h"
#include "PageSelectionAccessor.h"

class PageOptionsWidget : public FilterOptionsWidget {
 protected:
  explicit PageOptionsWidget(const PageSelectionAccessor& accessor) : m_pageSelectionAccessor(accessor) {}

  virtual void setupUiConnections() = 0;

  void invalidateThumbnails(const std::set<PageId>& pages) {
    if (pages.size() > 1) {
      emit invalidateAllThumbnails();
    } else if (!pages.empty()) {
      emit invalidateThumbnail(*pages.begin());
    }
  }

  template <typename Dialog, typename... Args>
  Dialog* createPageDialog(Args&&... args) {
    auto* dialog = new Dialog(this, m_pageId, m_pageSelectionAccessor, std::forward<Args>(args)...);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    return dialog;
  }

  template <typename Dialog, typename... Args, typename Receiver, typename Slot>
  void showPageDialog(void (Dialog::*signal)(Args...), Receiver* receiver, Slot slot, const QString& title = {}) {
    auto* dialog = createPageDialog<Dialog>();
    if (!title.isEmpty()) {
      dialog->setWindowTitle(title);
    }
    connect(dialog, signal, receiver, slot);
    dialog->show();
  }

  template <typename Receiver, typename Slot>
  ApplyScopeDialog* showApplyScopeDialog(const ApplyScopeDialog::Config& config, Receiver* receiver, Slot slot) {
    auto* dialog = createPageDialog<ApplyScopeDialog>(config);
    connect(dialog, &ApplyScopeDialog::applied, receiver, slot);
    dialog->show();
    return dialog;
  }

  template <typename OnApplied>
  ApplyScopeDialog* showApplyScopeDialog(const ApplyScopeDialog::Config& config, OnApplied&& onApplied) {
    auto* dialog = createPageDialog<ApplyScopeDialog>(config);
    if constexpr (std::is_invocable_v<OnApplied, const std::set<PageId>&, const ApplyScopeDialog&>) {
      connect(dialog, &ApplyScopeDialog::applied, this,
              [onApplied = std::forward<OnApplied>(onApplied), dialog](const std::set<PageId>& pages) {
                onApplied(pages, *dialog);
              });
    } else {
      connect(dialog, &ApplyScopeDialog::applied, this, std::forward<OnApplied>(onApplied));
    }
    dialog->show();
    return dialog;
  }

  PageSelectionAccessor m_pageSelectionAccessor;
  PageId m_pageId;
  ConnectionManager m_links{[this] { setupUiConnections(); }};
};
