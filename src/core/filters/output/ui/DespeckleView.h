// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.


#ifndef SCANTAILOR_OUTPUT_DESPECKLEVIEW_H_
#define SCANTAILOR_OUTPUT_DESPECKLEVIEW_H_

#include <BinaryImage.h>

#include <QImage>
#include <QStackedWidget>
#include <memory>

#include "../DespeckleState.h"
#include "Dpi.h"

class CancelToken;
class DebugImages;
class ProcessingIndicationWidget;
class ImageViewBase;

namespace output {
class DespeckleVisualization;

class DespeckleView : public QStackedWidget {
  Q_OBJECT
 public:
  /**
   * \param despeckleState Describes a particular despeckling.
   * \param visualization Optional despeckle visualization.
   *        If null, it will be reconstructed from \p despeckleState
   *        when this widget becomes visible.
   * \param debug Indicates whether debugging is turned on.
   */
  DespeckleView(const DespeckleState& despeckleState, const DespeckleVisualization& visualization, bool debug);

  /**
   * Deferred constructor: avoids building DespeckleState until the despeckling
   * tab actually becomes visible, constructing it in the background executor.
   */
  DespeckleView(const QImage& outputImage,
                const imageproc::BinaryImage& specklesImage,
                double level,
                const Dpi& dpi,
                bool debug);

  ~DespeckleView() override;

 public slots:

  void despeckleLevelChanged(double level, bool* handled);

 signals:

  void imageViewCreated(ImageViewBase*);

 protected:
  void hideEvent(QHideEvent* evt) override;

  void showEvent(QShowEvent* evt) override;

 private:
  enum AnimationAction { RESET_ANIMATION, RESUME_ANIMATION };

  void initiateDespeckling(AnimationAction animAction);

  void despeckleDone(const DespeckleState& despeckleState,
                     const DespeckleVisualization& visualization,
                     DebugImages* dbg);

  void cancelBackgroundTask();

  void removeImageViewWidget();

  DespeckleState m_despeckleState;
  QImage m_deferredOutputImage;
  imageproc::BinaryImage m_deferredSpecklesImage;
  Dpi m_deferredDpi;
  double m_deferredInitialLevel = 0.0;
  bool m_hasDespeckleState = true;
  std::shared_ptr<CancelToken> m_cancelHandle;
  ProcessingIndicationWidget* m_processingIndicator;
  double m_despeckleLevel;
  bool m_debug;
};
}  // namespace output
#endif  // ifndef SCANTAILOR_OUTPUT_DESPECKLEVIEW_H_
