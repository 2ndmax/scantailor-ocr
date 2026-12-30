// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_DEBUGIMAGEVIEW_H_
#define SCANTAILOR_CORE_DEBUGIMAGEVIEW_H_

#include <QStackedWidget>
#include <QWidget>
#include <functional>

#include "AutoRemovingFile.h"
#include "IntrusiveList.h"

class QImage;

class DebugImageView : public QStackedWidget, public IntrusiveListHook {
  Q_OBJECT

 public:
  explicit DebugImageView(AutoRemovingFile file,
                          const std::function<QWidget*(const QImage&)>& imageViewFactory
                          = std::function<QWidget*(const QImage&)>(),
                          QWidget* parent = nullptr);

  /**
   * Tells this widget to either display the actual image or just
   * a placeholder.
   */
  void setLive(bool live);

 private:
  class ImageLoadResult;
  class ImageLoader;

  void imageLoaded(const QImage& image);

  AutoRemovingFile m_file;
  std::function<QWidget*(const QImage&)> m_imageViewFactory;
  QWidget* m_placeholderWidget;
  bool m_isLive;
};


#endif  // ifndef SCANTAILOR_CORE_DEBUGIMAGEVIEW_H_
