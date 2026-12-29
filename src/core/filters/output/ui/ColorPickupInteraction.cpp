// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ColorPickupInteraction.h"

#include <QKeyEvent>
#include <QPainter>
#include <QShortcut>

#include "ApplicationSettings.h"
#include "ImageViewBase.h"
#include "OverlayStyle.h"
#include "ScopedIncDec.h"
#include "ZoneInteractionContext.h"

namespace output {
ColorPickupInteraction::ColorPickupInteraction(EditableZoneSet& zones, ZoneInteractionContext& context)
    : m_zones(zones), m_context(context), m_dontDrawCircle(0) {
  m_interaction.setInteractionStatusTip(tr("Click on an area to pick up its color, or ESC to cancel."));

  m_cancelShortcut = std::make_unique<QShortcut>(Qt::Key_Escape, &m_context.imageView());
  m_cancelShortcut->setAutoRepeat(false);
  m_cancelShortcut->setEnabled(false);
  QObject::connect(m_cancelShortcut.get(), &QShortcut::activated, &m_context.imageView(),
                   std::bind(&ColorPickupInteraction::switchToDefaultInteraction, this));
}

ColorPickupInteraction::~ColorPickupInteraction() = default;

void ColorPickupInteraction::startInteraction(const EditableZoneSet::Zone& zone, InteractionState& interaction) {
  using FCP = FillColorProperty;
  m_fillColorProp = zone.properties()->locateOrCreate<FCP>();
  interaction.capture(m_interaction);
  m_cancelShortcut->setEnabled(true);
}

bool ColorPickupInteraction::isActive(const InteractionState& interaction) const {
  return interaction.capturedBy(m_interaction);
}

void ColorPickupInteraction::onPaint(QPainter& painter, const InteractionState& /*interaction*/) {
  if (m_dontDrawCircle) {
    return;
  }

  painter.setWorldTransform(QTransform());
  painter.setRenderHint(QPainter::Antialiasing, true);

  painter.setPen(OverlayStyle::pen(OverlayStyle::secondary(), OverlayStyle::Line::Fine));
  painter.setBrush(Qt::NoBrush);
  painter.drawEllipse(targetBoundingRect());
}

void ColorPickupInteraction::onMousePressEvent(QMouseEvent* event, InteractionState& /*interaction*/) {
  if (event->buttons() == Qt::LeftButton) {  // Left and only left button.
    event->accept();
    takeColor();
    switchToDefaultInteraction();
  }
}

void ColorPickupInteraction::onMouseMoveEvent(QMouseEvent* /*event*/, InteractionState& /*interaction*/) {
  m_context.imageView().updateViewport();
}

void ColorPickupInteraction::takeColor() {
  const ScopedIncDec<int> guard(m_dontDrawCircle);

  const QRect rect(targetBoundingRect());
  QImage image;
  if (ApplicationSettings::getInstance().get(ApplicationSettings::OpenGlEnabled)) {
    image = m_context.imageView().sampleImageAtWidgetRect(rect);
  }
  if (image.isNull()) {
    const QPixmap pixmap = m_context.imageView().grab(rect);
    if (pixmap.isNull()) {
      return;
    }
    image = pixmap.toImage().convertToFormat(QImage::Format_RGB32);
  } else {
    image = image.convertToFormat(QImage::Format_RGB32);
  }

  const int width = image.width();
  const int height = image.height();
  const int xCenter = width / 2;
  const int yCenter = height / 2;
  const int sqdistThreshold = xCenter * yCenter;
  // The image was converted to Format_RGB32 above: 4 bytes per pixel, lines aligned to 4 bytes.
  const uint32_t* line = (uint32_t*) image.bits();
  const qsizetype stride = image.bytesPerLine() / 4;

  // We are going to take a median color using the bit-mixing technique.
  std::vector<uint32_t> bitmixedColors;
  bitmixedColors.reserve(static_cast<size_t>(width) * height);
  // Take colors from the circle.
  for (int y = 0; y < height; ++y, line += stride) {
    const int dy = y - yCenter;
    const int dySq = dy * dy;
    for (int x = 0; x < width; ++x) {
      const int dx = x - xCenter;
      const int dxSq = dx * dx;
      const int sqdist = dySq + dxSq;
      if (sqdist <= sqdistThreshold) {
        const uint32_t color = line[x];
        bitmixedColors.push_back(bitMixColor(color));
      }
    }
  }

  if (bitmixedColors.empty()) {
    return;
  }

  auto halfPos(bitmixedColors.begin() + bitmixedColors.size() / 2);
  std::nth_element(bitmixedColors.begin(), halfPos, bitmixedColors.end());
  const QColor color(bitUnmixColor(*halfPos));

  m_fillColorProp->setColor(color);

  // Update default properties.
  PropertySet defaultProps(m_zones.defaultProperties());
  defaultProps.locateOrCreate<FillColorProperty>()->setColor(color);
  m_zones.setDefaultProperties(defaultProps);
  m_zones.commit();
}  // ColorPickupInteraction::takeColor

QRect ColorPickupInteraction::targetBoundingRect() const {
  const QPoint mousePos(m_context.imageView().mapFromGlobal(QCursor::pos()));
  QRect rect(0, 0, 15, 15);  // Odd width and height are needed for symmetry.
  rect.moveCenter(mousePos);
  return rect;
}

void ColorPickupInteraction::switchToDefaultInteraction() {
  m_fillColorProp.reset();
  m_interaction.release();
  m_cancelShortcut->setEnabled(false);
  makePeerPreceeder(*m_context.createDefaultInteraction());
  unlink();
  m_context.imageView().updateViewport();
}

uint32_t ColorPickupInteraction::bitMixColor(const uint32_t color) {
  uint32_t accum = 0;
  for (int partition = 0; partition < 3; ++partition) {
    const uint32_t sample = (color >> (16 - partition * 8)) & 0xffu;
    for (int bit = 0; bit < 8; ++bit) {
      if (sample & (0x80u >> bit)) {
        accum |= (uint32_t(1) << 23) >> (bit * 3 + partition);
      }
    }
  }
  return accum;
}

uint32_t ColorPickupInteraction::bitUnmixColor(const uint32_t mixed) {
  uint32_t accum = 0;
  for (int srcOffset = 0; srcOffset < 24; ++srcOffset) {
    if (mixed & ((uint32_t(1) << 23) >> srcOffset)) {
      accum |= (uint32_t(1) << 23) >> ((srcOffset % 3) * 8 + (srcOffset / 3));
    }
  }
  return accum;
}
}  // namespace output
