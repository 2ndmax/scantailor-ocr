// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_GUI_ACCENTFRAMEBUTTON_H_
#define SCANTAILOR_CORE_GUI_ACCENTFRAMEBUTTON_H_

#include <QPainter>
#include <QPen>
#include <QPushButton>

#include "ColorSchemeManager.h"

/**
 * A button drawn as the others of the color scheme, with a frame in the accent color, as the frame
 * of the selected thumbnail: the primary action of a step or panel.
 */
class AccentFrameButton : public QPushButton {
 public:
  explicit AccentFrameButton(QWidget* parent = nullptr) : QPushButton(parent) {}
  explicit AccentFrameButton(const QString& text, QWidget* parent = nullptr) : QPushButton(text, parent) {}

  /** The accent color of the color scheme: that of the frame of the selected thumbnail. */
  static QColor accentColor() {
    return ColorSchemeManager::instance().getColorParam("ThumbnailSequenceSelectedItemBorder");
  }

 protected:
  void paintEvent(QPaintEvent* event) override {
    QPushButton::paintEvent(event);
    if (!isEnabled()) {
      return;
    }
    const QColor accent = accentColor();
    const double radius = ColorSchemeManager::instance().hasRoundedCorners() ? 4.0 : 0.0;
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(accent, 2));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), radius, radius);
  }
};

#endif  // SCANTAILOR_CORE_GUI_ACCENTFRAMEBUTTON_H_
