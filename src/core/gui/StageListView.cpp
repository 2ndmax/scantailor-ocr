// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "StageListView.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QPainter>
#include <QScrollBar>
#include <QTimer>
#include <cassert>
#include <utility>

#include "BubbleAnimation.h"
#include "ChangedStateItemDelegate.h"
#include "ColorSchemeManager.h"
#include "IconProvider.h"
#include "SkinnedButton.h"
#include "StageSequence.h"

class StageListView::Model : public QAbstractTableModel {
 public:
  Model(QObject* parent, std::shared_ptr<StageSequence> stages);

  void updateBatchProcessingAnimation(int selectedRow, const QPixmap& animationFrame);

  void disableBatchProcessingAnimation();

  int pdfRow() const { return m_stages->count(); }

  void setPdfRowEnabled(bool enabled);

  int columnCount(const QModelIndex& parent) const override;

  int rowCount(const QModelIndex& parent) const override;

  QVariant data(const QModelIndex& index, int role) const override;

  Qt::ItemFlags flags(const QModelIndex& index) const override;

 private:
  std::shared_ptr<StageSequence> m_stages;
  QPixmap m_curAnimationFrame;
  int m_curSelectedRow;
  bool m_pdfRowEnabled = false;
};


class StageListView::LeftColDelegate : public ChangedStateItemDelegate<QStyledItemDelegate> {
 public:
  explicit LeftColDelegate(StageListView* view);

  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;

 private:
  using SuperClass = ChangedStateItemDelegate<QStyledItemDelegate>;
};


class StageListView::RightColDelegate : public ChangedStateItemDelegate<QStyledItemDelegate> {
 public:
  explicit RightColDelegate(QObject* parent = nullptr);

  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;

 private:
  using SuperClass = ChangedStateItemDelegate<QStyledItemDelegate>;
};


StageListView::StageListView(QWidget* parent)
    : QTableView(parent),
      m_sizeHint(QTableView::sizeHint()),
      m_model(nullptr),
      m_firstColDelegate(new LeftColDelegate(this)),
      m_secondColDelegate(new RightColDelegate(this)),
      m_curBatchAnimationFrame(0),
      m_timerId(0),
      m_batchProcessingPossible(false),
      m_batchProcessingInProgress(false),
      m_pdfRowEnabled(false) {
  setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

  // Prevent current item visualization. Not to be confused
  // with selected items.
  m_firstColDelegate->flagsForceDisabled(QStyle::State_HasFocus);
  m_secondColDelegate->flagsForceDisabled(QStyle::State_HasFocus);
  // Keep the active step highlighted in the accent color even when focus moves elsewhere.
  m_firstColDelegate->flagsForceEnabled(QStyle::State_Active);
  m_secondColDelegate->flagsForceEnabled(QStyle::State_Active);
  setItemDelegateForColumn(0, m_firstColDelegate);
  setItemDelegateForColumn(1, m_secondColDelegate);

  QHeaderView* hHeader = horizontalHeader();
  hHeader->setSectionResizeMode(QHeaderView::Stretch);
  hHeader->hide();

  QHeaderView* vHeader = verticalHeader();
  vHeader->setSectionResizeMode(QHeaderView::ResizeToContents);
  vHeader->setSectionsMovable(false);

  const auto& iconProvider = IconProvider::getInstance();
  m_launchBtn = new SkinnedButton(iconProvider.getIcon("play"), iconProvider.getIcon("play-hovered"),
                                  iconProvider.getIcon("play-pressed"), viewport());
  m_launchBtn->setUseSelectedIconMode(true);
  m_launchBtn->setMinimumSize({18, 18});
  m_launchBtn->setIconSize({18, 18});
  // One text for all three; the button shows only an icon, so screen readers need the name.
  const QString launchText = tr("Process all pages in this step");
  m_launchBtn->setStatusTip(launchText);
  m_launchBtn->setToolTip(launchText);
  m_launchBtn->setAccessibleName(launchText);
  m_launchBtn->hide();

  connect(m_launchBtn, &QAbstractButton::clicked, this, &StageListView::launchBatchProcessing);

  connect(verticalScrollBar(), &QAbstractSlider::rangeChanged, this, &StageListView::ensureSelectedRowVisible,
          Qt::QueuedConnection);
  connect(verticalScrollBar(), &QAbstractSlider::valueChanged, this, [this]() { placeLaunchButton(selectedRow()); });
}

StageListView::~StageListView() = default;

void StageListView::setStages(const std::shared_ptr<StageSequence>& stages) {
  if (QAbstractItemModel* m = model()) {
    // Q*View classes don't own their models.
    m->deleteLater();
  }

  m_model = new Model(this, stages);
  m_model->setPdfRowEnabled(m_pdfRowEnabled);
  setModel(m_model);

  QHeaderView* hHeader = horizontalHeader();
  QHeaderView* vHeader = verticalHeader();
  hHeader->setSectionResizeMode(0, QHeaderView::Stretch);
  hHeader->setSectionResizeMode(1, QHeaderView::Fixed);
  if (vHeader->count() != 0) {
    // Make the cells in the last column square.
    const int squareSide = vHeader->sectionSize(0);
    hHeader->resizeSection(1, squareSide);
    const int reducedSquareSide = std::max(1, squareSide - 6);
    createBatchAnimationSequence(reducedSquareSide);
  } else {
    // Just to avoid special cases elsewhere.
    createBatchAnimationSequence(1);
  }
  m_curBatchAnimationFrame = 0;

  updateRowSpans();
  // Limit the vertical size to make it just enough to get
  // rid of the scrollbars, but not more.
  int height = verticalHeader()->length();
  height += this->height() - viewport()->height();
  m_sizeHint.setHeight(height);
  QSizePolicy sp(QSizePolicy::Preferred, QSizePolicy::Maximum);
  sp.setVerticalStretch(1);
  setSizePolicy(sp);
  updateGeometry();
}  // StageListView::setStages

int StageListView::pdfRow() const {
  return m_model ? m_model->pdfRow() : -1;
}

void StageListView::setPdfRowEnabled(const bool enabled) {
  m_pdfRowEnabled = enabled;
  if (m_model) {
    m_model->setPdfRowEnabled(enabled);
  }
}

void StageListView::setBatchProcessingPossible(const bool possible) {
  if (m_batchProcessingPossible == possible) {
    return;
  }
  m_batchProcessingPossible = possible;

  if (possible) {
    placeLaunchButton(selectedRow());
  } else {
    removeLaunchButton(selectedRow());
  }
}

void StageListView::setBatchProcessingInProgress(const bool inProgress) {
  if (m_batchProcessingInProgress == inProgress) {
    return;
  }
  m_batchProcessingInProgress = inProgress;

  if (inProgress) {
    removeLaunchButton(selectedRow());
    updateRowSpans();  // Separate columns (the animation is in column 1).
    // Some styles (Oxygen) visually separate items in a selected row.
    // We really don't want that, so we pretend the items are not selected.
    // Same goes for hovered items.
    m_firstColDelegate->flagsForceDisabled(QStyle::State_Selected | QStyle::State_MouseOver);
    m_secondColDelegate->flagsForceDisabled(QStyle::State_Selected | QStyle::State_MouseOver);

    // The window may have moved to a screen with another scaling since the frames were made.
    if (!m_batchAnimationPixmaps.empty()
        && (m_batchAnimationPixmaps.front().devicePixelRatio() != devicePixelRatioF())) {
      createBatchAnimationSequence(qRound(m_batchAnimationPixmaps.front().deviceIndependentSize().width()));
    }
    initiateBatchAnimationFrameRendering();
    m_timerId = startTimer(180);
  } else {
    updateRowSpans();  // Join columns.
    placeLaunchButton(selectedRow());

    m_firstColDelegate->removeChanges(QStyle::State_Selected | QStyle::State_MouseOver);
    m_secondColDelegate->removeChanges(QStyle::State_Selected | QStyle::State_MouseOver);

    if (m_model) {
      m_model->disableBatchProcessingAnimation();
    }
    if (m_timerId != 0) {
      killTimer(m_timerId);
      m_timerId = 0;
    }
  }
}  // StageListView::setBatchProcessingInProgress

void StageListView::timerEvent(QTimerEvent* event) {
  if (event->timerId() != m_timerId) {
    QTableView::timerEvent(event);
    return;
  }

  initiateBatchAnimationFrameRendering();
}

void StageListView::resizeEvent(QResizeEvent* event) {
  QTableView::resizeEvent(event);
  placeLaunchButton(selectedRow());
}

void StageListView::updateGeometries() {
  QTableView::updateGeometries();
  placeLaunchButton(selectedRow());
}

void StageListView::initiateBatchAnimationFrameRendering() {
  if (!m_model || !m_batchProcessingInProgress || m_batchAnimationPixmaps.empty()) {
    return;
  }

  const int selectedRow = this->selectedRow();
  if (selectedRow == -1) {
    return;
  }

  m_curBatchAnimationFrame %= static_cast<int>(m_batchAnimationPixmaps.size());
  m_model->updateBatchProcessingAnimation(selectedRow, m_batchAnimationPixmaps[m_curBatchAnimationFrame]);
  if (++m_curBatchAnimationFrame == static_cast<int>(m_batchAnimationPixmaps.size())) {
    m_curBatchAnimationFrame = 0;
  }
}

void StageListView::selectionChanged(const QItemSelection& selected, const QItemSelection& deselected) {
  // Call the base version.
  QTableView::selectionChanged(selected, deselected);

  if (!deselected.isEmpty()) {
    removeLaunchButton(deselected.front().topLeft().row());
  }

  if (!selected.isEmpty()) {
    placeLaunchButton(selected.front().topLeft().row());
  }
}

void StageListView::ensureSelectedRowVisible() {
  if (QItemSelectionModel* sm = selectionModel()) {
    // This loop won't run more than one iteration.
    const auto selectedRows = sm->selectedRows(0);
    for (const QModelIndex& idx : selectedRows) {
      scrollTo(idx, EnsureVisible);
    }
  }
}

void StageListView::removeLaunchButton(const int row) {
  if (row == -1) {
    return;
  }

  m_launchBtn->hide();
}

void StageListView::placeLaunchButton(int row) {
  if (!m_model || (row < 0) || (row >= m_model->rowCount(QModelIndex()))) {
    return;
  }
  if (!m_batchProcessingPossible || m_batchProcessingInProgress) {
    // Selecting a stage must not bring the button back when there is nothing to start: setBatchProcessingPossible()
    // does nothing when the value stays false.
    m_launchBtn->hide();
    return;
  }
  if (row == pdfRow()) {
    // No batch processing for the PDF.
    m_launchBtn->hide();
    return;
  }

  const QModelIndex idx(m_model->index(row, 0));
  QRect buttonGeometry(visualRect(idx));

  // Place it to the right (assuming height is less than width).
  buttonGeometry.setLeft(buttonGeometry.right() + 1 - buttonGeometry.height());

  m_launchBtn->setGeometry(buttonGeometry);
  m_launchBtn->show();
}

void StageListView::createBatchAnimationSequence(const int squareSide) {
  const int numFrames = 8;
  m_batchAnimationPixmaps.resize(numFrames);

  const QColor headColor = ColorSchemeManager::instance().getColorParam("StageListHead");
  const QColor tailColor = ColorSchemeManager::instance().getColorParam("StageListTail");

  // Rendered in screen pixels, so that the animation stays sharp on scaled screens.
  const qreal dpr = devicePixelRatioF();
  const int deviceSide = std::max(1, qRound(squareSide * dpr));
  BubbleAnimation animation(numFrames);
  for (int i = 0; i < numFrames; ++i) {
    QPixmap& pixmap = m_batchAnimationPixmaps[i];
    if ((pixmap.width() != deviceSide) || (pixmap.height() != deviceSide)) {
      pixmap = QPixmap(deviceSide, deviceSide);
    }
    pixmap.setDevicePixelRatio(dpr);
    pixmap.fill(Qt::transparent);
    animation.nextFrame(headColor, tailColor, &pixmap, QRectF(0.0, 0.0, squareSide, squareSide));
  }
}

void StageListView::updateRowSpans() {
  if (!m_model) {
    return;
  }

  const int count = m_model->rowCount(QModelIndex());
  for (int i = 0; i < count; ++i) {
    setSpan(i, 0, 1, m_batchProcessingInProgress ? 1 : 2);
  }
}

int StageListView::selectedRow() const {
  QItemSelectionModel* sm = selectionModel();
  if (!sm) {
    return -1;
  }
  const QModelIndexList selection(sm->selectedRows(0));
  if (selection.empty()) {
    return -1;
  }
  return selection.front().row();
}

/*========================= StageListView::Model ======================*/

StageListView::Model::Model(QObject* parent, std::shared_ptr<StageSequence> stages)
    : QAbstractTableModel(parent), m_stages(std::move(stages)), m_curSelectedRow(0) {
  assert(m_stages);
}

void StageListView::Model::updateBatchProcessingAnimation(const int selectedRow, const QPixmap& animationFrame) {
  const int maxRow = std::max(selectedRow, m_curSelectedRow);
  m_curSelectedRow = selectedRow;
  m_curAnimationFrame = animationFrame;
  emit dataChanged(index(0, 1), index(maxRow, 1));
}

void StageListView::Model::disableBatchProcessingAnimation() {
  m_curAnimationFrame = QPixmap();
  emit dataChanged(index(0, 1), index(m_curSelectedRow, 1));
}

int StageListView::Model::columnCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : 2;
}

void StageListView::Model::setPdfRowEnabled(const bool enabled) {
  if (m_pdfRowEnabled == enabled) {
    return;
  }
  m_pdfRowEnabled = enabled;
  emit dataChanged(index(pdfRow(), 0), index(pdfRow(), 1));
}

int StageListView::Model::rowCount(const QModelIndex& parent) const {
  // The filters, then the PDF row.
  return parent.isValid() ? 0 : m_stages->count() + 1;
}

QVariant StageListView::Model::data(const QModelIndex& index, const int role) const {
  if (role == Qt::DisplayRole) {
    if (index.column() == 0) {
      if (index.row() == pdfRow()) {
        return StageListView::tr("Export");
      }
      return m_stages->filterAt(index.row())->getName();
    }
  }
  if (role == Qt::UserRole) {
    if (index.column() == 1) {
      if (index.row() <= m_curSelectedRow) {
        return m_curAnimationFrame;
      }
    }
  }
  return QVariant();
}

Qt::ItemFlags StageListView::Model::flags(const QModelIndex& index) const {
  if ((index.row() == pdfRow()) && !m_pdfRowEnabled) {
    // Shown greyed out and can't be selected.
    return Qt::NoItemFlags;
  }
  return QAbstractTableModel::flags(index);
}

/*================= StageListView::LeftColDelegate ===================*/

StageListView::LeftColDelegate::LeftColDelegate(StageListView* view) : SuperClass(view) {}

void StageListView::LeftColDelegate::paint(QPainter* painter,
                                           const QStyleOptionViewItem& option,
                                           const QModelIndex& index) const {
  SuperClass::paint(painter, option, index);
}

/*================= StageListView::RightColDelegate ===================*/

StageListView::RightColDelegate::RightColDelegate(QObject* parent) : SuperClass(parent) {}

void StageListView::RightColDelegate::paint(QPainter* painter,
                                            const QStyleOptionViewItem& option,
                                            const QModelIndex& index) const {
  SuperClass::paint(painter, option, index);

  const QVariant var(index.data(Qt::UserRole));
  if (!var.isNull()) {
    const QPixmap pixmap(var.value<QPixmap>());
    if (!pixmap.isNull()) {
      // In logical pixels; the pixmap may have more for a scaled screen.
      QRect r(QPoint(0, 0), pixmap.deviceIndependentSize().toSize());
      r.moveCenter(option.rect.center());
      painter->drawPixmap(r, pixmap);
    }
  }
}
