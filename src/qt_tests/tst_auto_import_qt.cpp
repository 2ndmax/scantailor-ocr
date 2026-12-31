// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "tst_app_ui_qt.h"

#include <AutoImportController.h>
#include <AutoImportPanel.h>
#include <ImageFileInfo.h>
#include <PageSequence.h>
#include <ProjectPages.h>
#include <ProjectProfile.h>
#include <ProjectSession.h>
#include <ThumbnailSequence.h>
#include <WorkspaceState.h>

#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QMetaObject>
#include <QTemporaryDir>
#include <QTest>
#include <QVBoxLayout>
#include <QWidget>
#include <optional>

namespace {
bool saveSolidPng(const QString& path, const QColor& color) {
  QImage image(120, 160, QImage::Format_RGB32);
  image.fill(color);
  image.setDotsPerMeterX(11811);  // ~300 DPI
  image.setDotsPerMeterY(11811);
  return image.save(path, "PNG");
}
}  // namespace

void TestAppUiQt::testAutoImportReplaceSkipsRemovalWhenInsertRejected() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());

  const QString origPath = dir.filePath("orig.png");
  const QString scanPath = dir.filePath("scan.png");
  const QString outDir = dir.filePath("out");
  QVERIFY(QDir().mkpath(outDir));
  QVERIFY(saveSolidPng(origPath, Qt::white));
  QVERIFY(saveSolidPng(scanPath, Qt::lightGray));

  const std::optional<ImageFileInfo> origInfo = ImageFileInfo::load(QFileInfo(origPath), nullptr, nullptr);
  const std::optional<ImageFileInfo> scanInfo = ImageFileInfo::load(QFileInfo(scanPath), nullptr, nullptr);
  QVERIFY(origInfo.has_value());
  QVERIFY(scanInfo.has_value());

  ProjectSession session = ProjectSession::fromFiles({*origInfo}, outDir, dir.path(), ProjectProfile(), false);
  WorkspaceState workspace;
  workspace.replaceProject(session);

  ThumbnailSequence thumbnails(QSizeF(200, 200), ThumbnailSequence::SINGLE_COLUMN);
  thumbnails.reset(workspace.session().pages->toPageSequence(PAGE_VIEW), ThumbnailSequence::RESET_SELECTION, nullptr);
  thumbnails.setSelection(thumbnails.firstPage().id(), ThumbnailSequence::RESET_SELECTION);

  bool insertCalled = false;
  bool removeCalled = false;
  bool goToPageCalled = false;
  bool saveCalled = false;

  QWidget container;
  auto* layout = new QVBoxLayout(&container);

  AutoImportController::Host host(workspace, thumbnails);
  host.parentWindow = &container;
  host.projectFile = [&dir] { return dir.filePath("proj.ScanTailor"); };
  host.insertFiles = [&insertCalled](const std::vector<ImageFileInfo>&, BeforeOrAfter, ImageId) {
    insertCalled = true;
    return std::vector<PageInfo>{};
  };
  host.removePages = [&removeCalled](const std::set<PageId>&) { removeCalled = true; };
  host.goToPage = [&goToPageCalled](const PageId&, bool) { goToPageCalled = true; };
  host.saveProject = [&saveCalled](const QString&) { saveCalled = true; };

  AutoImportController controller(&container, layout, std::move(host));
  controller.setImportDir(dir.path());

  auto* panel = container.findChild<AutoImportPanel*>();
  QVERIFY(panel);
  emit panel->modeChanged(AutoImportPanel::REPLACE);

  const bool invoked
      = QMetaObject::invokeMethod(&controller, "scanReady", Qt::DirectConnection, Q_ARG(ImageFileInfo, *scanInfo));
  QVERIFY(invoked);

  QVERIFY(insertCalled);
  QVERIFY(!removeCalled);
  QVERIFY(!saveCalled);
  QVERIFY(!goToPageCalled);
  QVERIFY(QFileInfo::exists(origPath));
  QVERIFY(!QDir(dir.filePath("replaced")).exists());

  controller.shutdown();
}
