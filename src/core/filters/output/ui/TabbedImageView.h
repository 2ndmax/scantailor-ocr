// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_TABBEDIMAGEVIEW_H_
#define SCANTAILOR_OUTPUT_TABBEDIMAGEVIEW_H_

#include <QImage>
#include <QPointer>
#include <QScrollBar>
#include <QTabWidget>
#include <QWidget>
#include <memory>
#include <unordered_map>
#include <vector>

#include "../ImageViewTab.h"

class CancelToken;
class ImageViewBase;
class QShortcut;
class TestOutputQt;

namespace output {
class TabbedImageView : public QTabWidget {
  Q_OBJECT
  friend class ::TestOutputQt;

 private:
  using TabImageRectMap = std::unordered_map<ImageViewTab, QRectF, std::hash<int>>;

 public:
  explicit TabbedImageView(QWidget* parent = nullptr);

  ~TabbedImageView() override;

  void addTab(QWidget* widget, const QString& label, ImageViewTab tab, const QString& toolTip);

  void setImageRectMap(std::unique_ptr<TabImageRectMap> tabImageRectMap);

  /**
   * Registers views (Dewarping / Picture Zones) whose downscaled original preview
   * was deferred while another tab is active. The first switch to either tab runs
   * createDownscaledImage() once in the background and shares the resulting QPixmap.
   */
  void setDeferredOrigDownscale(const QImage& origImage, std::vector<QPointer<ImageViewBase>> targets);

 public slots:

  void setCurrentTab(output::ImageViewTab tab);

 signals:

  void tabChanged(output::ImageViewTab tab);

 private slots:

  void tabChangedSlot(int idx);

 private:
  void maybeStartOrigDownscale(ImageViewTab tab);

  void copyViewZoomAndPos(int oldIdx, int newIdx) const;

  QPointF getFocus(const QRectF& rect, const QScrollBar& horBar, const QScrollBar& verBar) const;

  void setFocus(QScrollBar& horBar, QScrollBar& verBar, const QRectF& rect, const QPointF& focal) const;

  std::unordered_map<QWidget*, ImageViewTab> m_registry;
  std::unique_ptr<TabImageRectMap> m_tabImageRectMap;
  int m_prevImageViewTabIndex;

  QImage m_deferredOrigImage;
  std::vector<QPointer<ImageViewBase>> m_deferredOrigTargets;
  std::shared_ptr<CancelToken> m_origDownscaleCancel;
  bool m_origDownscaleStarted = false;

  QShortcut* m_tabShortcuts[5];
};
}  // namespace output
#endif  // ifndef SCANTAILOR_OUTPUT_TABBEDIMAGEVIEW_H_
