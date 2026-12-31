// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "PageOperationsController.h"

#include <core/gui/IconProvider.h>

#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QMenu>
#include <QPushButton>
#include <QScopeGuard>
#include <QSet>
#include <QSortFilterProxyModel>
#include <QStyle>
#include <algorithm>
#include <memory>
#include <utility>

#include "AutoImportUtils.h"
#include "FixDpiDialog.h"
#include "InsertFileDialog.h"
#include "LoadFilesStatusDialog.h"
#include "PartlyAddedFilesMessage.h"
#include "ProjectFiles.h"
#include "ProjectPages.h"
#include "SmartFilenameOrdering.h"
#include "ThumbnailSequence.h"
#include "WorkspaceState.h"
#include "ui_RemovePagesDialog.h"

namespace {

// Filters out files already in project (issue #88: use normalized paths so
// dialog and project paths compare correctly when project already has images).
class InsertFileProxyModel : public QSortFilterProxyModel {
 public:
  explicit InsertFileProxyModel(QSet<QString> inProjectPaths) : m_inProjectPaths(std::move(inProjectPaths)) {
    setDynamicSortFilter(true);
  }

 protected:
  bool filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const override {
    const QModelIndex idx = sourceModel()->index(sourceRow, 0, sourceParent);
    const QVariant data(idx.data(QFileSystemModel::FilePathRole));
    if (data.isNull()) {
      return true;
    }
    return !m_inProjectPaths.contains(auto_import_utils::imagePathKey(data.toString()));
  }

  bool lessThan(const QModelIndex& left, const QModelIndex& right) const override { return left.row() < right.row(); }

 private:
  QSet<QString> m_inProjectPaths;
};

}  // namespace

PageOperationsController::PageOperationsController(Host host, QObject* parent)
    : QObject(parent), m_host(std::move(host)) {}

PageOperationsController::~PageOperationsController() = default;

void PageOperationsController::showPageContextMenu(const PageInfo& pageInfo_,
                                                   const QPoint& screenPos,
                                                   const bool selected) {
  if (!m_host.workspace.canEdit()) {
    return;
  }
  // Make a copy to prevent it from being invalidated.
  const PageInfo pageInfo = pageInfo_;

  if (!selected) {
    m_host.goToPage(pageInfo.id());
  }

  // Parent widget helps correct multi-monitor placement (issue #75).
  QMenu menu(m_host.thumbView);

  auto& iconProvider = IconProvider::getInstance();
  QAction* insBefore = menu.addAction(iconProvider.getIcon("insert-before"), tr("Insert Before..."));
  QAction* insAfter = menu.addAction(iconProvider.getIcon("insert-after"), tr("Insert After..."));

  menu.addSeparator();

  QAction* remove = menu.addAction(iconProvider.getIcon("user-trash"), tr("Remove from Project..."));

  // Selecting by pattern, relative to the page clicked. The pages can then be adjusted with
  // Ctrl and Shift, and "Apply to ..." offers them as the selected pages.
  const PageId& pageId = pageInfo.id();
  const PageSequence pages = m_host.thumbnails.toPageSequence();
  const std::set<PageId> selection = m_host.thumbnails.selectedItems();
  const bool pageSelected = selection.count(pageId) != 0;
  const bool oddPage = (pages.pageNo(pageId) % 2) == 0;

  auto* selectMenu = new QMenu(tr("Select"), &menu);
  QAction* selectAll = selectMenu->addAction(tr("All Pages"));
  QAction* selectFollowers = selectMenu->addAction(tr("This Page and the Following Ones"));
  QAction* selectEveryOther
      = selectMenu->addAction(oddPage ? tr("Every Other Page (Odd Pages)") : tr("Every Other Page (Even Pages)"));
  QAction* selectThisEveryOther = selectMenu->addAction(tr("This Page and Every Other Following Page"));
  QAction* selectEveryOtherSelected = selectMenu->addAction(tr("Every Other Selected Page"));
  selectEveryOtherSelected->setEnabled(pageSelected && (selection.size() > 1));
  selectMenu->addSeparator();
  QAction* selectThisOnly = selectMenu->addAction(tr("This Page Only"));
  selectThisOnly->setEnabled(selection.size() > 1);
  menu.insertMenu(insBefore, selectMenu);
  menu.insertSeparator(insBefore);

  QAction* action = menu.exec(screenPos);
  if (action == insBefore) {
    showInsertFileDialog(BEFORE, pageInfo.imageId());
  } else if (action == insAfter) {
    showInsertFileDialog(AFTER, pageInfo.imageId());
  } else if (action == remove) {
    showRemovePagesDialog(m_host.thumbnails.selectedItems());
  } else if (action == selectAll) {
    m_host.thumbnails.selectPages(pages.selectAll(), pageId);
  } else if (action == selectFollowers) {
    m_host.thumbnails.selectPages(pages.selectPagePlusFollowers(pageId), pageId);
  } else if (action == selectEveryOther) {
    m_host.thumbnails.selectPages(pages.selectEveryOther(pageId), pageId);
  } else if (action == selectThisEveryOther) {
    m_host.thumbnails.selectPages(pages.selectThisPageAndFollowingEveryOther(pageId), pageId);
  } else if (action == selectEveryOtherSelected) {
    m_host.thumbnails.selectPages(pages.selectEveryOtherInSubset(pageId, selection), pageId);
  } else if (action == selectThisOnly) {
    m_host.thumbnails.selectPages({pageId}, pageId);
  }
}

void PageOperationsController::showPastLastPageContextMenu(const QPoint& screenPos) {
  if (!m_host.workspace.canEdit()) {
    return;
  }

  QMenu menu(m_host.thumbView);
  menu.addAction(IconProvider::getInstance().getIcon("insert-here"), tr("Insert Here..."));

  if (menu.exec(screenPos)) {
    showInsertFileDialog(BEFORE, ImageId());
  }
}

QString PageOperationsController::insertFileDialogDir(const ImageId& existing) const {
  if (!existing.isNull()) {
    const QString dir = QFileInfo(existing.filePath()).absolutePath();
    if (!dir.isEmpty()) {
      return dir;
    }
  }
  const QString projFile = m_host.projectFile();
  return projFile.isEmpty() ? QDir::homePath() : QFileInfo(projFile).absolutePath();
}

std::unique_ptr<QFileDialog> insert_file_dialog::create(QWidget* parent,
                                                        const QString& directory,
                                                        const ProjectPages& pages) {
  auto dialog = std::make_unique<QFileDialog>(parent);
  // Native dialogs ignore setProxyModel() and do not take ownership of the proxy.
  dialog->setOption(QFileDialog::DontUseNativeDialog);
  dialog->setWindowTitle(PageOperationsController::tr("Files to Insert"));
  dialog->setDirectory(directory);
  dialog->setFileMode(QFileDialog::ExistingFiles);
  dialog->setProxyModel(new InsertFileProxyModel(auto_import_utils::projectImagePathKeys(pages)));
  dialog->setNameFilter(PageOperationsController::tr("Images not in project (%1)")
                            .arg("*.png *.tiff *.tif *.jpeg *.jpg *.jp2 *.j2k *.j2c *.jpc *.jpf *.jpx *.jph *.jhc"));
  return dialog;
}

QStringList insert_file_dialog::newFilesInOrder(const QStringList& selection, const ProjectPages& pages) {
  // Typing a name can bypass the view filter. Check the current project again after confirmation.
  QSet<QString> seen = auto_import_utils::projectImagePathKeys(pages);
  QStringList files;
  for (const QString& path : selection) {
    const QString key = auto_import_utils::imagePathKey(path);
    if (!key.isEmpty() && !seen.contains(key)) {
      seen.insert(key);
      files.append(path);
    }
  }

  // The order of items returned by QFileDialog is platform-dependent,
  // so we enforce our own ordering.
  std::sort(files.begin(), files.end(), SmartFilenameOrdering());

  return files;
}

QStringList PageOperationsController::selectFilesToInsert(const ImageId& existing) {
  auto dialog = insert_file_dialog::create(m_host.parentWindow, insertFileDialogDir(existing),
                                           *m_host.workspace.session().pages);
  // XXX: Adding individual pages from a multi-page TIFF where
  // some of the pages are already in project is not supported right now.
  if (dialog->exec() != QDialog::Accepted) {
    return {};
  }
  return insert_file_dialog::newFilesInOrder(dialog->selectedFiles(), *m_host.workspace.session().pages);
}

bool PageOperationsController::loadInsertImageFiles(const QStringList& files, std::vector<ImageFileInfo>* newFiles) {
  std::vector<QString> loadedFiles;
  std::vector<QString> failedFiles;  // Those we failed to read metadata from.
  for (const QString& filePath : files) {
    const QFileInfo fileInfo(filePath);
    QStringList loadErrors;
    if (std::optional<ImageFileInfo> imageFileInfo = ImageFileInfo::load(fileInfo, &loadErrors, nullptr)) {
      newFiles->push_back(std::move(*imageFileInfo));
      loadedFiles.push_back(fileInfo.absoluteFilePath());
    } else {
      QString failedFile = fileInfo.absoluteFilePath();
      if (!loadErrors.isEmpty()) {
        failedFile += QLatin1String(" (") + loadErrors.front() + QLatin1Char(')');
      }
      failedFiles.push_back(failedFile);
    }
  }

  if (!failedFiles.empty()) {
    auto errDialog = std::make_unique<LoadFilesStatusDialog>(m_host.parentWindow);
    errDialog->setLoadedFiles(loadedFiles);
    errDialog->setFailedFiles(failedFiles);
    errDialog->setOkButtonName(QString(" %1 ").arg(tr("Skip failed files")));
    if ((errDialog->exec() != QDialog::Accepted) || loadedFiles.empty()) {
      return false;
    }
  }

  // Check if there is at least one DPI that's not OK.
  if (!project_files::allDpisOk(*newFiles)) {
    auto dpiDialog = std::make_unique<FixDpiDialog>(*newFiles, m_host.parentWindow);
    dpiDialog->setWindowModality(Qt::WindowModal);
    if (dpiDialog->exec() != QDialog::Accepted) {
      return false;
    }

    *newFiles = dpiDialog->files();
  }
  return true;
}

void PageOperationsController::showInsertFileDialog(BeforeOrAfter beforeOrAfter, const ImageId& existing) {
  if (!m_host.workspace.canEdit()) {
    return;
  }
  // Release the pause before draining scans, including on early returns.
  const auto insertGuard = qScopeGuard([this] { m_host.importDeferredScans(); });
  const auto pause = m_host.workspace.pauseImports();

  const QStringList files = selectFilesToInsert(existing);
  if (files.isEmpty()) {
    return;
  }

  std::vector<ImageFileInfo> newFiles;
  if (!loadInsertImageFiles(files, &newFiles)) {
    return;
  }

  // Actually insert the new pages, in the order of the file names.
  const std::vector<PageInfo> inserted = insertImageFiles(newFiles, beforeOrAfter, existing);
  if (!inserted.empty()) {
    if (m_host.thumbnails.selectionLeader().isNull()) {
      m_host.goToPage(m_host.thumbnails.firstPage().id());
    }
    m_host.updateAutoImportPanel();
    PartlyAddedFilesMessage::showIfNeeded(m_host.parentWindow, newFiles);
  }
}

std::vector<PageInfo> PageOperationsController::insertImageFiles(const std::vector<ImageFileInfo>& files,
                                                                 const BeforeOrAfter beforeOrAfter,
                                                                 ImageId existing) {
  const std::vector<PageInfo> pages
      = m_host.workspace.session().insertImageFiles(files, beforeOrAfter, existing, m_host.workspace.currentView());
  std::vector<PageInfo> insertionOrder(pages);
  if (beforeOrAfter == BEFORE) {
    std::reverse(insertionOrder.begin(), insertionOrder.end());
  }
  for (const PageInfo& pageInfo : insertionOrder) {
    m_host.thumbnails.insert(pageInfo, beforeOrAfter, existing);
    existing = pageInfo.imageId();
  }
  return pages;
}

void PageOperationsController::showRemovePagesDialog(const std::set<PageId>& pages) {
  auto dialog = std::make_unique<QDialog>(m_host.parentWindow);
  Ui::RemovePagesDialog ui;
  ui.setupUi(dialog.get());
  ui.icon->setPixmap(m_host.parentWindow->style()->standardIcon(QStyle::SP_MessageBoxQuestion).pixmap(48, 48));

  ui.text->setText(ui.text->text().arg(pages.size()));

  QPushButton* removeBtn = ui.buttonBox->button(QDialogButtonBox::Ok);
  removeBtn->setText(tr("Remove"));

  dialog->setWindowModality(Qt::WindowModal);
  if (dialog->exec() == QDialog::Accepted) {
    removeFromProject(pages);
  }
}

void PageOperationsController::removeFromProject(const std::set<PageId>& pages) {
  // The selection moves on from the removed pages without the user choosing a page.
  const auto anchorGuard = m_host.workspace.keepScanAnchor();
  m_host.cancelPages(pages);

  m_host.workspace.session().removePages(pages, true);

  const PageSequence itemsInOrder = m_host.thumbnails.toPageSequence();
  std::set<PageId> newSelection;

  if (itemsInOrder.numPages() > 0) {
    // if first page was deleted select first not deleted page
    // otherwise select last not deleted page from beginning
    const bool selectFirstNonDeleted = pages.find(itemsInOrder.pageAt(0).id()) != pages.end();

    PageId lastNonDeleted;
    for (const PageInfo& page : itemsInOrder) {
      const PageId& id = page.id();
      const bool wasDeleted = (pages.find(id) != pages.end());

      if (!wasDeleted) {
        if (selectFirstNonDeleted) {
          m_host.thumbnails.setSelection(id);
          newSelection.insert(id);
          break;
        }
        lastNonDeleted = id;
      } else if (!selectFirstNonDeleted && !lastNonDeleted.isNull()) {
        m_host.thumbnails.setSelection(lastNonDeleted);
        newSelection.insert(lastNonDeleted);
        break;
      }
    }

    m_host.thumbnails.removePages(pages);

    if (newSelection.empty()) {
      // fallback to old behaviour
      if (m_host.thumbnails.selectionLeader().isNull()) {
        m_host.thumbnails.setSelection(m_host.thumbnails.firstPage().id());
      }
    }
  }

  m_host.onPagesRemoved();
  m_host.updateMainArea();
}
