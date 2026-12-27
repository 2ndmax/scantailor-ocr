// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_EXPORTSTAGECONTROLLER_H_
#define SCANTAILOR_APP_EXPORTSTAGECONTROLLER_H_

#include <QObject>
#include <QString>
#include <functional>
#include <memory>
#include <set>

#include "NonCopyable.h"
#include "PageId.h"

class ExportView;
class QDockWidget;
class QMainWindow;
class QStackedLayout;
class QWidget;
class WorkspaceState;

/**
 * \brief Coordinates the Export stage dock, ExportView lifecycle, and host window integration.
 */
class ExportStageController : public QObject {
  DECLARE_NON_COPYABLE(ExportStageController)
  Q_OBJECT

 public:
  struct Host {
    Host(QMainWindow* mainWindow, WorkspaceState& state) : window(mainWindow), workspace(state) {}

    QMainWindow* window = nullptr;
    WorkspaceState& workspace;
    QStackedLayout* optionsFrameLayout = nullptr;
    QDockWidget* filterDock = nullptr;
    QDockWidget* thumbnailsDock = nullptr;
    QString dockTitle;
    std::function<QString()> projectFile;
    std::function<void()> updateActionStates;
    std::function<void()> updateMainArea;
    std::function<void()> removeFilterOptionsWidget;
    std::function<void()> removeImageWidget;
    std::function<bool(const QWidget*)> mainAreaContains;
    std::function<void(QWidget*)> showInMainArea;
    std::function<void(bool)> onRunningChanged;
    std::function<void()> onProjectOptionsChanged;
    std::function<void(const std::set<PageId>&)> outputMissingPages;
    std::function<void()> importDeferredScans;
    std::function<bool()> thumbnailsDockInitialWidthApplied;
  };

  explicit ExportStageController(Host host, QObject* parent = nullptr);

  ~ExportStageController() override;

  QDockWidget* dockWidget() const { return m_dockWidget; }

  const ExportView* view() const { return m_view.get(); }

  bool isRunning() const;

  void cancelAndWait();

  void enter();

  void leave();

  void reset();

  void hideDock();

  void detach();

  void showInWindow();

  void retranslate(const QString& dockTitle);

 private:
  void onOutputMissingPagesRequested();

  Host m_host;
  QDockWidget* m_dockWidget = nullptr;
  QStackedLayout* m_panelLayout = nullptr;
  std::unique_ptr<ExportView> m_view;
  bool m_dockInitialWidthApplied = false;
};

#endif  // SCANTAILOR_APP_EXPORTSTAGECONTROLLER_H_
