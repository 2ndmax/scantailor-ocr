#pragma once

#include <QDoubleSpinBox>
#include <QToolButton>
#include <cmath>

#include "ConnectionManager.h"
#include "IconProvider.h"

namespace page_layout {
// One axis of the margins editor. Link state belongs to the displayed page or profile.
class MarginPair {
 public:
  enum class Change { First, Second, Both };

  void setup(QDoubleSpinBox* first, QDoubleSpinBox* second, QToolButton* button) {
    m_first = first;
    m_second = second;
    m_button = button;
    setLinked(true);
  }

  bool linked() const { return m_linked; }

  void load(double first, double second) { setLinked(std::abs(first - second) < 1e-6); }

  void refresh() { setLinked(m_linked && m_first->value() == m_second->value()); }

  template <typename Changed, typename Toggled>
  void bind(ConnectionManager& links, QObject* owner, Changed changed, const Toggled& toggled) {
    for (auto* field : {m_first, m_second}) {
      links.bind(field, &QDoubleSpinBox::valueChanged, owner, [this, &links, changed, field](double value) {
        if (m_linked) {
          auto block = links.block();
          setBoth(value);
        }
        changed(m_linked ? Change::Both : field == m_first ? Change::First : Change::Second, value);
      });
    }
    links.bind(m_button, &QToolButton::clicked, owner, [this, toggled] {
      setLinked(!m_linked);
      toggled(m_linked);
    });
  }

 private:
  void setBoth(double value) {
    m_first->setValue(value);
    m_second->setValue(value);
  }

  void setLinked(bool linked) {
    m_linked = linked;
    m_button->setIcon(linked ? m_chain : m_brokenChain);
  }

  const QIcon m_chain = IconProvider::getInstance().getIcon("stock-vchain");
  const QIcon m_brokenChain = IconProvider::getInstance().getIcon("stock-vchain-broken");
  QDoubleSpinBox* m_first = nullptr;
  QDoubleSpinBox* m_second = nullptr;
  QToolButton* m_button = nullptr;
  bool m_linked = true;
};
}  // namespace page_layout
