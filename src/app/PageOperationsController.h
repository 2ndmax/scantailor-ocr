// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_PAGEOPERATIONSCONTROLLER_H_
#define SCANTAILOR_APP_PAGEOPERATIONSCONTROLLER_H_

#include <QObject>
#include <QPoint>
#include <QString>
#include <QStringList>
#include <functional>
#include <set>
#include <vector>

#include "BeforeOrAfter.h"
#include "ImageFileInfo.h"
#include "ImageId.h"
#include "NonCopyable.h"
#include "PageId.h"
#include "PageInfo.h"
#include "PageSequence.h"

class QWidget;
class ThumbnailSequence;
class WorkspaceState;

/**
 * Coordinates interactive page insertion, removal, and thumbnail context menus
 * on behalf of MainWindow.
 */
class PageOperationsController : public QObject {
  DECLARE_NON_COPYABLE(PageOperationsController)
  Q_OBJECT

 public:
  struct Host {
    Host(WorkspaceState& state, ThumbnailSequence& sequence) : workspace(state), thumbnails(sequence) {}

    WorkspaceState& workspace;
    ThumbnailSequence& thumbnails;
    QWidget* parentWindow = nullptr;
    QWidget* thumbView = nullptr;
    std::function<QString()> projectFile;
    std::function<void(const PageId&)> goToPage;
    std::function<void(const std::set<PageId>&)> cancelPages;
    std::function<void()> onPagesRemoved;
    std::function<void()> updateMainArea;
    std::function<void()> updateAutoImportPanel;
    std::function<void()> importDeferredScans;
  };

  explicit PageOperationsController(Host host, QObject* parent = nullptr);

  ~PageOperationsController() override;

  void showPageContextMenu(const PageInfo& pageInfo, const QPoint& screenPos, bool selected);

  void showPastLastPageContextMenu(const QPoint& screenPos);

  void showInsertFileDialog(BeforeOrAfter beforeOrAfter, const ImageId& existing);

  /** Inserts all images of \p files into the project and thumbnail list. Returns the pages inserted. */
  std::vector<PageInfo> insertImageFiles(const std::vector<ImageFileInfo>& files,
                                         BeforeOrAfter beforeOrAfter,
                                         ImageId existing);

  void showRemovePagesDialog(const std::set<PageId>& pages);

  void removeFromProject(const std::set<PageId>& pages);

 private:
  QString insertFileDialogDir(const ImageId& existing) const;

  QStringList selectFilesToInsert(const ImageId& existing);

  bool loadInsertImageFiles(const QStringList& files, std::vector<ImageFileInfo>* newFiles);

  Host m_host;
};

#endif  // SCANTAILOR_APP_PAGEOPERATIONSCONTROLLER_H_
