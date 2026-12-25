// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "TabbedImageView.h"
#include <ImageViewBase.h>

#include <QPixmap>
#include <QShortcut>
#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>

#include "AbstractCommand.h"
#include "BackgroundExecutor.h"
#include "DespeckleView.h"
#include "DownscaledImage.h"
#include "TaskStatus.h"
#include "WidgetUtils.h"

using namespace core;

namespace output {
TabbedImageView::TabbedImageView(QWidget* parent) : QTabWidget(parent), m_prevImageViewTabIndex(0) {
  setProperty("outputTabs", true);
  connect(this, &TabbedImageView::currentChanged, this, &TabbedImageView::tabChangedSlot);
  setStatusTip(tr("Use Ctrl+1 to Ctrl+5 to switch the tabs."));

  m_tabShortcuts[0] = new QShortcut(Qt::CTRL | Qt::Key_1, this);
  m_tabShortcuts[1] = new QShortcut(Qt::CTRL | Qt::Key_2, this);
  m_tabShortcuts[2] = new QShortcut(Qt::CTRL | Qt::Key_3, this);
  m_tabShortcuts[3] = new QShortcut(Qt::CTRL | Qt::Key_4, this);
  m_tabShortcuts[4] = new QShortcut(Qt::CTRL | Qt::Key_5, this);
  for (int i = 0; i < 5; ++i) {
    m_tabShortcuts[i]->setAutoRepeat(false);
    connect(m_tabShortcuts[i], &QShortcut::activated, std::bind(&QTabWidget::setCurrentIndex, this, i));
  }
}

TabbedImageView::~TabbedImageView() {
  if (m_origDownscaleCancel) {
    m_origDownscaleCancel->cancel();
    m_origDownscaleCancel.reset();
  }
}

void TabbedImageView::addTab(QWidget* widget, const QString& label, ImageViewTab tab, const QString& toolTip) {
  const int index = QTabWidget::addTab(widget, label);
  setTabToolTip(index, toolTip);
  m_registry[widget] = tab;

  if (auto* despeckleView = dynamic_cast<DespeckleView*>(widget)) {
    connect(despeckleView, &DespeckleView::imageViewCreated, this,
            [this](ImageViewBase*) { copyViewZoomAndPos(m_prevImageViewTabIndex, currentIndex()); });
  }
}

void TabbedImageView::setCurrentTab(const ImageViewTab tab) {
  const int cnt = count();
  for (int i = 0; i < cnt; ++i) {
    QWidget* wgt = widget(i);
    auto it = m_registry.find(wgt);
    if (it != m_registry.end()) {
      if (it->second == tab) {
        setCurrentIndex(i);
        break;
      }
    }
  }
}

void TabbedImageView::tabChangedSlot(const int idx) {
  QWidget* wgt = widget(idx);
  auto it = m_registry.find(wgt);
  if (it != m_registry.end()) {
    maybeStartOrigDownscale(it->second);
    emit tabChanged(it->second);
  }

  copyViewZoomAndPos(m_prevImageViewTabIndex, idx);

  if (WidgetUtils::castOrFindChild<ImageViewBase*>(widget(idx)) != nullptr) {
    m_prevImageViewTabIndex = idx;
  }
}

void TabbedImageView::setDeferredOrigDownscale(const QImage& origImage, std::vector<QPointer<ImageViewBase>> targets) {
  m_deferredOrigImage = origImage;
  m_deferredOrigTargets = std::move(targets);
  m_origDownscaleStarted = false;

  const auto it = m_registry.find(currentWidget());
  if (it != m_registry.end()) {
    maybeStartOrigDownscale(it->second);
  }
}

void TabbedImageView::maybeStartOrigDownscale(const ImageViewTab tab) {
  if (((tab != TAB_DEWARPING) && (tab != TAB_PICTURE_ZONES)) || m_origDownscaleStarted
      || m_deferredOrigImage.isNull()) {
    return;
  }

  m_origDownscaleStarted = true;
  m_origDownscaleCancel = std::make_shared<CancelToken>();

  QPointer<TabbedImageView> owner(this);
  auto cancel = m_origDownscaleCancel;
  const QImage origImage = m_deferredOrigImage;
  ImageViewBase::backgroundExecutor().enqueueTask(
      makeCommand<BackgroundExecutor::TaskResultPtr>([owner, cancel, origImage]() -> BackgroundExecutor::TaskResultPtr {
        if (cancel->isCancelled()) {
          return nullptr;
        }
        const QImage downscaled = createDownscaledImage(origImage);
        if (cancel->isCancelled()) {
          return nullptr;
        }
        return makeCommand<void>([owner, cancel, downscaled]() {
          if (cancel->isCancelled() || !owner) {
            return;
          }
          const QPixmap pixmap = QPixmap::fromImage(downscaled);
          for (const QPointer<ImageViewBase>& target : owner->m_deferredOrigTargets) {
            if (target) {
              target->setDownscaledPixmap(pixmap);
            }
          }
          owner->m_deferredOrigImage = QImage();
        });
      }));
}

void TabbedImageView::setImageRectMap(std::unique_ptr<TabImageRectMap> tabImageRectMap) {
  m_tabImageRectMap = std::move(tabImageRectMap);
}

void TabbedImageView::copyViewZoomAndPos(const int oldIdx, const int newIdx) const {
  if (m_tabImageRectMap == nullptr) {
    return;
  }

  const auto oldTabIt = m_registry.find(widget(oldIdx));
  const auto newTabIt = m_registry.find(widget(newIdx));
  if ((oldTabIt == m_registry.end()) || (newTabIt == m_registry.end())) {
    return;
  }

  const auto oldRectIt = m_tabImageRectMap->find(oldTabIt->second);
  const auto newRectIt = m_tabImageRectMap->find(newTabIt->second);
  if ((oldRectIt == m_tabImageRectMap->end()) || (newRectIt == m_tabImageRectMap->end())) {
    return;
  }
  const QRectF& oldViewRect = oldRectIt->second;
  const QRectF& newViewRect = newRectIt->second;

  auto* oldImageView = WidgetUtils::castOrFindChild<ImageViewBase*>(widget(oldIdx));
  auto* newImageView = WidgetUtils::castOrFindChild<ImageViewBase*>(widget(newIdx));
  if ((oldImageView == nullptr) || (newImageView == nullptr)) {
    return;
  }
  if (oldImageView == newImageView) {
    return;
  }

  if (oldViewRect.isEmpty() || newViewRect.isEmpty()) {
    return;
  }

  if (oldImageView->zoomLevel() != 1.0) {
    const double oldExtent = std::max(oldViewRect.width(), oldViewRect.height());
    if (oldExtent <= 0.0) {
      return;
    }
    const QPointF viewFocus
        = getFocus(oldViewRect, *oldImageView->horizontalScrollBar(), *oldImageView->verticalScrollBar());
    const double zoomFactor = std::max(newViewRect.width(), newViewRect.height()) / oldExtent;
    newImageView->setZoomLevel(qMax(1., oldImageView->zoomLevel() * zoomFactor));
    setFocus(*newImageView->horizontalScrollBar(), *newImageView->verticalScrollBar(), newViewRect, viewFocus);
  }
}

QPointF TabbedImageView::getFocus(const QRectF& rect, const QScrollBar& horBar, const QScrollBar& verBar) const {
  if ((rect.width() <= 0.0) || (rect.height() <= 0.0)) {
    return rect.center();
  }
  const int horBarLength = horBar.maximum() - horBar.minimum() + horBar.pageStep();
  const int verBarLength = verBar.maximum() - verBar.minimum() + verBar.pageStep();

  const qreal x = (horBarLength > 0)
                      ? (((horBar.value() + (horBar.pageStep() / 2.0)) / horBarLength) * rect.width() + rect.left())
                      : rect.center().x();
  const qreal y = (verBarLength > 0)
                      ? (((verBar.value() + (verBar.pageStep() / 2.0)) / verBarLength) * rect.height() + rect.top())
                      : rect.center().y();
  return QPointF(x, y);
}

void TabbedImageView::setFocus(QScrollBar& horBar, QScrollBar& verBar, const QRectF& rect, const QPointF& focal) const {
  if ((rect.width() <= 0.0) || (rect.height() <= 0.0)) {
    return;
  }
  const int horBarLength = horBar.maximum() - horBar.minimum() + horBar.pageStep();
  const int verBarLength = verBar.maximum() - verBar.minimum() + verBar.pageStep();

  if (horBarLength > 0) {
    int horValue = static_cast<int>(
        std::round(((focal.x() - rect.left()) / rect.width()) * horBarLength - (horBar.pageStep() / 2.0)));
    horValue = qBound(horBar.minimum(), horValue, horBar.maximum());
    horBar.setValue(horValue);
  }
  if (verBarLength > 0) {
    int verValue = static_cast<int>(
        std::round(((focal.y() - rect.top()) / rect.height()) * verBarLength - (verBar.pageStep() / 2.0)));
    verValue = qBound(verBar.minimum(), verValue, verBar.maximum());
    verBar.setValue(verValue);
  }
}
}  // namespace output
