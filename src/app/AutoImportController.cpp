// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "AutoImportController.h"

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QSet>
#include <QShortcut>
#include <QVBoxLayout>
#include <optional>
#include <utility>

#include "AutoImportUtils.h"
#include "PageSequence.h"
#include "PartlyAddedFilesMessage.h"
#include "ProjectFilesDialog.h"
#include "ProjectPages.h"
#include "ScanFolderWatcher.h"
#include "ScannerPanel.h"
#include "ScannerPreviewDialog.h"
#include "ThumbnailSequence.h"
#include "WorkspaceState.h"
#include "scanner/ScannerClient.h"

AutoImportController::AutoImportController(QWidget* panelContainer,
                                           QVBoxLayout* panelLayout,
                                           Host host,
                                           QObject* parent)
    : QObject(parent), m_host(std::move(host)) {
  // Above the options of the step, so it is there even while the project has no pages.
  m_autoImportPanel = new AutoImportPanel(panelContainer);
  panelLayout->insertWidget(0, m_autoImportPanel);
  m_autoImportPanel->hide();

  const bool hasScanner = ScannerClient::hasAvailableHelpers();
  m_autoImportPanel->setScannerAvailable(hasScanner);
  if (hasScanner) {
    m_scannerPanel = new ScannerPanel(panelContainer);
    panelLayout->insertWidget(1, m_scannerPanel);
    m_scannerPanel->hide();

    m_scannerClient = std::make_unique<ScannerClient>();
    m_scanShortcut = new QShortcut(QKeySequence(Qt::Key_F5), m_host.parentWindow);
    m_scanShortcut->setContext(Qt::WindowShortcut);
    connect(m_scanShortcut, &QShortcut::activated, this, &AutoImportController::startDirectScan);

    connect(m_scannerPanel, &ScannerPanel::refreshRequested, this, &AutoImportController::refreshScannerList);
    connect(m_scannerPanel, &ScannerPanel::sourceSelected, this, [this](const ScannerInfo& source) {
      m_scannerPanel->setBusy(true, tr("Connecting to scanner..."));
      m_scannerClient->openSource(source);
    });
    connect(m_scannerPanel, &ScannerPanel::previewRequested, this, &AutoImportController::openScannerPreview);
    connect(m_scannerPanel, &ScannerPanel::scanRequested, this, &AutoImportController::startDirectScan);

    connect(m_scannerClient.get(), &ScannerClient::sourcesListed, this,
            [this](const QList<ScannerInfo>& sources, const QString& warning) {
              m_scannerPanel->setBusy(false);
              m_scannerPanel->setSources(sources, warning);
            });
    connect(m_scannerClient.get(), &ScannerClient::sessionOpened, this,
            [this](const ScannerInfo& source, const ScannerCapabilities& caps) {
              m_scannerPanel->setBusy(false);
              m_scannerPanel->setCapabilities(source, caps);
              updatePanel();
            });
    connect(m_scannerClient.get(), &ScannerClient::scanProgress, this, [this](const QString& stage) {
      if (!m_directScanInProgress) {
        return;
      }
      if (stage == QLatin1String("started")) {
        m_scannerPanel->setStatusText(tr("Scanning..."));
      } else if (stage == QLatin1String("transferring")) {
        m_scannerPanel->setStatusText(tr("Transferring image..."));
      } else if (stage == QLatin1String("saved")) {
        m_scannerPanel->setStatusText(tr("Importing scan..."));
      }
    });
    connect(m_scannerClient.get(), &ScannerClient::previewFinished, this, [this]() { updatePanel(); });
    connect(m_scannerClient.get(), &ScannerClient::scanFinished, this, [this](const QString& path, const ScanAreaMm&) {
      if (!m_directScanInProgress) {
        return;
      }
      m_directScanInProgress = false;
      m_scannerPanel->setBusy(false);
      onDirectScanFinished(path);
      updatePanel();
    });
    connect(m_scannerClient.get(), &ScannerClient::errorOccurred, this, [this](const QString& message) {
      m_directScanInProgress = false;
      m_scannerPanel->setBusy(false);
      m_scannerPanel->setStatusText(message, true);
      updatePanel();
    });
  }

  m_scanWatcher = std::make_unique<ScanFolderWatcher>();
  connect(m_autoImportPanel, &AutoImportPanel::importToggled, this, &AutoImportController::autoImportToggled);
  connect(m_autoImportPanel, &AutoImportPanel::changeDirectoryRequested, this,
          &AutoImportController::changeAutoImportDirectory);
  connect(m_autoImportPanel, &AutoImportPanel::modeChanged, this, &AutoImportController::importModeChanged);
  connect(m_scanWatcher.get(), &ScanFolderWatcher::imageReady, this, &AutoImportController::scanReady);
  connect(m_scanWatcher.get(), &ScanFolderWatcher::imageFailed, this, &AutoImportController::scanFailed);
}

AutoImportController::~AutoImportController() = default;

void AutoImportController::shutdown() {
  // Waits for an image still being loaded.
  m_scanWatcher.reset();
  if (m_scannerClient) {
    m_scannerClient->shutdown();
    m_scannerClient.reset();
  }
}

void AutoImportController::stopWatchingAndClear() {
  if (m_scanWatcher) {
    m_scanWatcher->stop();
  }
  m_deferredScans.clear();
  resetImportMode();
}

void AutoImportController::setImportDir(const QString& dir) {
  m_importDir = dir;
}

void AutoImportController::updatePanel() {
  if (!m_autoImportPanel) {
    return;
  }
  const auto& session = m_host.workspace.session();
  const QString projectFile = m_host.projectFile();
  const bool visible = m_host.workspace.showImportPanel();
  m_autoImportPanel->setVisible(visible);
  m_autoImportPanel->setImportPossible(!projectFile.isEmpty());
  m_autoImportPanel->setImporting(m_scanWatcher && m_scanWatcher->isWatching());
  m_autoImportPanel->setDirectory(m_importDir);
  m_autoImportPanel->setScansWithoutDpi(auto_import_utils::countImagesWithoutDpi(*session.pages));
  m_autoImportPanel->setInsertingPossible(session.pages->numImages() > 0);
  m_autoImportPanel->setMode(m_importMode);
  updateReplaceSelection();

  if (m_scannerPanel) {
    m_scannerPanel->setVisible(visible);
    const bool busy = m_scannerClient && m_scannerClient->isBusy();
    m_scannerPanel->setBusy(busy);
    const bool canDirectScan = visible && canImportNow() && !projectFile.isEmpty() && !m_importDir.isEmpty() && !busy;
    m_scannerPanel->setScanEnabled(canDirectScan);
    if (m_scanShortcut) {
      m_scanShortcut->setEnabled(canDirectScan && m_scannerClient->isSessionOpen());
    }
  }
}

void AutoImportController::updateReplaceSelection() {
  if (!m_autoImportPanel) {
    return;
  }
  bool contiguous = false;
  const std::vector<ImageId> images = imagesToReplace(&contiguous);
  m_autoImportPanel->setReplaceSelection(static_cast<int>(images.size()), contiguous);
}

void AutoImportController::onPageSelected(const QString& imageFilePath) {
  if (m_host.workspace.scanAnchorFollowsSelection()) {
    m_insertAnchor.pageSelected(imageFilePath);
  }
  updateReplaceSelection();
}

void AutoImportController::onPagesRemoved() {
  // New scans can't be inserted after a removed page.
  if ((m_importMode == AutoImportPanel::INSERT_AFTER)
      && (!isImageInProject(m_insertAnchor.anchorFile()) || !isImageInProject(m_insertAnchor.insertAfterFile()))) {
    resetImportMode();
  }
  updatePanel();
}

void AutoImportController::importModeChanged(const AutoImportPanel::Mode mode) {
  m_insertAnchor.clear();
  if (mode == AutoImportPanel::INSERT_AFTER) {
    const PageInfo selected(m_host.thumbnails.selectionLeader());
    if (selected.isNull()) {
      resetImportMode();
      return;
    }
    // The page selected now is the anchor.
    m_insertAnchor.start(selected.imageId().filePath());
  }
  m_importMode = mode;
}

void AutoImportController::resetImportMode() {
  m_importMode = AutoImportPanel::APPEND;
  m_insertAnchor.clear();
  if (m_autoImportPanel) {
    m_autoImportPanel->setMode(m_importMode);
  }
}

std::vector<ImageId> AutoImportController::imagesToReplace(bool* contiguous) const {
  // Images, not files: a page of a multi-page file is an image of its own.
  std::set<ImageId> selectedImages;
  for (const PageId& page : m_host.thumbnails.selectedItems()) {
    selectedImages.insert(page.imageId());
  }

  // The images in the order of the project, each once (both pages of a two-page scan are one
  // image). Not in the order of the thumbnails, which may be sorted by size or the like.
  std::vector<ImageId> images;
  int first = -1;
  int last = -1;
  for (const PageInfo& page : m_host.workspace.session().pages->toPageSequence(IMAGE_VIEW)) {
    if (selectedImages.count(page.imageId()) != 0) {
      if (first < 0) {
        first = static_cast<int>(images.size());
      }
      last = static_cast<int>(images.size());
    }
    images.push_back(page.imageId());
  }

  std::vector<ImageId> selected;
  if (first >= 0) {
    selected.assign(images.begin() + first, images.begin() + last + 1);
  }
  // Without gaps, all images from the first to the last selected one are selected.
  *contiguous = (selected.size() == selectedImages.size());
  return selected;
}

bool AutoImportController::isImageInProject(const QString& filePath) const {
  const QSet<QString> keys = auto_import_utils::projectImagePathKeys(*m_host.workspace.session().pages);
  return keys.contains(auto_import_utils::imagePathKey(filePath));
}

ImageFileInfo AutoImportController::renameScan(const ImageFileInfo& file, const QString& newName) {
  const QString oldPath = file.fileInfo().absoluteFilePath();
  const QString newPath = file.fileInfo().absoluteDir().absoluteFilePath(newName);
  if (!QFileInfo::exists(newPath)) {
    // Don't take the renamed file for another new scan.
    m_scanWatcher->ignore(newPath);
    // The scanning program may not have closed the file yet.
    if (auto_import_utils::renameRetrying(oldPath, newPath)) {
      ImageFileInfo renamed(QFileInfo(newPath), file.imageInfo());
      renamed.setPartialReads(file.partialReads());
      return renamed;
    }
  }

  showImportWarning(
      tr("The new scan %1 couldn't be renamed to %2, so it keeps its name.").arg(file.fileInfo().fileName(), newName));
  return file;
}

void AutoImportController::showImportWarning(const QString& text) {
  // Not modal, so further scans are still imported.
  auto* box = new QMessageBox(QMessageBox::Warning, tr("Automatic Import"), text, QMessageBox::Ok, m_host.parentWindow);
  box->setAttribute(Qt::WA_DeleteOnClose);
  box->setWindowModality(Qt::NonModal);
  box->show();
}

void AutoImportController::moveReplacedImage(const QString& filePath) {
  const QString dir = scan_insertion::replacedDir(filePath);
  const QString target
      = scan_insertion::replacedFilePath(filePath, [](const QString& path) { return QFileInfo::exists(path); });
  // A background task may still be reading the image.
  if (!QFileInfo(dir).isSymLink() && !QFileInfo(filePath).isSymLink() && QDir().mkpath(dir)
      && auto_import_utils::renameRetrying(filePath, target)) {
    return;
  }
  showImportWarning(tr("The replaced image %1 couldn't be moved to %2.")
                        .arg(QDir::toNativeSeparators(filePath), QDir::toNativeSeparators(dir)));
}

bool AutoImportController::startAutoImport(const QString& dir, const bool chooseExistingImages) {
  if (dir.isEmpty() || !QDir(dir).exists()) {
    QMessageBox::warning(m_host.parentWindow, tr("Automatic Import"),
                         tr("The folder %1 doesn't exist.").arg(QDir::toNativeSeparators(dir)));
    return false;
  }

  if (chooseExistingImages) {
    const QSet<QString> inProject(auto_import_utils::projectImagePathKeys(*m_host.workspace.session().pages));
    std::vector<QFileInfo> others;
    const QSet<QString> dirImages = ScanFolderWatcher::imagesIn(dir);
    for (const QString& image : dirImages) {
      if (!inProject.contains(auto_import_utils::imagePathKey(image))) {
        others.emplace_back(image);
      }
    }

    if (!others.empty()) {
      ProjectFilesDialog dialog(m_host.parentWindow);
      dialog.chooseExistingImages(dir, others);
      if (dialog.exec() != QDialog::Accepted) {
        return false;
      }
      const std::vector<ImageFileInfo> chosen = dialog.inProjectFiles();
      const std::vector<PageInfo> inserted = m_host.insertFiles(chosen, BEFORE, ImageId());
      if (!inserted.empty()) {
        if (m_host.thumbnails.selectionLeader().isNull()) {
          m_host.goToPage(m_host.thumbnails.firstPage().id(), false);
        }
        m_host.saveProject(m_host.projectFile());
        PartlyAddedFilesMessage::showIfNeeded(m_host.parentWindow, chosen);
      }
    }
  }

  m_scanWatcher->start(dir);
  updatePanel();
  return true;
}

void AutoImportController::autoImportToggled(const bool importing) {
  if (!importing) {
    if (m_scanWatcher) {
      m_scanWatcher->stop();
    }
    resetImportMode();
  } else if (!startAutoImport(m_importDir, true)) {
    m_autoImportPanel->setImporting(false);
  }
}

void AutoImportController::changeAutoImportDirectory() {
  const QString dir = QFileDialog::getExistingDirectory(m_host.parentWindow, tr("Folder for New Scans"), m_importDir);
  if (dir.isEmpty()) {
    return;
  }
  m_importDir = QDir(dir).absolutePath();
  auto& session = m_host.workspace.session();
  if (session.pages->numImages() == 0) {
    // An empty project keeps the folder in its project file.
    session.emptyProjectInputDir = m_importDir;
  }
  if (m_scanWatcher->isWatching()) {
    m_scanWatcher->stop();
    if (!startAutoImport(m_importDir, true)) {
      m_autoImportPanel->setImporting(false);
    }
  }
  updatePanel();
}

void AutoImportController::scanReady(const ImageFileInfo& file) {
  // Behind the scans that are already waiting, so all of them are imported in the order they arrived.
  m_deferredScans.push_back(file);
  importDeferredScans();
}

void AutoImportController::prepareScanInsertion(const ImageFileInfo& scan,
                                                ImageFileInfo* file,
                                                BeforeOrAfter* beforeOrAfter,
                                                ImageId* existing,
                                                std::vector<ImageId>* replacedImages) {
  if (m_importMode == AutoImportPanel::INSERT_AFTER) {
    if (!isImageInProject(m_insertAnchor.anchorFile()) || !isImageInProject(m_insertAnchor.insertAfterFile())) {
      // The page to insert after is gone: add at the end, as the panel shows then.
      resetImportMode();
    } else {
      // Named after the anchor, so it is sorted after it in the folder, too.
      *file
          = renameScan(scan, scan_insertion::prefixedFileName(m_insertAnchor.anchorFile(), scan.fileInfo().fileName()));
      *beforeOrAfter = AFTER;
      *existing = ImageId(m_insertAnchor.insertAfterFile());
    }
    return;
  }

  if (m_importMode == AutoImportPanel::REPLACE) {
    bool contiguous = false;
    const std::vector<ImageId> selected = imagesToReplace(&contiguous);
    if (!contiguous) {
      showImportWarning(tr("Only pages next to each other can be replaced together. The new scan %1 is added at "
                           "the end.")
                            .arg(scan.fileInfo().fileName()));
    } else if (!selected.empty()) {
      *replacedImages = selected;
      // In place of the first of them and named after it.
      *file
          = renameScan(scan, scan_insertion::prefixedFileName(selected.front().filePath(), scan.fileInfo().fileName()));
      *existing = selected.front();  // Inserted before it, then they are removed.
    }
    // Only the next scan replaces pages; see below for what follows.
    resetImportMode();
  }
}

void AutoImportController::removeReplacedScanImages(const std::vector<ImageId>& replacedImages,
                                                    const std::vector<PageInfo>& insertedPages) {
  const std::set<ImageId> replaced(replacedImages.begin(), replacedImages.end());
  std::set<PageId> replacedPages;
  for (const PageInfo& page : m_host.workspace.session().pages->toPageSequence(m_host.workspace.currentView())) {
    if (replaced.count(page.imageId()) != 0) {
      replacedPages.insert(page.id());
    }
  }
  // Their settings go with them, and so do their output files: the new scan has another name.
  m_host.removePages(replacedPages);
  // A file is moved away only once none of its pages is in the project: of a multi-page file,
  // the other pages stay.
  std::set<QString> replacedFiles;
  for (const ImageId& image : replacedImages) {
    replacedFiles.insert(image.filePath());
  }
  for (const QString& replacedFile : replacedFiles) {
    if (!isImageInProject(replacedFile)) {
      moveReplacedImage(replacedFile);
    }
  }

  // Further scans usually belong right after the replaced page: insert them after the new scan.
  if (!insertedPages.empty()) {
    m_importMode = AutoImportPanel::INSERT_AFTER;
    m_insertAnchor.start(insertedPages.front().imageId().filePath());
    m_autoImportPanel->setMode(m_importMode);
  }
}

void AutoImportController::importScan(const ImageFileInfo& scan) {
  // It may have been inserted by hand in the meantime.
  if (isImageInProject(scan.fileInfo().absoluteFilePath())) {
    return;
  }
  const auto pause = m_host.workspace.pauseImports();

  ImageFileInfo file(scan);
  BeforeOrAfter beforeOrAfter = BEFORE;
  ImageId existing;  // Null with BEFORE: at the end.
  // The whole images of the selected pages are replaced, both pages of a two-page scan.
  std::vector<ImageId> replacedImages;
  prepareScanInsertion(scan, &file, &beforeOrAfter, &existing, &replacedImages);

  const std::vector<PageInfo> pages = m_host.insertFiles({file}, beforeOrAfter, existing);
  if (pages.empty()) {
    updatePanel();
    return;
  }
  m_insertAnchor.inserted(pages.front().imageId().filePath());

  if (!replacedImages.empty()) {
    removeReplacedScanImages(replacedImages, pages);
  }
  if (m_host.workspace.showImportPanel()) {
    m_host.goToPage(pages.front().id(), true);
  }
  m_host.saveProject(m_host.projectFile());
  // E.g. inserting becomes possible with the first page.
  updatePanel();
  PartlyAddedFilesMessage::showIfNeeded(m_host.parentWindow, {file});
}

bool AutoImportController::canImportNow() const {
  return m_host.workspace.canImport() && !m_host.thumbnails.isSelectionQuestionOpen();
}

void AutoImportController::importDeferredScans() {
  // One at a time: a scan arriving during an import waits behind the others, and if importing
  // becomes impossible in between, the rest waits.
  while (!m_deferredScans.empty() && canImportNow()) {
    const ImageFileInfo file = m_deferredScans.front();
    m_deferredScans.erase(m_deferredScans.begin());
    importScan(file);
  }
}

void AutoImportController::scanFailed(const QString& filePath, const QStringList& reasons) {
  QString text = tr("The new image %1 can't be opened and is not imported.").arg(QDir::toNativeSeparators(filePath));
  if (!reasons.isEmpty()) {
    text += QStringLiteral("\n\n") + reasons.join(QLatin1Char('\n'));
  }
  showImportWarning(text);
}

void AutoImportController::refreshScannerList() {
  if (!m_scannerPanel || !m_scannerClient || m_scannerClient->isBusy()) {
    return;
  }
  m_scannerPanel->setBusy(true, tr("Searching for scanners..."));
  m_scannerClient->listSources();
}

void AutoImportController::openScannerPreview() {
  if (!m_scannerPanel || !m_scannerClient || !m_scannerClient->isSessionOpen() || m_scannerClient->isBusy()) {
    return;
  }
  ScannerPreviewDialog dialog(m_scannerClient.get(), m_scannerPanel->capabilities(), m_scannerPanel->areaMm(),
                              m_host.parentWindow);
  if (dialog.exec() == QDialog::Accepted) {
    m_scannerPanel->setAreaMm(dialog.selectedAreaMm());
  }
  updatePanel();
}

QString AutoImportController::nextScanFilePath() const {
  const QDir dir(m_importDir);
  const QSet<QString> inProject(auto_import_utils::projectImagePathKeys(*m_host.workspace.session().pages));
  for (int idx = 1;; ++idx) {
    const QString candidate = dir.filePath(QStringLiteral("scan_%1.tif").arg(idx, 4, 10, QLatin1Char('0')));
    if (!QFileInfo::exists(candidate) && !inProject.contains(auto_import_utils::imagePathKey(candidate))) {
      return candidate;
    }
  }
}

void AutoImportController::startDirectScan() {
  const QString projectFile = m_host.projectFile();
  if (!canImportNow() || projectFile.isEmpty() || m_importDir.isEmpty() || !m_scannerPanel || !m_scannerClient
      || !m_scannerClient->isSessionOpen() || m_scannerClient->isBusy()) {
    return;
  }
  if (!QDir().mkpath(m_importDir)) {
    m_scannerPanel->setStatusText(tr("Cannot access the folder %1.").arg(QDir::toNativeSeparators(m_importDir)), true);
    return;
  }

  const QString outPath = nextScanFilePath();
  if (m_scanWatcher && m_scanWatcher->isWatching()) {
    // Prevent the folder watcher from importing the same file a second time.
    m_scanWatcher->ignore(outPath);
  }
  m_directScanInProgress = true;
  m_scannerPanel->setBusy(true, tr("Starting scan..."));
  if (m_scanShortcut) {
    m_scanShortcut->setEnabled(false);
  }
  m_scannerClient->scan(m_scannerPanel->buildScanRequest(outPath));
}

void AutoImportController::onDirectScanFinished(const QString& filePath) {
  QStringList loadErrors;
  QStringList partialReads;
  const std::optional<ImageFileInfo> info = ImageFileInfo::load(QFileInfo(filePath), &loadErrors, &partialReads);
  if (!info.has_value()) {
    scanFailed(filePath, loadErrors);
    return;
  }
  if (m_scannerPanel) {
    m_scannerPanel->setStatusText(tr("Imported %1").arg(QFileInfo(filePath).fileName()));
  }
  scanReady(*info);
}
