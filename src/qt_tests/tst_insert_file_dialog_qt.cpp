// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "tst_app_ui_qt.h"

#include <InsertFileDialog.h>
#include <ProjectPages.h>

#include <QAbstractProxyModel>
#include <QFileSystemModel>
#include <QImage>
#include <QLineEdit>
#include <QPointer>
#include <QTemporaryDir>
#include <QTest>

namespace {
ImageInfo projectImage(const QString& path) {
  return ImageInfo(ImageId(path), ImageMetadata(QSize(100, 100), Dpi(300, 300)), 1, false, false);
}
}  // namespace

void TestAppUiQt::testInsertDialogHidesProjectImages() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString existing = dir.filePath("existing.png");
  const QString fresh = dir.filePath("fresh.png");
  QImage image(100, 100, QImage::Format_RGB32);
  image.fill(Qt::white);
  QVERIFY(image.save(existing));
  QVERIFY(image.save(fresh));
  ProjectPages pages(std::vector<ImageInfo>{projectImage(existing)}, Qt::LeftToRight);
  auto dialog = insert_file_dialog::create(nullptr, dir.path(), pages);
  QPointer<QAbstractProxyModel> proxy = dialog->proxyModel();
  QVERIFY(proxy);
  QVERIFY(dialog->testOption(QFileDialog::DontUseNativeDialog));
  QCOMPARE(proxy->parent(), dialog.get());
  auto* source = qobject_cast<QFileSystemModel*>(proxy->sourceModel());
  QVERIFY(source);
  QTRY_VERIFY(source->index(existing).isValid());
  QTRY_VERIFY(proxy->mapFromSource(source->index(fresh)).isValid());
  QVERIFY(!proxy->mapFromSource(source->index(existing)).isValid());
  dialog.reset();
  QVERIFY(proxy.isNull());
}

void TestAppUiQt::testInsertDialogRejectsTypedProjectImage() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString existing = dir.filePath("existing.png");
  QImage image(100, 100, QImage::Format_RGB32);
  image.fill(Qt::white);
  QVERIFY(image.save(existing));
  ProjectPages pages(std::vector<ImageInfo>{projectImage(existing)}, Qt::LeftToRight);
  auto dialog = insert_file_dialog::create(nullptr, dir.path(), pages);
  dialog->setAttribute(Qt::WA_DontShowOnScreen);
  dialog->show();
  auto* edit = dialog->findChild<QLineEdit*>("fileNameEdit");
  QVERIFY(edit);
  edit->setFocus();
  QTest::keyClicks(edit, "existing.png");
  QTest::keyClick(edit, Qt::Key_Return);
  QCOMPARE(dialog->result(), QDialog::Accepted);
  QCOMPARE(dialog->selectedFiles(), QStringList{existing});
  QVERIFY(insert_file_dialog::newFilesInOrder(dialog->selectedFiles(), pages).isEmpty());
}

void TestAppUiQt::testInsertDialogKeepsOnlyNewFilesInOrder() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString existing = dir.filePath("existing.png");
  const QString second = dir.filePath("page2.png");
  const QString tenth = dir.filePath("page10.png");
  ProjectPages pages(std::vector<ImageInfo>{projectImage(existing)}, Qt::LeftToRight);
  QStringList files{tenth, existing, second, second, dir.filePath("sub/../existing.png"), dir.filePath("./page2.png")};
#ifdef Q_OS_WIN
  files << dir.filePath("EXISTING.PNG") << dir.filePath("PAGE2.PNG");
#endif
  QCOMPARE(insert_file_dialog::newFilesInOrder(files, pages), QStringList({second, tenth}));
}
