// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ScannerPreviewDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

#include "ImageLoader.h"
#include "ScannerPanel.h"
#include "Units.h"
#include "WidgetUtils.h"
#include "scanner/ScannerClient.h"
#include "scanner/ScannerProtocol.h"

namespace {

constexpr double kPreviewMinExtentMm = 5.0;
constexpr int kHandleHitRadiusPx = 9;

QDoubleSpinBox* makePreviewSpinBox() {
  auto* spin = new QDoubleSpinBox;
  spin->setKeyboardTracking(false);
  core::WidgetUtils::setUpLengthField(spin, MILLIMETRES, 999.9);
  return spin;
}

}  // namespace

class ScannerPreviewDialog::PreviewCanvas : public QWidget {
  Q_OBJECT
 public:
  PreviewCanvas(double bedWidthMm, double bedHeightMm, QWidget* parent = nullptr)
      : QWidget(parent),
        m_bedWidthMm(std::max(1.0, bedWidthMm)),
        m_bedHeightMm(std::max(1.0, bedHeightMm)),
        m_areaMm{0.0, 0.0, m_bedWidthMm, m_bedHeightMm} {
    setMinimumSize(360, 460);
    setMouseTracking(true);
  }

  void setImage(const QImage& img) {
    m_image = img;
    update();
  }

  void setPlaceholderText(const QString& text) {
    m_placeholderText = text;
    update();
  }

  void setAreaMm(const ScanAreaMm& area) {
    const ScanAreaMm clamped
        = scanner_protocol::clampScanAreaMm(area, m_bedWidthMm, m_bedHeightMm, kPreviewMinExtentMm);
    if (clamped == m_areaMm) {
      return;
    }
    m_areaMm = clamped;
    update();
  }

  const ScanAreaMm& areaMm() const { return m_areaMm; }

  void setShowSpineCenterLine(bool show) {
    m_showSpineLine = show;
    update();
  }

  QRectF bedRectInWidget() const {
    const QRectF bounds = QRectF(rect()).adjusted(12.0, 12.0, -12.0, -12.0);
    if (bounds.width() <= 0.0 || bounds.height() <= 0.0) {
      return {};
    }
    const double bedAspect = m_bedWidthMm / m_bedHeightMm;
    double w = bounds.width();
    double h = w / bedAspect;
    if (h > bounds.height()) {
      h = bounds.height();
      w = h * bedAspect;
    }
    const double x = bounds.center().x() - w * 0.5;
    const double y = bounds.center().y() - h * 0.5;
    return {x, y, w, h};
  }

  QPointF mmToWidget(double mmX, double mmY) const {
    const QRectF bed = bedRectInWidget();
    return {bed.left() + (mmX / m_bedWidthMm) * bed.width(), bed.top() + (mmY / m_bedHeightMm) * bed.height()};
  }

  QPointF widgetToMm(const QPointF& pt) const {
    const QRectF bed = bedRectInWidget();
    if (bed.width() <= 0.0 || bed.height() <= 0.0) {
      return {0.0, 0.0};
    }
    const double mx = std::clamp(((pt.x() - bed.left()) / bed.width()) * m_bedWidthMm, 0.0, m_bedWidthMm);
    const double my = std::clamp(((pt.y() - bed.top()) / bed.height()) * m_bedHeightMm, 0.0, m_bedHeightMm);
    return {mx, my};
  }

 signals:
  void areaEdited(const ScanAreaMm& area);

 protected:
  void paintEvent(QPaintEvent* /*event*/) override {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(rect(), palette().window().color().darker(110));

    const QRectF bed = bedRectInWidget();
    if (bed.isEmpty()) {
      return;
    }

    p.fillRect(bed, Qt::white);
    if (!m_image.isNull()) {
      p.setRenderHint(QPainter::SmoothPixmapTransform, true);
      p.drawImage(bed, m_image);
    } else if (!m_placeholderText.isEmpty()) {
      p.setPen(QColor(90, 90, 90));
      p.drawText(bed.adjusted(12, 12, -12, -12), Qt::AlignCenter | Qt::TextWordWrap, m_placeholderText);
    }
    p.setPen(QPen(QColor(130, 130, 130), 1.0));
    p.drawRect(bed);

    const QPointF tl = mmToWidget(m_areaMm.left, m_areaMm.top);
    const QPointF br = mmToWidget(m_areaMm.right, m_areaMm.bottom);
    const QRectF sel(tl, br);

    // Dim area outside the crop selection.
    const QColor shade(0, 0, 0, 95);
    p.fillRect(QRectF(bed.left(), bed.top(), bed.width(), std::max(0.0, sel.top() - bed.top())), shade);
    p.fillRect(QRectF(bed.left(), sel.bottom(), bed.width(), std::max(0.0, bed.bottom() - sel.bottom())), shade);
    p.fillRect(QRectF(bed.left(), sel.top(), std::max(0.0, sel.left() - bed.left()), sel.height()), shade);
    p.fillRect(QRectF(sel.right(), sel.top(), std::max(0.0, bed.right() - sel.right()), sel.height()), shade);

    if (m_showSpineLine) {
      QPen spinePen(QColor(255, 193, 7, 210), 1.5, Qt::DashLine);
      p.setPen(spinePen);
      const double cx = sel.center().x();
      p.drawLine(QPointF(cx, sel.top()), QPointF(cx, sel.bottom()));
    }

    const QColor accent(33, 150, 243);
    p.setPen(QPen(accent, 2.0));
    p.drawRect(sel);

    // Draw 8 resize handles (corners + edge midpoints).
    constexpr double kHandleHalf = 4.0;
    p.setBrush(Qt::white);
    p.setPen(QPen(accent, 1.5));
    const QPointF mid(sel.center());
    for (const QPointF& hp :
         {sel.topLeft(), QPointF(mid.x(), sel.top()), sel.topRight(), QPointF(sel.right(), mid.y()), sel.bottomRight(),
          QPointF(mid.x(), sel.bottom()), sel.bottomLeft(), QPointF(sel.left(), mid.y())}) {
      p.drawRect(QRectF(hp.x() - kHandleHalf, hp.y() - kHandleHalf, kHandleHalf * 2.0, kHandleHalf * 2.0));
    }
  }

  void mousePressEvent(QMouseEvent* event) override {
    if (event->button() != Qt::LeftButton) {
      QWidget::mousePressEvent(event);
      return;
    }
    const DragMode mode = hitTest(event->position());
    m_dragMode = mode;
    m_dragStartMm = widgetToMm(event->position());
    m_dragStartArea = m_areaMm;
    if (mode == DragMode::NewBox) {
      // Starting a new box from the clicked point.
      m_dragMode = DragMode::BottomRight;
      m_dragStartArea = {m_dragStartMm.x(), m_dragStartMm.y(), m_dragStartMm.x(), m_dragStartMm.y()};
    }
    event->accept();
  }

  void mouseMoveEvent(QMouseEvent* event) override {
    if (m_dragMode == DragMode::None) {
      updateCursorForMode(hitTest(event->position()));
      QWidget::mouseMoveEvent(event);
      return;
    }

    const QPointF curMm = widgetToMm(event->position());
    ScanAreaMm next = m_dragStartArea;
    const double minW = std::min(kPreviewMinExtentMm, m_bedWidthMm);
    const double minH = std::min(kPreviewMinExtentMm, m_bedHeightMm);

    switch (m_dragMode) {
      case DragMode::Move: {
        const double dx = curMm.x() - m_dragStartMm.x();
        const double dy = curMm.y() - m_dragStartMm.y();
        const double w = m_dragStartArea.width();
        const double h = m_dragStartArea.height();
        next.left = std::clamp(m_dragStartArea.left + dx, 0.0, m_bedWidthMm - w);
        next.top = std::clamp(m_dragStartArea.top + dy, 0.0, m_bedHeightMm - h);
        next.right = next.left + w;
        next.bottom = next.top + h;
        break;
      }
      case DragMode::Left:
        next.left = std::clamp(curMm.x(), 0.0, next.right - minW);
        break;
      case DragMode::Right:
        next.right = std::clamp(curMm.x(), next.left + minW, m_bedWidthMm);
        break;
      case DragMode::Top:
        next.top = std::clamp(curMm.y(), 0.0, next.bottom - minH);
        break;
      case DragMode::Bottom:
        next.bottom = std::clamp(curMm.y(), next.top + minH, m_bedHeightMm);
        break;
      case DragMode::TopLeft:
        next.left = std::clamp(curMm.x(), 0.0, next.right - minW);
        next.top = std::clamp(curMm.y(), 0.0, next.bottom - minH);
        break;
      case DragMode::TopRight:
        next.right = std::clamp(curMm.x(), next.left + minW, m_bedWidthMm);
        next.top = std::clamp(curMm.y(), 0.0, next.bottom - minH);
        break;
      case DragMode::BottomLeft:
        next.left = std::clamp(curMm.x(), 0.0, next.right - minW);
        next.bottom = std::clamp(curMm.y(), next.top + minH, m_bedHeightMm);
        break;
      case DragMode::BottomRight:
        next.right = std::clamp(curMm.x(), next.left + minW, m_bedWidthMm);
        next.bottom = std::clamp(curMm.y(), next.top + minH, m_bedHeightMm);
        break;
      case DragMode::None:
      case DragMode::NewBox:
        break;
    }

    // Round to 0.1 mm so visual dragging matches spinbox resolution cleanly.
    auto roundTenth = [](double v) { return std::round(v * 10.0) / 10.0; };
    next.left = roundTenth(next.left);
    next.top = roundTenth(next.top);
    next.right = roundTenth(next.right);
    next.bottom = roundTenth(next.bottom);
    next = scanner_protocol::clampScanAreaMm(next, m_bedWidthMm, m_bedHeightMm, kPreviewMinExtentMm);

    if (next != m_areaMm) {
      m_areaMm = next;
      update();
      emit areaEdited(m_areaMm);
    }
    event->accept();
  }

  void mouseReleaseEvent(QMouseEvent* event) override {
    if (event->button() == Qt::LeftButton && m_dragMode != DragMode::None) {
      m_dragMode = DragMode::None;
      updateCursorForMode(hitTest(event->position()));
      event->accept();
      return;
    }
    QWidget::mouseReleaseEvent(event);
  }

 private:
  enum class DragMode {
    None,
    Move,
    Left,
    Right,
    Top,
    Bottom,
    TopLeft,
    TopRight,
    BottomLeft,
    BottomRight,
    NewBox,
  };

  DragMode hitTest(const QPointF& pos) const {
    const QRectF bed = bedRectInWidget();
    if (!bed.adjusted(-kHandleHitRadiusPx, -kHandleHitRadiusPx, kHandleHitRadiusPx, kHandleHitRadiusPx).contains(pos)) {
      return DragMode::None;
    }
    const QPointF tl = mmToWidget(m_areaMm.left, m_areaMm.top);
    const QPointF br = mmToWidget(m_areaMm.right, m_areaMm.bottom);
    const QRectF sel(tl, br);

    auto near = [&](const QPointF& a) { return QLineF(pos, a).length() <= kHandleHitRadiusPx; };
    if (near(sel.topLeft())) {
      return DragMode::TopLeft;
    }
    if (near(sel.topRight())) {
      return DragMode::TopRight;
    }
    if (near(sel.bottomLeft())) {
      return DragMode::BottomLeft;
    }
    if (near(sel.bottomRight())) {
      return DragMode::BottomRight;
    }
    if (std::abs(pos.x() - sel.left()) <= kHandleHitRadiusPx && pos.y() >= sel.top() && pos.y() <= sel.bottom()) {
      return DragMode::Left;
    }
    if (std::abs(pos.x() - sel.right()) <= kHandleHitRadiusPx && pos.y() >= sel.top() && pos.y() <= sel.bottom()) {
      return DragMode::Right;
    }
    if (std::abs(pos.y() - sel.top()) <= kHandleHitRadiusPx && pos.x() >= sel.left() && pos.x() <= sel.right()) {
      return DragMode::Top;
    }
    if (std::abs(pos.y() - sel.bottom()) <= kHandleHitRadiusPx && pos.x() >= sel.left() && pos.x() <= sel.right()) {
      return DragMode::Bottom;
    }
    if (sel.contains(pos)) {
      return DragMode::Move;
    }
    if (bed.contains(pos)) {
      return DragMode::NewBox;
    }
    return DragMode::None;
  }

  void updateCursorForMode(DragMode mode) {
    switch (mode) {
      case DragMode::TopLeft:
      case DragMode::BottomRight:
        setCursor(Qt::SizeFDiagCursor);
        break;
      case DragMode::TopRight:
      case DragMode::BottomLeft:
        setCursor(Qt::SizeBDiagCursor);
        break;
      case DragMode::Left:
      case DragMode::Right:
        setCursor(Qt::SizeHorCursor);
        break;
      case DragMode::Top:
      case DragMode::Bottom:
        setCursor(Qt::SizeVerCursor);
        break;
      case DragMode::Move:
        setCursor(Qt::SizeAllCursor);
        break;
      case DragMode::NewBox:
        setCursor(Qt::CrossCursor);
        break;
      case DragMode::None:
        unsetCursor();
        break;
    }
  }

  double m_bedWidthMm;
  double m_bedHeightMm;
  ScanAreaMm m_areaMm;
  QImage m_image;
  QString m_placeholderText;
  bool m_showSpineLine = true;
  DragMode m_dragMode = DragMode::None;
  QPointF m_dragStartMm;
  ScanAreaMm m_dragStartArea;
};

ScannerPreviewDialog::ScannerPreviewDialog(ScannerClient* client,
                                           const ScannerCapabilities& caps,
                                           const ScanAreaMm& initialAreaMm,
                                           QWidget* parent,
                                           bool autoScanOnOpen)
    : QDialog(parent), m_client(client), m_caps(caps) {
  setWindowTitle(tr("Scanner Preview"));
  resize(760, 620);

  if (m_tempDir.isValid()) {
    m_previewPath = m_tempDir.filePath(QStringLiteral("preview.tif"));
  }

  auto* rootLayout = new QHBoxLayout(this);

  m_canvas = new PreviewCanvas(m_caps.physicalWidthMm, m_caps.physicalHeightMm, this);
  m_canvas->setPlaceholderText(autoScanOnOpen ? tr("Starting preview scan...") : tr("No preview image yet."));
  rootLayout->addWidget(m_canvas, 1);

  auto* sideLayout = new QVBoxLayout;
  auto* areaGroup = new QGroupBox(tr("Scan Area"));
  auto* form = new QFormLayout(areaGroup);

  m_presetCombo = new QComboBox;
  const auto presets = scanner_protocol::availableAreaPresets(m_caps.physicalWidthMm, m_caps.physicalHeightMm);
  for (ScanAreaPreset preset : presets) {
    m_presetCombo->addItem(ScannerPanel::presetDisplayName(preset), static_cast<int>(preset));
  }
  form->addRow(tr("Preset:"), m_presetCombo);

  m_xSpin = makePreviewSpinBox();
  m_ySpin = makePreviewSpinBox();
  m_wSpin = makePreviewSpinBox();
  m_hSpin = makePreviewSpinBox();
  const double effMinW = std::min(kPreviewMinExtentMm, m_caps.physicalWidthMm);
  const double effMinH = std::min(kPreviewMinExtentMm, m_caps.physicalHeightMm);
  m_xSpin->setRange(0.0, std::max(0.0, m_caps.physicalWidthMm - effMinW));
  m_ySpin->setRange(0.0, std::max(0.0, m_caps.physicalHeightMm - effMinH));
  m_wSpin->setRange(effMinW, m_caps.physicalWidthMm);
  m_hSpin->setRange(effMinH, m_caps.physicalHeightMm);

  form->addRow(tr("Left (X):"), m_xSpin);
  form->addRow(tr("Top (Y):"), m_ySpin);
  form->addRow(tr("Width:"), m_wSpin);
  form->addRow(tr("Height:"), m_hSpin);

  m_spineLineCheck = new QCheckBox(tr("Show book spine center line"));
  {
    QSettings settings;
    const bool showSpine = settings.value(QStringLiteral("scanner/previewSpineLine"), true).toBool();
    m_spineLineCheck->setChecked(showSpine);
    m_canvas->setShowSpineCenterLine(showSpine);
  }
  form->addRow(m_spineLineCheck);
  sideLayout->addWidget(areaGroup);

  m_refreshBtn = new QPushButton(tr("Refresh preview"));
  m_refreshBtn->setEnabled(m_client != nullptr);
  sideLayout->addWidget(m_refreshBtn);

  m_statusLabel = new QLabel(tr("Drag the frame corners or enter dimensions in mm."));
  m_statusLabel->setWordWrap(true);
  sideLayout->addWidget(m_statusLabel);
  sideLayout->addStretch(1);

  auto* buttonBox = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
  sideLayout->addWidget(buttonBox);
  rootLayout->addLayout(sideLayout);

  setAreaMm(initialAreaMm);

  connect(m_canvas, &PreviewCanvas::areaEdited, this, [this](const ScanAreaMm& area) { syncControlsFromArea(area); });
  connect(m_presetCombo, &QComboBox::currentIndexChanged, this, &ScannerPreviewDialog::onPresetChanged);
  connect(m_xSpin, &QDoubleSpinBox::valueChanged, this, &ScannerPreviewDialog::onSpinBoxEdited);
  connect(m_ySpin, &QDoubleSpinBox::valueChanged, this, &ScannerPreviewDialog::onSpinBoxEdited);
  connect(m_wSpin, &QDoubleSpinBox::valueChanged, this, &ScannerPreviewDialog::onSpinBoxEdited);
  connect(m_hSpin, &QDoubleSpinBox::valueChanged, this, &ScannerPreviewDialog::onSpinBoxEdited);
  connect(m_spineLineCheck, &QCheckBox::toggled, this, [this](bool checked) {
    m_canvas->setShowSpineCenterLine(checked);
    QSettings().setValue(QStringLiteral("scanner/previewSpineLine"), checked);
  });
  connect(m_refreshBtn, &QPushButton::clicked, this, &ScannerPreviewDialog::startPreview);
  connect(buttonBox, &QDialogButtonBox::accepted, this, &QDialog::accept);
  connect(buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);

  if (m_client) {
    connect(m_client, &ScannerClient::scanProgress, this, [this](const QString& stage) {
      if (!m_previewRunning) {
        return;
      }
      if (stage == QLatin1String("started")) {
        m_statusLabel->setText(tr("Preview scan in progress..."));
      } else if (stage == QLatin1String("transferring")) {
        m_statusLabel->setText(tr("Transferring preview image..."));
      } else if (stage == QLatin1String("saved")) {
        m_statusLabel->setText(tr("Loading preview..."));
      }
    });
    connect(m_client, &ScannerClient::previewFinished, this, [this](const QString& path, int widthPx, int heightPx) {
      if (!m_previewRunning) {
        return;
      }
      m_previewRunning = false;
      m_refreshBtn->setEnabled(true);
      loadPreviewFile(path, widthPx, heightPx);
    });
    connect(m_client, &ScannerClient::errorOccurred, this, [this](const QString& message) {
      if (!m_previewRunning) {
        return;
      }
      m_previewRunning = false;
      m_refreshBtn->setEnabled(true);
      m_statusLabel->setText(message);
      m_canvas->setPlaceholderText(message);
    });
  }

  if (autoScanOnOpen && m_client) {
    QTimer::singleShot(0, this, &ScannerPreviewDialog::startPreview);
  }
}

ScannerPreviewDialog::~ScannerPreviewDialog() = default;

ScanAreaMm ScannerPreviewDialog::selectedAreaMm() const {
  return m_canvas->areaMm();
}

QWidget* ScannerPreviewDialog::previewCanvasWidget() const {
  return m_canvas;
}

void ScannerPreviewDialog::setPreviewImage(const QImage& image) {
  m_canvas->setImage(image);
}

bool ScannerPreviewDialog::loadPreviewFile(const QString& path, int reportedWidthPx, int reportedHeightPx) {
  // ScanTailor OCR omits Qt's qtiff plugin and decodes TIFFs via ImageLoader (libtiff).
  const QImage img = ImageLoader::load(path, 0);
  if (img.isNull()) {
    m_statusLabel->setText(tr("Failed to load preview image."));
    m_canvas->setPlaceholderText(tr("Failed to load preview image."));
    return false;
  }
  m_canvas->setImage(img);
  const int w = (reportedWidthPx > 0) ? reportedWidthPx : img.width();
  const int h = (reportedHeightPx > 0) ? reportedHeightPx : img.height();
  m_statusLabel->setText(tr("Preview ready (%1 x %2 px).").arg(w).arg(h));
  return true;
}

void ScannerPreviewDialog::setAreaMm(const ScanAreaMm& area) {
  const ScanAreaMm clamped
      = scanner_protocol::clampScanAreaMm(area, m_caps.physicalWidthMm, m_caps.physicalHeightMm, kPreviewMinExtentMm);
  m_canvas->setAreaMm(clamped);
  syncControlsFromArea(clamped);
}

void ScannerPreviewDialog::startPreview() {
  if (!m_client || m_previewRunning) {
    return;
  }
  if (m_previewPath.isEmpty()) {
    m_statusLabel->setText(tr("Failed to create temporary directory for preview."));
    return;
  }
  m_previewRunning = true;
  m_refreshBtn->setEnabled(false);
  m_statusLabel->setText(tr("Acquiring 100 DPI preview..."));
  m_canvas->setPlaceholderText(tr("Acquiring 100 DPI preview..."));
  m_client->preview(m_previewPath, 100);
}

void ScannerPreviewDialog::onPresetChanged() {
  if (m_updatingUi) {
    return;
  }
  const QVariant v = m_presetCombo->currentData();
  if (!v.isValid()) {
    return;
  }
  const auto preset = static_cast<ScanAreaPreset>(v.toInt());
  if (preset == ScanAreaPreset::Custom) {
    return;
  }
  setAreaMm(scanner_protocol::areaForPreset(preset, m_caps.physicalWidthMm, m_caps.physicalHeightMm));
}

void ScannerPreviewDialog::onSpinBoxEdited() {
  if (m_updatingUi) {
    return;
  }
  setAreaMm(scanner_protocol::adjustScanAreaMm(m_xSpin->value(), m_ySpin->value(), m_wSpin->value(), m_hSpin->value(),
                                               sender() == m_wSpin, sender() == m_hSpin, m_caps.physicalWidthMm,
                                               m_caps.physicalHeightMm, kPreviewMinExtentMm));
}

void ScannerPreviewDialog::syncControlsFromArea(const ScanAreaMm& area) {
  m_updatingUi = true;
  {
    const QSignalBlocker bx(m_xSpin);
    const QSignalBlocker by(m_ySpin);
    const QSignalBlocker bw(m_wSpin);
    const QSignalBlocker bh(m_hSpin);
    m_xSpin->setValue(area.left);
    m_ySpin->setValue(area.top);
    m_wSpin->setValue(area.width());
    m_hSpin->setValue(area.height());
  }

  const ScanAreaPreset matched
      = scanner_protocol::matchAreaPreset(area, m_caps.physicalWidthMm, m_caps.physicalHeightMm);
  const int presetIdx = m_presetCombo->findData(static_cast<int>(matched));
  if (presetIdx >= 0) {
    const QSignalBlocker bp(m_presetCombo);
    m_presetCombo->setCurrentIndex(presetIdx);
  }
  m_updatingUi = false;
}

#include "ScannerPreviewDialog.moc"
