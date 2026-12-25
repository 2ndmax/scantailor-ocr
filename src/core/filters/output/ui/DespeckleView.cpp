// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "DespeckleView.h"

#include <QDebug>
#include <QPointer>
#include <utility>

#include "../DespeckleVisualization.h"
#include "../OutputMargins.h"
#include "AbstractCommand.h"
#include "BackgroundExecutor.h"
#include "BackgroundTask.h"
#include "BasicImageView.h"
#include "DebugImagesImpl.h"
#include "Despeckle.h"
#include "ImageViewBase.h"
#include "ProcessingIndicationWidget.h"
#include "TabbedDebugImages.h"
#include "TaskStatus.h"

using namespace imageproc;

namespace output {
/*============================ DespeckleView ==============================*/

DespeckleView::DespeckleView(const DespeckleState& despeckleState,
                             const DespeckleVisualization& visualization,
                             bool debug)
    : m_despeckleState(despeckleState),
      m_hasDespeckleState(!despeckleState.isNull()),
      m_processingIndicator(new ProcessingIndicationWidget(this)),
      m_despeckleLevel(despeckleState.level()),
      m_debug(debug) {
  addWidget(m_processingIndicator);

  if (!visualization.isNull()) {
    // Create the image view.
    auto* const imageView = new BasicImageView(visualization.image(), visualization.downscaledImage(), OutputMargins());
    setCurrentIndex(addWidget(imageView));
  }
}

DespeckleView::DespeckleView(const QImage& outputImage,
                             const imageproc::BinaryImage& specklesImage,
                             const double level,
                             const Dpi& dpi,
                             const bool debug)
    : m_deferredOutputImage(outputImage),
      m_deferredSpecklesImage(specklesImage),
      m_deferredDpi(dpi),
      m_deferredInitialLevel(level),
      m_hasDespeckleState(false),
      m_processingIndicator(new ProcessingIndicationWidget(this)),
      m_despeckleLevel(level),
      m_debug(debug) {
  addWidget(m_processingIndicator);
}

DespeckleView::~DespeckleView() {
  cancelBackgroundTask();
}

void DespeckleView::despeckleLevelChanged(const double newLevel, bool* handled) {
  if (isVisible()) {
    *handled = true;
  }
  if (newLevel == m_despeckleLevel) {
    return;
  }

  m_despeckleLevel = newLevel;

  if (isVisible()) {
    if (currentWidget() == m_processingIndicator) {
      initiateDespeckling(RESUME_ANIMATION);
    } else {
      initiateDespeckling(RESET_ANIMATION);
    }
  }
}

void DespeckleView::hideEvent(QHideEvent* evt) {
  QStackedWidget::hideEvent(evt);
  // We don't want background despeckling to continue when user
  // switches to another tab.
  cancelBackgroundTask();
}

void DespeckleView::showEvent(QShowEvent* evt) {
  QStackedWidget::showEvent(evt);

  if (currentWidget() == m_processingIndicator) {
    initiateDespeckling(RESET_ANIMATION);
  }
}

void DespeckleView::initiateDespeckling(const AnimationAction animAction) {
  removeImageViewWidget();
  if (animAction == RESET_ANIMATION) {
    m_processingIndicator->resetAnimation();
  } else {
    m_processingIndicator->processingRestartedEffect();
  }

  cancelBackgroundTask();
  m_cancelHandle = std::make_shared<CancelToken>();

  QPointer<DespeckleView> owner(this);
  auto cancelHandle = m_cancelHandle;
  const bool hasState = m_hasDespeckleState;
  DespeckleState state = m_despeckleState;
  const QImage deferredOutput = m_deferredOutputImage;
  const imageproc::BinaryImage deferredSpeckles = m_deferredSpecklesImage;
  const Dpi deferredDpi = m_deferredDpi;
  const double deferredInitialLevel = m_deferredInitialLevel;
  const double level = m_despeckleLevel;
  const bool debug = m_debug;
  ImageViewBase::backgroundExecutor().enqueueTask(makeCommand<BackgroundExecutor::TaskResultPtr>(
      [owner, cancelHandle, hasState, state, deferredOutput, deferredSpeckles, deferredDpi, deferredInitialLevel, level,
       debug]() mutable -> BackgroundExecutor::TaskResultPtr {
        try {
          std::unique_ptr<DebugImages> dbg = debug ? std::make_unique<DebugImagesImpl>() : nullptr;
          cancelHandle->throwIfCancelled();
          if (!hasState) {
            state = DespeckleState(deferredOutput, deferredSpeckles, deferredInitialLevel, deferredDpi);
            cancelHandle->throwIfCancelled();
          }
          state = state.redespeckle(level, *cancelHandle, dbg.get());
          cancelHandle->throwIfCancelled();
          DespeckleVisualization visualization(state.visualize());
          cancelHandle->throwIfCancelled();
          return makeCommand<void>([owner, cancelHandle, state, visualization, dbg = std::move(dbg)]() {
            if (!cancelHandle->isCancelled() && owner) {
              // The debug images are only lent for this call; this result keeps owning them.
              owner->despeckleDone(state, visualization, dbg.get());
            }
          });
        } catch (const CancelToken::Cancelled&) {
          return nullptr;
        }
      }));
}

void DespeckleView::despeckleDone(const DespeckleState& despeckleState,
                                  const DespeckleVisualization& visualization,
                                  DebugImages* dbg) {
  assert(!visualization.isNull());

  m_despeckleState = despeckleState;
  m_hasDespeckleState = true;
  m_deferredOutputImage = QImage();
  m_deferredSpecklesImage = BinaryImage();

  removeImageViewWidget();

  auto mainView
      = std::make_unique<BasicImageView>(visualization.image(), visualization.downscaledImage(), OutputMargins());
  BasicImageView* const mainViewPtr = mainView.get();

  std::unique_ptr<QWidget> widget;
  if (dbg && !dbg->empty()) {
    auto tabWidget = std::make_unique<TabbedDebugImages>();
    tabWidget->addTab(mainView.release(), tr("Main"));
    AutoRemovingFile file;
    QString label;
    while (!(file = dbg->retrieveNext(&label)).get().isNull()) {
      tabWidget->addTab(new DebugImageView(std::move(file)), label);
    }
    widget = std::move(tabWidget);
  } else {
    widget = std::move(mainView);
  }

  setCurrentIndex(addWidget(widget.release()));
  emit imageViewCreated(mainViewPtr);
}

void DespeckleView::cancelBackgroundTask() {
  if (m_cancelHandle) {
    m_cancelHandle->cancel();
    m_cancelHandle.reset();
  }
}

void DespeckleView::removeImageViewWidget() {
  // Widget 0 is always m_processingIndicator, so we start with 1.
  // Also, normally there can't be more than 2 widgets, but just in case ...
  while (count() > 1) {
    QWidget* wgt = widget(1);
    removeWidget(wgt);
    delete wgt;
  }
}
}  // namespace output
