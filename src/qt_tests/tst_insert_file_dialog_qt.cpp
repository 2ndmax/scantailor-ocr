// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "tst_app_ui_qt.h"

#include <InsertFileDialog.h>
#include <ProjectPages.h>

#include <QAbstractProxyModel>
#include <QFileSystemModel>
#include <QImage>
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
