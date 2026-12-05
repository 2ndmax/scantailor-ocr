// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_ELIDEDPATHLABEL_H_
#define SCANTAILOR_APP_ELIDEDPATHLABEL_H_

#include <QApplication>
#include <QColor>
#include <QDir>
#include <QEvent>
#include <QLabel>
#include <QPalette>
#include <QString>

/**
 * \brief A label that shows a folder path, shortened at the front if needed, in a softened text color.
 *
 * The full native path is shown as a tool tip so it stays readable when elided.
 */
class ElidedPathLabel : public QLabel {
 public:
  explicit ElidedPathLabel(QWidget* parent = nullptr) : QLabel(parent) {
    // Long paths are shortened at the front instead of widening the surrounding panel.
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    updateFadedColor();
  }

  void setPath(const QString& path) {
    m_path = path;
    setToolTip(QDir::toNativeSeparators(path));
    updateElidedText();
  }

  const QString& path() const { return m_path; }

 protected:
  void resizeEvent(QResizeEvent* event) override {
    QLabel::resizeEvent(event);
    updateElidedText();
  }

  void changeEvent(QEvent* event) override {
    QLabel::changeEvent(event);
    switch (event->type()) {
      case QEvent::FontChange:
        updateElidedText();
        break;
      case QEvent::PaletteChange:
      case QEvent::StyleChange:
        updateFadedColor();
        break;
      default:
        break;
    }
  }

 private:
  void updateElidedText() {
    const QString nativePath = QDir::toNativeSeparators(m_path);
    const int availableWidth = contentsRect().width();
    setText((availableWidth > 0) ? fontMetrics().elidedText(nativePath, Qt::ElideLeft, availableWidth) : nativePath);
  }

  void updateFadedColor() {
    const QPalette appPalette = QApplication::palette();
    const QColor text = appPalette.color(QPalette::WindowText);
    const QColor back = appPalette.color(QPalette::Window);
    const QColor faded((text.red() * 3 + back.red()) / 4, (text.green() * 3 + back.green()) / 4,
                       (text.blue() * 3 + back.blue()) / 4);
    if (faded != m_lastColor) {
      m_lastColor = faded;
      setStyleSheet(QStringLiteral("color: %1;").arg(faded.name()));
    }
  }

  QString m_path;
  QColor m_lastColor;
};

#endif  // SCANTAILOR_APP_ELIDEDPATHLABEL_H_
