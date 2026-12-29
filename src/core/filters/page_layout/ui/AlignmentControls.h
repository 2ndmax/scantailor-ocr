// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_PAGE_LAYOUT_ALIGNMENTCONTROLS_H_
#define SCANTAILOR_PAGE_LAYOUT_ALIGNMENTCONTROLS_H_

#include <core/gui/IconProvider.h>
#include <QButtonGroup>
#include <QComboBox>
#include <QToolButton>
#include <vector>
#include "../Alignment.h"
#include "ui_AlignmentFields.h"

namespace page_layout {
// Both forms use the same three modes per axis and the same 3 by 3 position grid.
class AlignmentControls {
 public:
  void setup(Ui::AlignmentFields& ui, QComboBox* match) {
    m_horizontal = ui.hAlignmentModeCB;
    m_vertical = ui.vAlignmentModeCB;
    m_match = match;
    add(ui.alignTopLeftBtn, Alignment::TOP, Alignment::LEFT, "stock-gravity-north-west");
    add(ui.alignTopBtn, Alignment::TOP, Alignment::HCENTER, "stock-gravity-north");
    add(ui.alignTopRightBtn, Alignment::TOP, Alignment::RIGHT, "stock-gravity-north-east");
    add(ui.alignLeftBtn, Alignment::VCENTER, Alignment::LEFT, "stock-gravity-west");
    add(ui.alignCenterBtn, Alignment::VCENTER, Alignment::HCENTER, "stock-center");
    add(ui.alignRightBtn, Alignment::VCENTER, Alignment::RIGHT, "stock-gravity-east");
    add(ui.alignBottomLeftBtn, Alignment::BOTTOM, Alignment::LEFT, "stock-gravity-south-west");
    add(ui.alignBottomBtn, Alignment::BOTTOM, Alignment::HCENTER, "stock-gravity-south");
    add(ui.alignBottomRightBtn, Alignment::BOTTOM, Alignment::RIGHT, "stock-gravity-south-east");
  }

  QButtonGroup& buttons() { return m_buttons; }

  void load(const Alignment& a) {
    m_horizontal->setCurrentIndex(a.horizontal() == Alignment::HAUTO ? Auto : a.isAutoHorizontal() ? Original : Manual);
    m_vertical->setCurrentIndex(a.vertical() == Alignment::VAUTO ? Auto : a.isAutoVertical() ? Original : Manual);
    m_match->setCurrentIndex(a.isNull() ? Off : a.isScaleToFit() ? Scale : Fill);
    update(a);
  }

  Alignment value() const {
    const int id = m_buttons.checkedId();
    Alignment a = id < 0 ? Alignment() : m_positions[id];
    if (m_horizontal->currentIndex() != Manual) {
      a.setHorizontal(m_horizontal->currentIndex() == Original ? Alignment::HORIGINAL : Alignment::HAUTO);
    }
    if (m_vertical->currentIndex() != Manual) {
      a.setVertical(m_vertical->currentIndex() == Original ? Alignment::VORIGINAL : Alignment::VAUTO);
    }
    a.setNull(m_match->currentIndex() == Off);
    a.setScaleToFit(m_match->currentIndex() == Scale);
    return a;
  }

  void update(const Alignment& a) {
    const bool horizontal = !a.isNull() && !a.isAutoHorizontal();
    const bool vertical = !a.isNull() && !a.isAutoVertical();
    m_horizontal->setEnabled(!a.isNull());
    m_vertical->setEnabled(!a.isNull());
    // The position is independent of whether the page is scaled, padded or left alone.
    const auto x = a.isAutoHorizontal() ? Alignment::HCENTER : a.horizontal();
    const auto y = a.isAutoVertical() ? Alignment::VCENTER : a.vertical();
    const auto buttons = m_buttons.buttons();
    for (auto* button : buttons) {
      const auto& position = m_positions[m_buttons.id(button)];
      const bool middleRow = position.vertical() == Alignment::VCENTER;
      const bool middleColumn = position.horizontal() == Alignment::HCENTER;
      button->setEnabled((horizontal || vertical) && (horizontal || middleColumn) && (vertical || middleRow));
      if (position.horizontal() == x && position.vertical() == y) {
        button->setChecked(true);
      }
    }
  }

 private:
  enum AxisMode { Auto, Manual, Original };
  enum MatchSize { Off, Fill, Scale };

  void add(QToolButton* button, Alignment::Vertical y, Alignment::Horizontal x, const char* icon) {
    const int id = static_cast<int>(m_positions.size());
    m_positions.emplace_back(y, x);
    m_buttons.addButton(button, id);
    button->setIcon(IconProvider::getInstance().getIcon(icon));
  }

  QButtonGroup m_buttons;
  std::vector<Alignment> m_positions;
  QComboBox* m_horizontal = nullptr;
  QComboBox* m_vertical = nullptr;
  QComboBox* m_match = nullptr;
};
}  // namespace page_layout
#endif  // SCANTAILOR_PAGE_LAYOUT_ALIGNMENTCONTROLS_H_
