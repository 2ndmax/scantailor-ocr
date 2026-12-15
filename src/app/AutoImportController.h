// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_AUTOIMPORTCONTROLLER_H_
#define SCANTAILOR_APP_AUTOIMPORTCONTROLLER_H_

#include <QObject>
#include <QString>
#include <QStringList>
#include <functional>
#include <memory>
#include <set>
#include <vector>

#include "AutoImportPanel.h"
#include "BeforeOrAfter.h"
#include "ImageFileInfo.h"
#include "ImageId.h"
#include "NonCopyable.h"
#include "PageId.h"
#include "PageInfo.h"
#include "PageView.h"
#include "ScanInsertion.h"

class QShortcut;
class QVBoxLayout;
class QWidget;
class ScanFolderWatcher;
class ScannerClient;
class ScannerPanel;
struct ProjectSession;

/**
 * Coordinates watched-folder auto-import, scanner integration, scan insertion/replacement modes,
 * and deferred scans on behalf of MainWindow.
 */
class AutoImportController : public QObject {
  DECLARE_NON_COPYABLE(AutoImportController)
  Q_OBJECT

 public:
  struct Host {
    QWidget* parentWindow = nullptr;
    std::function<bool()> isPanelVisible;
    std::function<bool()> canImportNow;
    std::function<ProjectSession*()> session;
    std::function<QString()> projectFile;
    std::function<PageView()> currentView;
    std::function<PageInfo()> selectionLeader;
    std::function<std::set<PageId>()> selectedPages;
    std::function<PageInfo()> firstPage;
    std::function<std::vector<PageInfo>(const std::vector<ImageFileInfo>&, BeforeOrAfter, ImageId)> insertFiles;
    std::function<void(const std::set<PageId>&)> removePages;
    std::function<void(const PageId&, bool ensureVisible)> goToPage;
    std::function<void(const QString&)> saveProject;
  };

  AutoImportController(QWidget* panelContainer, QVBoxLayout* panelLayout, Host host, QObject* parent = nullptr);

  ~AutoImportController() override;

  void shutdown();

  void stopWatchingAndClear();

  void setImportDir(const QString& dir);

  bool startAutoImport(const QString& dir, bool chooseExistingImages);

  void updatePanel();

  void updateReplaceSelection();

  void onPageSelected(const QString& imageFilePath);

  void onPagesRemoved();

  void importDeferredScans();

  bool isImportingScan() const { return m_importingScan; }

  int& ignoreAnchorSelectionCounter() { return m_ignoreAnchorSelection; }

 private slots:
  void autoImportToggled(bool importing);

  void changeAutoImportDirectory();

  void importModeChanged(AutoImportPanel::Mode mode);

  void scanReady(const ImageFileInfo& file);

  void scanFailed(const QString& filePath, const QStringList& reasons);

  void refreshScannerList();

  void openScannerPreview();

  void startDirectScan();

 private:
  void resetImportMode();

  std::vector<ImageId> imagesToReplace(bool* contiguous) const;

  bool isImageInProject(const QString& filePath) const;

  ImageFileInfo renameScan(const ImageFileInfo& file, const QString& newName);

  void showImportWarning(const QString& text);

  void moveReplacedImage(const QString& filePath);

  void prepareScanInsertion(const ImageFileInfo& scan,
                            ImageFileInfo* file,
                            BeforeOrAfter* beforeOrAfter,
                            ImageId* existing,
                            std::vector<ImageId>* replacedImages);

  void removeReplacedScanImages(const std::vector<ImageId>& replacedImages, const std::vector<PageInfo>& insertedPages);

  void importScan(const ImageFileInfo& scan);

  QString nextScanFilePath() const;

  void onDirectScanFinished(const QString& filePath);

  Host m_host;
  /** The "Automatic import" panel above the options of the first step; owned by the options area. */
  AutoImportPanel* m_autoImportPanel = nullptr;
  ScannerPanel* m_scannerPanel = nullptr;
  std::unique_ptr<ScannerClient> m_scannerClient;
  QShortcut* m_scanShortcut = nullptr;
  bool m_directScanInProgress = false;
  std::unique_ptr<ScanFolderWatcher> m_scanWatcher;
  /** The folder shown in the panel, watched while importing is on. */
  QString m_importDir;
  /** Scans that arrived while they couldn't be imported (see canImportNow), in their order. */
  std::vector<ImageFileInfo> m_deferredScans;
  /** Whether importScan() is running; its questions run a nested event loop in which more scans may arrive. */
  bool m_importingScan = false;
  AutoImportPanel::Mode m_importMode = AutoImportPanel::APPEND;
  ScanInsertionAnchor m_insertAnchor;
  /** While non-zero, page selections don't move the anchor, e.g. while removing pages. */
  int m_ignoreAnchorSelection = 0;
};

#endif  // SCANTAILOR_APP_AUTOIMPORTCONTROLLER_H_
