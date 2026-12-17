// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "MainAreaViewHost.h"

#include <QLayout>
#include <QScrollBar>
#include <QStackedLayout>
#include <QTimer>
#include <QWidget>
#include <utility>

#include "AutoRemovingFile.h"
#include "DebugImageView.h"
#include "DebugImages.h"
#include "ImageViewBase.h"
#include "TabbedDebugImages.h"
#include "WidgetUtils.h"
#include "filters/output/ui/TabbedImageView.h"

MainAreaViewHost::MainAreaViewHost(QWidget* container)
    : m_layout(new QStackedLayout(container)), m_tabbedDebugImages(std::make_unique<TabbedDebugImages>()) {
  m_layout->setStackingMode(QStackedLayout::StackAll);
}

MainAreaViewHost::~MainAreaViewHost() = default;

void MainAreaViewHost::removeWidgetsFromLayout(QLayout* layout) {
  QLayoutItem* child;
  while ((child = layout->takeAt(0))) {
    if (QWidget* widget = child->widget()) {
      widget->hide();
    }
    delete child;
  }
}

ImageViewBase* MainAreaViewHost::findPrimaryImageView(QWidget* root) {
  if (!root) {
    return nullptr;
  }
  if (auto* tabs = qobject_cast<output::TabbedImageView*>(root)) {
    QWidget* const page = tabs->currentWidget();
    return page ? core::WidgetUtils::castOrFindChild<ImageViewBase*>(page) : nullptr;
  }
  return core::WidgetUtils::castOrFindChild<ImageViewBase*>(root);
}

void MainAreaViewHost::applySavedViewState(ImageViewBase* view, const SavedViewState& state) {
  if (!view) {
    return;
  }
  view->setZoomLevel(state.zoom);
  if (!state.hasScrollNorm) {
    return;
  }
  QScrollBar* const h = view->horizontalScrollBar();
  QScrollBar* const v = view->verticalScrollBar();
  const int hr = h->maximum() - h->minimum();
  const int vr = v->maximum() - v->minimum();
  if ((hr <= 0) || (vr <= 0)) {
    return;
  }
  const double nx = qBound(0.0, state.scrollNormX, 1.0);
  const double ny = qBound(0.0, state.scrollNormY, 1.0);
  h->setValue(h->minimum() + qRound(nx * hr));
  v->setValue(v->minimum() + qRound(ny * vr));
}

void MainAreaViewHost::saveCurrentViewState() {
  if (m_layout->count() <= 0) {
    return;
  }
  ImageViewBase* const oldView = findPrimaryImageView(m_layout->widget(0));
  if (!oldView) {
    return;
  }
  m_savedViewState.zoom = oldView->zoomLevel();
  QScrollBar* const h = oldView->horizontalScrollBar();
  QScrollBar* const v = oldView->verticalScrollBar();
  const int hr = h->maximum() - h->minimum();
  const int vr = v->maximum() - v->minimum();
  if ((hr > 0) && (vr > 0)) {
    m_savedViewState.hasScrollNorm = true;
    m_savedViewState.scrollNormX = double(h->value() - h->minimum()) / hr;
    m_savedViewState.scrollNormY = double(v->value() - v->minimum()) / vr;
  } else {
    m_savedViewState.hasScrollNorm = false;
  }
}

void MainAreaViewHost::scheduleViewStateRestore(const QPointer<ImageViewBase>& view) {
  if (view.isNull()) {
    return;
  }
  const SavedViewState state = m_savedViewState;
  QTimer::singleShot(0, view.data(), [view, state]() {
    if (!view.isNull()) {
      applySavedViewState(view.data(), state);
    }
  });
}

void MainAreaViewHost::showDebugImageTabs(QWidget* widget, DebugImages* debugImages) {
  m_tabbedDebugImages->addTab(widget, QStringLiteral("Main"));
  AutoRemovingFile file;
  QString label;
  while (!(file = debugImages->retrieveNext(&label)).get().isNull()) {
    QWidget* view = new DebugImageView(std::move(file));
    m_cleanup.add(view);
    m_tabbedDebugImages->addTab(view, label);
  }
  m_tabbedDebugImages->show();
  m_layout->addWidget(m_tabbedDebugImages.get());
}

void MainAreaViewHost::setWidget(QWidget* widget,
                                 const bool takeOwnership,
                                 DebugImages* debugImages,
                                 const bool overlay) {
  if (!overlay) {
    saveCurrentViewState();
    clear();
  }
  if (takeOwnership) {
    m_cleanup.add(widget);
  }
  if (debugImages && !debugImages->empty()) {
    showDebugImageTabs(widget, debugImages);
    return;
  }
  if (widget != m_layout->currentWidget()) {
    widget->show();
    m_layout->addWidget(widget);
    if (overlay) {
      m_layout->setCurrentWidget(widget);
    }
    if (ImageViewBase* newView = findPrimaryImageView(widget)) {
      scheduleViewStateRestore(QPointer<ImageViewBase>(newView));
    }
  }
}

void MainAreaViewHost::clear() {
  detach();
  m_cleanup.clear();
}

void MainAreaViewHost::detach() {
  removeWidgetsFromLayout(m_layout);
  m_tabbedDebugImages->clear();
}

bool MainAreaViewHost::contains(const QWidget* widget) const {
  return m_layout->indexOf(const_cast<QWidget*>(widget)) != -1;
}

bool MainAreaViewHost::hasImageView() const {
  return core::WidgetUtils::castOrFindChild<ImageViewBase*>(m_layout->widget(0)) != nullptr;
}
