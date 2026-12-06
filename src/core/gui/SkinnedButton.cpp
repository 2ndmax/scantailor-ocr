// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "SkinnedButton.h"

#include <QEvent>
#include <QPainter>

SkinnedButton::SkinnedButton(const QIcon& icon, QWidget* parent) : QToolButton(parent), m_normalStateIcon(icon) {
  initialize();
}

SkinnedButton::SkinnedButton(const QIcon& normalStateIcon,
                             const QIcon& hoverStateIcon,
                             const QIcon& pressedStateIcon,
                             QWidget* parent)
    : QToolButton(parent),
      m_normalStateIcon(normalStateIcon),
      m_hoverStateIcon(hoverStateIcon),
      m_pressedStateIcon(pressedStateIcon) {
  initialize();
}

void SkinnedButton::setHoverImage(const QIcon& icon) {
  m_hoverStateIcon = icon;
  updateAppearance();
}

void SkinnedButton::setPressedImage(const QIcon& icon) {
  m_pressedStateIcon = icon;
  updateAppearance();
}

void SkinnedButton::setUseSelectedIconMode(const bool useSelected) {
  m_useSelectedIconMode = useSelected;
  update();
}

void SkinnedButton::initialize() {
  initStyleSheet();

  updateAppearance();

  connect(this, &QToolButton::pressed, this, [this]() {
    m_pressed = true;
    updateAppearance();
  });
  connect(this, &QToolButton::released, this, [this]() {
    m_pressed = false;
    updateAppearance();
  });
}

void SkinnedButton::initStyleSheet() {
  const QString style
      = "QToolButton {"
        "border: none;"
        "background: transparent;"
        "}";
  setStyleSheet(style);
}

bool SkinnedButton::event(QEvent* e) {
  switch (e->type()) {
    case QEvent::HoverEnter:
      m_hovered = true;
      updateAppearance();
      break;
    case QEvent::HoverLeave:
    case QEvent::Hide:
    case QEvent::EnabledChange:
      m_hovered = false;
      if ((e->type() == QEvent::EnabledChange) && !isEnabled()) {
        m_pressed = false;
      }
      updateAppearance();
      break;
    default:
      break;
  }
  // The base class gets the hover events as well, it keeps its own state with them.
  return QToolButton::event(e);
}

void SkinnedButton::paintEvent(QPaintEvent* event) {
  if (!m_useSelectedIconMode) {
    QToolButton::paintEvent(event);
    return;
  }
  QPainter painter(this);
  const QSize size = iconSize();
  const QRect target((width() - size.width()) / 2, (height() - size.height()) / 2, size.width(), size.height());
  icon().paint(&painter, target, Qt::AlignCenter, isEnabled() ? QIcon::Selected : QIcon::Disabled);
}

void SkinnedButton::updateAppearance() {
  if (m_pressed && !m_pressedStateIcon.isNull()) {
    setIcon(m_pressedStateIcon);
  } else if (m_hovered && !m_hoverStateIcon.isNull()) {
    setIcon(m_hoverStateIcon);
  } else {
    setIcon(m_normalStateIcon);
  }
}
