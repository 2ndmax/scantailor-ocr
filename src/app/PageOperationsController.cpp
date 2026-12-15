// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "PageOperationsController.h"

#include <core/gui/IconProvider.h>

#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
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
#include "LoadFilesStatusDialog.h"
#include "PartlyAddedFilesMessage.h"
#include "ProjectFiles.h"
#include "ProjectPages.h"
#include "ProjectSession.h"
#include "ScopedIncDec.h"
#include "SmartFilenameOrdering.h"
#include "ThumbnailSequence.h"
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
  if (m_host.isBatchProcessingInProgress()) {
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
  const PageSequence pages = m_host.allPages();
  ThumbnailSequence* thumbSeq = m_host.thumbSequence();
  const std::set<PageId> selection = thumbSeq->selectedItems();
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
    showRemovePagesDialog(thumbSeq->selectedItems());
  } else if (action == selectAll) {
    thumbSeq->selectPages(pages.selectAll(), pageId);
  } else if (action == selectFollowers) {
    thumbSeq->selectPages(pages.selectPagePlusFollowers(pageId), pageId);
  } else if (action == selectEveryOther) {
    thumbSeq->selectPages(pages.selectEveryOther(pageId), pageId);
  } else if (action == selectThisEveryOther) {
    thumbSeq->selectPages(pages.selectThisPageAndFollowingEveryOther(pageId), pageId);
  } else if (action == selectEveryOtherSelected) {
    thumbSeq->selectPages(pages.selectEveryOtherInSubset(pageId, selection), pageId);
  } else if (action == selectThisOnly) {
    thumbSeq->selectPages({pageId}, pageId);
  }
}

void PageOperationsController::showPastLastPageContextMenu(const QPoint& screenPos) {
  if (!m_host.isProjectLoaded()) {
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

QStringList PageOperationsController::selectFilesToInsert(const ImageId& existing) {
  auto dialog
      = std::make_unique<QFileDialog>(m_host.parentWindow, tr("Files to Insert"), insertFileDialogDir(existing));
  dialog->setFileMode(QFileDialog::ExistingFiles);
  dialog->setProxyModel(new InsertFileProxyModel(auto_import_utils::projectImagePathKeys(*m_host.session()->pages)));
  dialog->setNameFilter(tr("Images not in project (%1)")
                            .arg("*.png *.tiff *.tif *.jpeg *.jpg *.jp2 *.j2k *.j2c *.jpc *.jpf *.jpx *.jph *.jhc"));
  // XXX: Adding individual pages from a multi-page TIFF where
  // some of the pages are already in project is not supported right now.
  if (dialog->exec() != QDialog::Accepted) {
    return {};
  }

  QStringList files(dialog->selectedFiles());
  if (files.empty()) {
    return {};
  }

  // The order of items returned by QFileDialog is platform-dependent,
  // so we enforce our own ordering.
  std::sort(files.begin(), files.end(), SmartFilenameOrdering());

  // I suspect on some platforms it may be possible to select the same file twice,
  // so to be safe, remove duplicates.
  files.removeDuplicates();
  return files;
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
  if (m_host.isBatchProcessingInProgress() || !m_host.isProjectLoaded()) {
    return;
  }
  *m_host.insertingFilesFlag = true;
  const auto insertGuard = qScopeGuard([this]() {
    *m_host.insertingFilesFlag = false;
    m_host.importDeferredScans();
  });

  const QStringList files = selectFilesToInsert(existing);
  if (files.isEmpty()) {
    return;
  }

  std::vector<ImageFileInfo> newFiles;
  if (!loadInsertImageFiles(files, &newFiles)) {
    return;
  }

  // Actually insert the new pages, in the order of the file names.
  insertImageFiles(newFiles, beforeOrAfter, existing);
  if (!newFiles.empty()) {
    ThumbnailSequence* thumbSeq = m_host.thumbSequence();
    if (thumbSeq->selectionLeader().isNull()) {
      m_host.goToPage(thumbSeq->firstPage().id());
    }
    m_host.updateAutoImportPanel();
  }
  PartlyAddedFilesMessage::showIfNeeded(m_host.parentWindow, newFiles);
}

std::vector<PageInfo> PageOperationsController::insertImageFiles(const std::vector<ImageFileInfo>& files,
                                                                 const BeforeOrAfter beforeOrAfter,
                                                                 ImageId existing) {
  const std::vector<PageInfo> pages
      = m_host.session()->insertImageFiles(files, beforeOrAfter, existing, m_host.currentView());
  std::vector<PageInfo> insertionOrder(pages);
  if (beforeOrAfter == BEFORE) {
    std::reverse(insertionOrder.begin(), insertionOrder.end());
  }
  ThumbnailSequence* thumbSeq = m_host.thumbSequence();
  for (const PageInfo& pageInfo : insertionOrder) {
    thumbSeq->insert(pageInfo, beforeOrAfter, existing);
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
  const ScopedIncDec<int> anchorGuard(m_host.ignoreAnchorSelectionCounter());
  m_host.cancelPages(pages);

  m_host.session()->removePages(pages, true);

  ThumbnailSequence* thumbSeq = m_host.thumbSequence();
  const PageSequence itemsInOrder = thumbSeq->toPageSequence();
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
          thumbSeq->setSelection(id);
          newSelection.insert(id);
          break;
        }
        lastNonDeleted = id;
      } else if (!selectFirstNonDeleted && !lastNonDeleted.isNull()) {
        thumbSeq->setSelection(lastNonDeleted);
        newSelection.insert(lastNonDeleted);
        break;
      }
    }

    thumbSeq->removePages(pages);

    if (newSelection.empty()) {
      // fallback to old behaviour
      if (thumbSeq->selectionLeader().isNull()) {
        thumbSeq->setSelection(thumbSeq->firstPage().id());
      }
    }
  }

  m_host.onPagesRemoved();
  m_host.updateMainArea();
}
