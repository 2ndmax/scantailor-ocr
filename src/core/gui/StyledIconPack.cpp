// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "StyledIconPack.h"

#include <QIconEngine>
#include <QPalette>
#include <QtCore/QFile>
#include <QtGui/QPainter>
#include <QtSvg/QSvgRenderer>
#include <QtXml/QDomDocument>
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <unordered_set>
#include <utility>

std::unique_ptr<StyledIconPack> StyledIconPack::createDefault() {
  return std::make_unique<StyledIconPack>(":/icons.xml");
}

StyledIconPack::StyledIconPack(const QString& iconSheetPath) {
  QFile iconSheetFile(iconSheetPath);
  if (!iconSheetFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
    return;
  }
  QDomDocument doc;
  if (!doc.setContent(&iconSheetFile)) {
    return;
  }
  iconSheetFile.close();

  for (QDomNode node = doc.documentElement().firstChild(); !node.isNull(); node = node.nextSibling()) {
    if (!node.isElement() || (node.nodeName() != "icon")) {
      continue;
    }
    addIconFromElement(node.toElement());
  }
}

QIcon StyledIconPack::getIcon(const QString& iconKey) const {
  auto it = m_iconMap.find(iconKey);
  if (it != m_iconMap.end()) {
    return it->second;
  }
  return AbstractIconPack::getIcon(iconKey);
}

namespace {
class SvgStyledIconEngine : public QIconEngine {
 public:
  explicit SvgStyledIconEngine(bool paper = false) : m_paper(paper) {}

  void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state) override;

  QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override;

  QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State state, qreal scale) override;

  SvgStyledIconEngine* clone() const override;

  void addFile(const QString& fileName, const QSize& size, QIcon::Mode mode, QIcon::State state) override;

 private:
  static QByteArray generateIcon(const QString& fileName, QIcon::Mode mode);
  static QByteArray generatePaperIcon(const QString& fileName, bool darkScheme);

  const QString& getIconFilePath(QIcon::State state);

  /**
   * The renderer for the colored icon. Built once per mode and state, because Qt asks custom
   * engines again on every repaint; built anew when the color of the mode has changed.
   */
  QSvgRenderer& renderer(QIcon::Mode mode, QIcon::State state);

  struct ColoredRenderer {
    QRgb color;
    std::shared_ptr<QSvgRenderer> renderer;
  };

  bool m_paper = false;
  std::map<QIcon::State, QString> m_iconFilePathMap;
  std::map<std::pair<QIcon::Mode, QIcon::State>, ColoredRenderer> m_renderers;
};

QRectF fitKeepingAspectRatio(const QSizeF& srcSize, const QRectF& boundingRect) {
  if ((srcSize.width() <= 0.0) || (srcSize.height() <= 0.0) || (boundingRect.width() <= 0.0)
      || (boundingRect.height() <= 0.0)) {
    return {};
  }
  const double factor = std::min(boundingRect.width() / srcSize.width(), boundingRect.height() / srcSize.height());
  const QSizeF size = {std::floor(srcSize.width() * factor), std::floor(srcSize.height() * factor)};
  const QPointF origin = {std::floor(boundingRect.x() + ((boundingRect.width() - size.width()) / 2.0)),
                          std::floor(boundingRect.y() + ((boundingRect.height() - size.height()) / 2.0))};
  return {origin, size};
}

void SvgStyledIconEngine::paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state) {
  if (!painter || rect.isEmpty()) {
    return;
  }
  QSvgRenderer& svg = renderer(mode, state);
  if (!svg.isValid()) {
    return;
  }
  const QRectF target = fitKeepingAspectRatio(svg.viewBoxF().size(), rect);
  if (!target.isEmpty()) {
    if (m_paper && (mode == QIcon::Disabled)) {
      painter->save();
      painter->setOpacity(0.45);
      svg.render(painter, target);
      painter->restore();
    } else {
      svg.render(painter, target);
    }
  }
}

QSvgRenderer& SvgStyledIconEngine::renderer(const QIcon::Mode mode, const QIcon::State state) {
  if (m_paper) {
    const bool darkScheme = QPalette().color(QPalette::Window).lightness() < 128;
    const QRgb color = darkScheme ? 1u : 0u;
    ColoredRenderer& cached = m_renderers[{mode, state}];
    if (!cached.renderer || (cached.color != color)) {
      cached.color = color;
      cached.renderer = std::make_shared<QSvgRenderer>(generatePaperIcon(getIconFilePath(state), darkScheme));
    }
    return *cached.renderer;
  }
  const QRgb color = AbstractIconPack::iconColor(mode).rgba();
  ColoredRenderer& cached = m_renderers[{mode, state}];
  if (!cached.renderer || (cached.color != color)) {
    cached.color = color;
    cached.renderer = std::make_shared<QSvgRenderer>(generateIcon(getIconFilePath(state), mode));
  }
  return *cached.renderer;
}

QPixmap SvgStyledIconEngine::pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) {
  return scaledPixmap(size, mode, state, 1.0);
}

QPixmap SvgStyledIconEngine::scaledPixmap(const QSize& size,
                                          const QIcon::Mode mode,
                                          const QIcon::State state,
                                          const qreal scale) {
  if (size.isEmpty()) {
    return {};
  }
  const qreal dpr = (std::isfinite(scale) && (scale > 0.0)) ? scale : 1.0;
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
  const QSize pixelSize(std::max(1, qRound(size.width() * dpr)), std::max(1, qRound(size.height() * dpr)));
#else
  // Prior to Qt 6.8, QIcon::pixmap(size, dpr) passes device pixels into scaledPixmap().
  const QSize pixelSize(std::max(1, size.width()), std::max(1, size.height()));
#endif
  QImage img(pixelSize, QImage::Format_ARGB32_Premultiplied);
  if (img.isNull()) {
    return {};
  }
  img.fill(qRgba(0, 0, 0, 0));
  {
    QPainter painter(&img);
    paint(&painter, QRect(QPoint(0, 0), pixelSize), mode, state);
  }
  QPixmap pixmap = QPixmap::fromImage(img, Qt::NoFormatConversion);
  pixmap.setDevicePixelRatio(dpr);
  return pixmap;
}

SvgStyledIconEngine* SvgStyledIconEngine::clone() const {
  return new SvgStyledIconEngine(*this);
}

void SvgStyledIconEngine::addFile(const QString& fileName,
                                  const QSize& /*size*/,
                                  QIcon::Mode /*mode*/,
                                  QIcon::State state) {
  m_iconFilePathMap[state] = fileName;
  // A new file can change what getIconFilePath() gives for any state.
  m_renderers.clear();
}

const QString& SvgStyledIconEngine::getIconFilePath(QIcon::State state) {
  auto it = m_iconFilePathMap.find(state);
  if (it != m_iconFilePathMap.end()) {
    return it->second;
  }
  if (m_iconFilePathMap.empty()) {
    // An icon without any file, e.g. from an icons.xml entry without a file element.
    static const QString noFile;
    return noFile;
  }
  return m_iconFilePathMap.begin()->second;
}

void forEachElement(QDomElement el,
                    const std::unordered_set<QString>& names,
                    const std::function<void(QDomElement&)>& consumer) {
  if (names.find(el.nodeName()) != names.end()) {
    consumer(el);
    return;
  }

  for (QDomNode node = el.firstChild(); !node.isNull(); node = node.nextSibling()) {
    if (!node.isElement()) {
      continue;
    }
    forEachElement(node.toElement(), names, consumer);
  }
}

void fillSvgElement(QDomElement& el, const QColor& color) {
  const QString fillAttr = "fill";
  if (!(el.hasAttribute(fillAttr) || el.hasAttribute("class") || el.hasAttribute("style"))) {
    el.setAttribute(fillAttr, color.name());
  }
}

QByteArray SvgStyledIconEngine::generatePaperIcon(const QString& fileName, const bool darkScheme) {
  QFile svgFile(fileName);
  if (!svgFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
    return QByteArray();
  }
  QDomDocument doc;
  if (!doc.setContent(&svgFile)) {
    return QByteArray();
  }
  svgFile.close();

  if (darkScheme) {
    forEachElement(doc.documentElement(), {"circle", "ellipse", "path", "polygon", "polyline", "rect"},
                   [](QDomElement& el) {
                     const QString fill = el.attribute("fill").toLower();
                     if (fill == "#ffffff") {
                       el.setAttribute("fill", "#dadada");
                     } else if (fill == "#c8c8c8") {
                       el.setAttribute("fill", "#b0b0b0");
                     }
                   });
  }
  return doc.toByteArray();
}

QByteArray SvgStyledIconEngine::generateIcon(const QString& fileName, QIcon::Mode mode) {
  QFile svgFile(fileName);
  if (!svgFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
    return QByteArray();
  }
  QDomDocument doc;
  if (!doc.setContent(&svgFile)) {
    return QByteArray();
  }
  svgFile.close();

  forEachElement(
      doc.documentElement(),
      {"altGlyph", "circle", "ellipse", "path", "polygon", "polyline", "rect", "text", "textPath", "tref", "tspan"},
      std::bind(&fillSvgElement, std::placeholders::_1, AbstractIconPack::iconColor(mode)));
  return doc.toByteArray();
}
}  // namespace

void StyledIconPack::addIconFromElement(const QDomElement& iconElement) {
  const QString name = iconElement.attribute("name");
  if (name.isNull()) {
    return;
  }
  const bool styled = (iconElement.attribute("styled", "off") == "on");
  const bool paper = (iconElement.attribute("paper", "off") == "on");
  QIcon icon = (styled || paper) ? QIcon(new SvgStyledIconEngine(paper)) : QIcon();
  for (QDomNode node = iconElement.firstChild(); !node.isNull(); node = node.nextSibling()) {
    if (!node.isElement() || (node.nodeName() != "file")) {
      continue;
    }
    const QDomElement fileElement = node.toElement();
    const QIcon::Mode mode = iconModeFromString(fileElement.attribute("mode", "normal"));
    const QIcon::State state = iconStateFromString(fileElement.attribute("state", "off"));
    QSize size;
    if (fileElement.hasAttribute("width") && fileElement.hasAttribute("height")) {
      size = {fileElement.attribute("width").toInt(), fileElement.attribute("height").toInt()};
    }
    icon.addFile(fileElement.text(), size, mode, state);
  }
  m_iconMap.insert(std::make_pair(name, icon));
}
