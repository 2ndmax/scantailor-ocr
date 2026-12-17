// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_MAINAREAVIEWHOST_H_
#define SCANTAILOR_APP_MAINAREAVIEWHOST_H_

#include <QObjectCleanupHandler>
#include <QPointer>
#include <memory>

class DebugImages;
class ImageViewBase;
class QLayout;
class QStackedLayout;
class QWidget;
class TabbedDebugImages;

/**
 * \brief Hosts the active image/status widget in the main area, preserving zoom/scroll state and debug tabs.
 */
class MainAreaViewHost {
 public:
  explicit MainAreaViewHost(QWidget* container);
  ~MainAreaViewHost();

  void setWidget(QWidget* widget, bool takeOwnership, DebugImages* debugImages = nullptr, bool overlay = false);
  void clear();
  void detach();

  bool contains(const QWidget* widget) const;
  bool hasImageView() const;

  static void removeWidgetsFromLayout(QLayout* layout);

 private:
  struct SavedViewState {
    double zoom = 1.0;
    bool hasScrollNorm = false;
    double scrollNormX = 0.5;
    double scrollNormY = 0.5;
  };

  static ImageViewBase* findPrimaryImageView(QWidget* root);
  static void applySavedViewState(ImageViewBase* view, const SavedViewState& state);

  void saveCurrentViewState();
  void scheduleViewStateRestore(const QPointer<ImageViewBase>& view);
  void showDebugImageTabs(QWidget* widget, DebugImages* debugImages);

  QStackedLayout* m_layout = nullptr;
  std::unique_ptr<TabbedDebugImages> m_tabbedDebugImages;
  QObjectCleanupHandler m_cleanup;
  SavedViewState m_savedViewState;
};

#endif  // SCANTAILOR_APP_MAINAREAVIEWHOST_H_
