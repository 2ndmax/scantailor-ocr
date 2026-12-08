// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "NativeColorScheme.h"

#include <QAbstractSpinBox>
#include <QApplication>
#include <QLineF>
#include <QPainter>
#include <QPalette>
#include <QPen>
#include <QPolygonF>
#include <QProxyStyle>
#include <QStyleFactory>
#include <QStyleOptionButton>
#include <QStyleOptionSpinBox>
#include <QStyleOptionToolButton>
#include <algorithm>

#include "StyleSheetColorScheme.h"
#include "color_schemes/dark_scheme_colors.h"
#include "color_schemes/light_scheme_colors.h"

namespace {
/** The background of the image views: clearly darker than the window and cards. */
QColor imageViewColor(const QPalette& palette) {
  const QColor window = palette.window().color();
  const bool darkWindow = window.lightnessF() < 0.5;
  return window.darker(darkWindow ? 175 : 120);
}

/** A shade off the window color, to stand out from it: dock titles, unselected tabs and splitter grips. */
QColor offWindowColor(const QPalette& palette, const bool hovered) {
  const QColor window = palette.window().color();
  const bool darkWindow = window.lightnessF() < 0.5;
  if (darkWindow) {
    return window.lighter(hovered ? 190 : 160);
  }
  return window.darker(hovered ? 120 : 110);
}

/** Surface of WinUI-like cards in dark mode; matches Window in light mode. */
QColor cardColor(const QPalette& palette) {
  const QColor window = palette.window().color();
  return (window.lightnessF() < 0.5) ? window.lighter(145) : window;
}

/** Border color derived from Window and WindowText so lines remain visible in dark system themes. */
QColor borderColor(const QPalette& palette) {
  const QColor window = palette.color(QPalette::Window);
  const QColor text = palette.color(QPalette::WindowText);
  const float textWeight = (window.lightnessF() < 0.5f) ? 0.22f : 0.28f;
  const float winWeight = 1.0f - textWeight;
  return QColor::fromRgbF(window.redF() * winWeight + text.redF() * textWeight,
                          window.greenF() * winWeight + text.greenF() * textWeight,
                          window.blueF() * winWeight + text.blueF() * textWeight);
}

/**
 * Windows 11 style refinements:
 * 1. Puts the two arrows of a spin box above each other so rows of spin boxes fit into the options
 *    panels (Windows 11 natively puts them side by side, adding ~40 px width).
 * 2. Renders checked push/tool buttons unfilled with a 2-px rounded text-color border instead of a
 *    solid accent fill, distinguishing toggles from AccentFrameButton actions and matching Dark/Light.
 * 3. Renders checked/indeterminate checkboxes and checked radio buttons unfilled with a text-color mark
 *    instead of a solid accent fill, matching Dark/Light.
 */
class NativeWindows11Style : public QProxyStyle {
 public:
  explicit NativeWindows11Style(QStyle* baseStyle) : QProxyStyle(baseStyle) {}

  void drawPrimitive(const PrimitiveElement element,
                     const QStyleOption* option,
                     QPainter* painter,
                     const QWidget* widget) const override {
    if (option && painter && (option->state & (State_On | State_NoChange))) {
      if ((element == PE_IndicatorCheckBox) || (element == PE_IndicatorItemViewItemCheck)) {
        QStyleOption unchecked(*option);
        unchecked.state &= ~(State_On | State_NoChange);
        unchecked.state |= State_Off;
        QProxyStyle::drawPrimitive(element, &unchecked, painter, widget);
        drawCheckMark(painter, option->rect, indicatorMarkColor(*option), (option->state & State_On) != 0);
        return;
      }
      if ((element == PE_IndicatorRadioButton) && (option->state & State_On)) {
        QStyleOption unchecked(*option);
        unchecked.state &= ~State_On;
        unchecked.state |= State_Off;
        QProxyStyle::drawPrimitive(element, &unchecked, painter, widget);
        drawRadioDot(painter, option->rect, indicatorMarkColor(*option));
        return;
      }
    }
    QProxyStyle::drawPrimitive(element, option, painter, widget);
  }

  void drawControl(const ControlElement element,
                   const QStyleOption* option,
                   QPainter* painter,
                   const QWidget* widget) const override {
    if ((element == CE_PushButton) && option && painter) {
      if (const auto* btn = qstyleoption_cast<const QStyleOptionButton*>(option); btn && (btn->state & State_On)) {
        QStyleOptionButton unchecked(*btn);
        unchecked.state &= ~State_On;
        QProxyStyle::drawControl(element, &unchecked, painter, widget);
        if (btn->state & State_Enabled) {
          drawCheckedFrame(painter, btn->rect, btn->palette);
        }
        return;
      }
    }
    QProxyStyle::drawControl(element, option, painter, widget);
  }

  void drawComplexControl(const ComplexControl control,
                          const QStyleOptionComplex* option,
                          QPainter* painter,
                          const QWidget* widget) const override {
    if ((control == CC_ToolButton) && option && painter) {
      if (const auto* toolBtn = qstyleoption_cast<const QStyleOptionToolButton*>(option);
          toolBtn && (toolBtn->state & State_On)) {
        QStyleOptionToolButton unchecked(*toolBtn);
        unchecked.state &= ~State_On;
        QProxyStyle::drawComplexControl(control, &unchecked, painter, widget);
        if (toolBtn->state & State_Enabled) {
          drawCheckedFrame(painter, toolBtn->rect, toolBtn->palette);
        }
        return;
      }
    }
    QProxyStyle::drawComplexControl(control, option, painter, widget);
  }

  QRect subControlRect(const ComplexControl control,
                       const QStyleOptionComplex* option,
                       const SubControl subControl,
                       const QWidget* widget) const override {
    const auto* spinBox = qstyleoption_cast<const QStyleOptionSpinBox*>(option);
    if ((control != CC_SpinBox) || !spinBox || (spinBox->buttonSymbols == QAbstractSpinBox::NoButtons)) {
      return QProxyStyle::subControlRect(control, option, subControl, widget);
    }

    const int frameWidth = spinBox->frame ? pixelMetric(PM_SpinBoxFrameWidth, spinBox, widget) : 0;
    const QRect inner = spinBox->rect.adjusted(frameWidth, frameWidth, -frameWidth, -frameWidth);
    const int buttonWidth = buttonColumnWidth(*spinBox);
    const int upHeight = inner.height() / 2;
    QRect rect;
    switch (subControl) {
      case SC_SpinBoxUp:
        rect = QRect(inner.right() - buttonWidth + 1, inner.top(), buttonWidth, upHeight);
        break;
      case SC_SpinBoxDown:
        rect = QRect(inner.right() - buttonWidth + 1, inner.top() + upHeight, buttonWidth, inner.height() - upHeight);
        break;
      case SC_SpinBoxEditField:
        rect = inner.adjusted(0, 0, -buttonWidth, 0);
        break;
      default:
        return QProxyStyle::subControlRect(control, option, subControl, widget);
    }
    return visualRect(spinBox->direction, spinBox->rect, rect);
  }

  QSize sizeFromContents(const ContentsType type,
                         const QStyleOption* option,
                         const QSize& size,
                         const QWidget* widget) const override {
    const auto* spinBox = qstyleoption_cast<const QStyleOptionSpinBox*>(option);
    if ((type != CT_SpinBox) || !spinBox || (spinBox->buttonSymbols == QAbstractSpinBox::NoButtons)) {
      return QProxyStyle::sizeFromContents(type, option, size, widget);
    }
    // The height as without buttons. The width is the text, the margins of the text field (4 on
    // each side in this style), the frame and one column for both buttons, without the wide
    // extra margins of the style.
    QStyleOptionSpinBox withoutButtons(*spinBox);
    withoutButtons.buttonSymbols = QAbstractSpinBox::NoButtons;
    QSize result = QProxyStyle::sizeFromContents(type, &withoutButtons, size, widget);
    const int frameWidth = spinBox->frame ? pixelMetric(PM_SpinBoxFrameWidth, spinBox, widget) : 0;
    result.setWidth(size.width() + 10 + 2 * frameWidth + buttonColumnWidth(*spinBox));
    return result;
  }

 private:
  static int buttonColumnWidth(const QStyleOptionSpinBox& spinBox) { return spinBox.fontMetrics.height(); }

  static void drawCheckedFrame(QPainter* painter, const QRect& rect, const QPalette& palette) {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(QPen(palette.color(QPalette::ButtonText), 2));
    painter->setBrush(Qt::NoBrush);
    painter->drawRoundedRect(QRectF(rect).adjusted(1, 1, -1, -1), 4.0, 4.0);
    painter->restore();
  }

  static QColor indicatorMarkColor(const QStyleOption& option) {
    return option.palette.color((option.state & State_Enabled) ? QPalette::Active : QPalette::Disabled,
                                QPalette::ButtonText);
  }

  static void drawCheckMark(QPainter* painter, const QRect& rect, const QColor& color, const bool checked) {
    const QRectF r(rect);
    const qreal s = std::min(r.width(), r.height());
    const QRectF box(r.center().x() - s * 0.5, r.center().y() - s * 0.5, s, s);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(QPen(color, std::max(1.5, s * 0.13), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter->setBrush(Qt::NoBrush);
    if (checked) {
      painter->drawPolyline(QPolygonF{{box.left() + s * 0.25, box.top() + s * 0.52},
                                      {box.left() + s * 0.43, box.top() + s * 0.70},
                                      {box.left() + s * 0.76, box.top() + s * 0.31}});
    } else {
      painter->drawLine(QLineF(box.left() + s * 0.27, box.center().y(), box.right() - s * 0.27, box.center().y()));
    }
    painter->restore();
  }

  static void drawRadioDot(QPainter* painter, const QRect& rect, const QColor& color) {
    const QRectF r(rect);
    const qreal s = std::min(r.width(), r.height());
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(Qt::NoPen);
    painter->setBrush(color);
    painter->drawEllipse(r.center(), s * 0.25, s * 0.25);
    painter->restore();
  }
};

bool isWindows11Style() {
  QStyle* style = qApp ? qApp->style() : nullptr;
  while (auto* proxy = qobject_cast<QProxyStyle*>(style)) {
    if (proxy->name() == QLatin1String("windows11")) {
      return true;
    }
    style = proxy->baseStyle();
  }
  return style && (style->name() == QLatin1String("windows11"));
}
}  // namespace

NativeColorScheme::NativeColorScheme() : m_windows11(isWindows11Style()) {
  loadStyleSheet();
  loadColorParams();
}

bool NativeColorScheme::hasRoundedCorners() const {
  return m_windows11;
}

QStyle* NativeColorScheme::getStyle() const {
  if (m_windows11) {
    if (QStyle* windows11 = QStyleFactory::create(QStringLiteral("windows11"))) {
      return new NativeWindows11Style(windows11);
    }
  }
  return nullptr;
}

const QPalette* NativeColorScheme::getPalette() const {
  return nullptr;
}

const QString* NativeColorScheme::getStyleSheet() const {
  return &m_styleSheet;
}

const ColorScheme::ColorParams* NativeColorScheme::getColorParams() const {
  return &m_customColors;
}

void NativeColorScheme::loadStyleSheet() {
  const QPalette palette;
  const QString imageView = imageViewColor(palette).name();
  const QString barColor = offWindowColor(palette, false).name();
  const QString hoverColor = offWindowColor(palette, true).name();
  const QString border = borderColor(palette).name();
  m_styleSheet.append(QString("QGraphicsView, ImageViewBase, QFrame#imageViewFrame, QListWidget#exportPageList {\n"
                              "  background-color: %1;\n"
                              "  background-attachment: scroll;\n"
                              "}\n"
                              "QFrame#imageViewFrame {\n"
                              "  border: 1px solid %2;\n"
                              "}\n"
                              "QDockWidget::title {\n"
                              "  background-color: %3;\n"
                              "  border: 1px solid %2;\n"
                              "  text-align: center;\n"
                              "  min-height: 18px;\n"
                              "}\n"
                              "QDockWidget > QWidget {\n"
                              "  border: 1px solid %2;\n"
                              "  border-top: none;\n"
                              "  border-bottom: none;\n"
                              "}")
                          .arg(imageView, border, barColor));
  m_styleSheet.append(QLatin1Char('\n'));
  m_styleSheet.append(StyleSheetColorScheme::sharedComponentRules(barColor, hoverColor, barColor, border, false));
}

void NativeColorScheme::loadColorParams() {
  // The same meanings as in Light and Dark, taken from the system's palette.
  const QPalette palette = QPalette();
  const QColor text = palette.color(QPalette::Text);
  const QColor border = borderColor(palette);
  const QColor imageView = imageViewColor(palette);
  const QColor card = cardColor(palette);
  // The palette has no error color: the one of Light or Dark, whichever matches the window.
  const bool darkWindow = palette.color(QPalette::Window).lightnessF() < 0.5;
  const QColor error(darkWindow ? dark_scheme_colors::error : light_scheme_colors::error);
  m_customColors
      = StyleSheetColorScheme::colorParams(text, border, imageView, card, error, palette.color(QPalette::Highlight),
                                           palette.color(QPalette::HighlightedText));
}
