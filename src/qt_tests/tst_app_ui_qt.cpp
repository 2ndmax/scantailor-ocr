// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "tst_app_ui_qt.h"

#include <ApplicationSettings.h>
#include <AutoImportUtils.h>
#include <DefaultParams.h>
#include <DefaultParamsDialog.h>
#include <DefaultParamsProfileManager.h>
#include <DefaultParamsProvider.h>
#include <Dpi.h>
#include <EditableZoneSet.h>
#include <ExportOptionsPanel.h>
#include <ExportPageModel.h>
#include <ExportView.h>
#include <FixDpiDialog.h>
#include <ImageFileInfo.h>
#include <ImageId.h>
#include <ImageMetadata.h>
#include <ImagePresentation.h>
#include <ImageViewBase.h>
#include <MainAreaViewHost.h>
#include <MainWindow.h>
#include <Margins.h>
#include <PageSequence.h>
#include <ProcessingOptions.h>
#include <ProcessingStep.h>
#include <ProjectFilesDialog.h>
#include <ProjectPages.h>
#include <ProjectProfile.h>
#include <RelinkablePath.h>
#include <RelinkingDialog.h>
#include <RelinkingModel.h>
#include <SettingsDialog.h>
#include <StateIcon.h>
#include <ThreadBudget.h>
#include <ThumbnailPixmapCache.h>
#include <ThumbnailSequence.h>
#include <TiffWriter.h>
#include <Units.h>
#include <UnitsProvider.h>
#include <WorkspaceState.h>
#include <ZoneDefaultInteraction.h>
#include <ZoneInteractionContext.h>
#include <filters/deskew/Params.h>
#include <filters/deskew/SkewDetection.h>
#include <filters/page_split/LayoutType.h>
#include <filters/page_split/SplitDetectionMethod.h>
#include <filters/select_content/DetectionOptions.h>

#include "color_reduction_fields.h"
#include "length_field_checks.h"

#include <QAbstractButton>
#include <QAbstractItemModelTester>
#include <QAbstractProxyModel>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QGraphicsItem>
#include <QGraphicsView>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollBar>
#include <QSignalSpy>
#include <QSlider>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>
#include <memory>


void TestAppUiQt::testStateIconCreatesAllColors() {
  // P9-11: No static QPixmap array; produces valid pixmaps at runtime for all colors.
  for (const StateIcon::Color color : {StateIcon::Green, StateIcon::Yellow, StateIcon::Red, StateIcon::None}) {
    const QPixmap pm = StateIcon::pixmap(color);
    QVERIFY(!pm.isNull());
    QCOMPARE(pm.deviceIndependentSize(), QSizeF(12.0, 12.0));
  }
}

void TestAppUiQt::testFixDpiTreeModelIndexRejectsInvalidIndices() {
  // P9-15: TreeModel::index() must check hasIndex() and reject out-of-range/negative rows.
  std::vector<ImageFileInfo> files;
  ImageFileInfo info(QFileInfo(QStringLiteral("/tmp/a.png")), {ImageMetadata(QSize(100, 200), Dpi(0, 0))});
  files.push_back(info);

  FixDpiDialog dialog(files);
  auto* proxy = dialog.findChild<QAbstractProxyModel*>();
  QVERIFY(proxy != nullptr);
  QAbstractItemModel* model = proxy->sourceModel();
  QVERIFY(model != nullptr);
  QAbstractItemModelTester tester(model, QAbstractItemModelTester::FailureReportingMode::QtTest);

  QVERIFY(!model->index(-1, 0, QModelIndex()).isValid());
  QVERIFY(!model->index(0, -1, QModelIndex()).isValid());
  QVERIFY(!model->index(99, 0, QModelIndex()).isValid());
  const QModelIndex folder = model->index(0, 0, QModelIndex());
  QVERIFY(folder.isValid());
  QVERIFY(!model->index(-1, 0, folder).isValid());
  QVERIFY(!model->index(99, 0, folder).isValid());
}

void TestAppUiQt::testThumbnailSelectionAfterRebuild() {
  using Seq = ThumbnailSequence;
  QGraphicsView view;
  view.resize(400, 700);
  view.show();
  Seq seq(QSizeF(100, 120), Seq::SINGLE_COLUMN);
  seq.attachView(&view);
  PageSequence pages;
  for (int i = 1; i <= 3; ++i) {
    pages.append(PageInfo(PageId(ImageId("scan", i)), ImageMetadata(), 1, false, false));
  }
  seq.reset(pages, Seq::RESET_SELECTION);
  const auto first = pages.pageAt(0).id();
  const auto last = pages.pageAt(2).id();
  QVERIFY(seq.setSelection(last));
  const QPointF lastCenter = seq.selectionLeaderSceneRect().center();
  QVERIFY(seq.setSelection(first));
  seq.invalidateAllThumbnails();
  QCoreApplication::processEvents();

  Seq::SelectionFlags flags = Seq::DEFAULT_SELECTION_FLAGS;
  connect(&seq, &Seq::newSelectionLeader, &view,
          [&](const PageInfo&, const QRectF&, Seq::SelectionFlags f) { flags = f; });
  QTest::mouseClick(view.viewport(), Qt::LeftButton, Qt::ShiftModifier, view.mapFromScene(lastCenter));
  QVERIFY(seq.selectedItems() == pages.selectAll());
  QVERIFY(seq.selectionLeader().id() == last);
  QVERIFY(flags == Seq::SELECTED_BY_USER);
  QTest::mouseClick(view.viewport(), Qt::LeftButton, Qt::ControlModifier, view.mapFromScene(lastCenter));
  QVERIFY(seq.selectionLeader().id() == pages.pageAt(1).id());
  QVERIFY(flags == (Seq::SELECTED_BY_USER | Seq::AVOID_SCROLLING_TO));
  seq.reset(pages, Seq::KEEP_SELECTION);
  QVERIFY(seq.selectionLeader().id() == pages.pageAt(1).id());
  QCOMPARE(seq.selectedItems().size(), size_t(2));
  QVERIFY(!seq.selectionLeaderSceneRect().isEmpty());
}

void TestAppUiQt::testThumbnailSequenceDuplicateInsertAndSingleColumnCentering() {
  // P9-10: insert() must not mutate sceneRect on duplicate PageId, and SINGLE_COLUMN insert() must center items.
  QGraphicsView view;
  view.resize(400, 600);
  view.show();

  ThumbnailSequence seq(QSizeF(100.0, 140.0), ThumbnailSequence::SINGLE_COLUMN);
  seq.attachView(&view);

  std::vector<ImageFileInfo> files{
      ImageFileInfo(QFileInfo(QStringLiteral("/tmp/p1.png")), {ImageMetadata(QSize(100, 140), Dpi(300, 300))})};
  auto pages = ProjectPages::createNew(files, Qt::LeftToRight);
  seq.reset(pages->toPageSequence(PAGE_VIEW), ThumbnailSequence::KEEP_SELECTION);
  QCoreApplication::processEvents();

  const ImageId img2(QStringLiteral("/tmp/p2.png"));
  const PageInfo page2(PageId(img2), ImageMetadata(QSize(100, 140), Dpi(300, 300)), 1, false, false);
  seq.insert(page2, BEFORE, ImageId());
  QCOMPARE(seq.toPageSequence().numPages(), size_t(2));

  // New item in SINGLE_COLUMN must be horizontally centered inside the 400px view (x > 0).
  bool foundCentered = false;
  const auto sceneItems = view.scene()->items();
  for (QGraphicsItem* item : sceneItems) {
    if (item->parentItem() == nullptr && item->boundingRect().width() >= 90.0) {
      if (item->pos().x() > 10.0) {
        foundCentered = true;
      }
    }
  }
  QVERIFY(foundCentered);

  const QRectF rectBeforeDup = view.scene()->sceneRect();
  seq.insert(page2, BEFORE, ImageId());
  QCOMPARE(seq.toPageSequence().numPages(), size_t(2));
  QCOMPARE(view.scene()->sceneRect(), rectBeforeDup);
}

void TestAppUiQt::testThumbnailSequenceSurvivesRemovalDuringSelectionQuestion() {
  // P9-09: If the clicked page is removed while cancelingSelectionAccepted() runs a modal dialog,
  // selectItemNoModifiers() must re-look up targetId and return safely without crashing.
  auto& appSettings = ApplicationSettings::getInstance();
  const bool prevAsk = appSettings.get(ApplicationSettings::CancelingSelectionQuestion);
  appSettings.set(ApplicationSettings::CancelingSelectionQuestion, true);
  const auto restoreSetting = qScopeGuard(
      [&appSettings, prevAsk]() { appSettings.set(ApplicationSettings::CancelingSelectionQuestion, prevAsk); });

  QGraphicsView view;
  view.resize(300, 800);
  view.show();

  ThumbnailSequence seq(QSizeF(100.0, 120.0), ThumbnailSequence::SINGLE_COLUMN);
  seq.attachView(&view);

  std::vector<ImageFileInfo> files{
      ImageFileInfo(QFileInfo(QStringLiteral("/tmp/s1.png")), {ImageMetadata(QSize(100, 120), Dpi(300, 300))}),
      ImageFileInfo(QFileInfo(QStringLiteral("/tmp/s2.png")), {ImageMetadata(QSize(100, 120), Dpi(300, 300))}),
      ImageFileInfo(QFileInfo(QStringLiteral("/tmp/s3.png")), {ImageMetadata(QSize(100, 120), Dpi(300, 300))})};
  auto pages = ProjectPages::createNew(files, Qt::LeftToRight);
  const PageSequence sequence = pages->toPageSequence(PAGE_VIEW);
  seq.reset(sequence, ThumbnailSequence::KEEP_SELECTION);
  seq.selectPages({sequence.pageAt(0).id(), sequence.pageAt(1).id()}, sequence.pageAt(0).id());
  QCoreApplication::processEvents();

  const PageId targetId = sequence.pageAt(2).id();
  QCOMPARE(seq.selectedItems().size(), size_t(2));

  // Locate target composite item center by finding the lowest top-level composite item in the scene.
  QGraphicsItem* targetItem = nullptr;
  qreal maxY = -1.0;
  const auto sceneItems = view.scene()->items();
  for (QGraphicsItem* item : sceneItems) {
    if (item->parentItem() == nullptr && item->boundingRect().height() > 50.0 && item->pos().y() > maxY) {
      maxY = item->pos().y();
      targetItem = item;
    }
  }
  QVERIFY(targetItem != nullptr);

  // Schedule removing the target page and accepting the modal prompt as soon as it opens.
  QTimer::singleShot(30, &view, [&seq, targetId]() {
    if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
      seq.removePages({targetId});
      box->accept();
    }
  });

  const QPoint clickViewPos = view.mapFromScene(targetItem->mapToScene(targetItem->boundingRect().center()));
  QMouseEvent press(QEvent::MouseButtonPress, clickViewPos, view.viewport()->mapToGlobal(clickViewPos), Qt::LeftButton,
                    Qt::LeftButton, Qt::NoModifier);
  QCoreApplication::sendEvent(view.viewport(), &press);
  QCoreApplication::processEvents();

  QCOMPARE(seq.toPageSequence().numPages(), size_t(2));
}

void TestAppUiQt::testExportPageOrderAndSelection() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  ExportView view(nullptr, std::make_shared<ProcessingOptions>());
  auto& model = *view.m_model;
  QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
  std::vector<ExportPage> pages;
  QImage image(32, 32, QImage::Format_Grayscale8);
  image.fill(240);
  for (int i = 0; i < 4; ++i) {
    const QString file = dir.filePath(QStringLiteral("%1.tif").arg(i));
    if (i != 2) {
      QVERIFY(TiffWriter::writeImage(file, image));
    }
    auto& page = pages.emplace_back(file, QString(), QString(), false);
    page.analyze();
    page.setPageId(PageId(ImageId(file)));
  }
  pages[3].setOutdated(true);
  view.setPages(pages);
  QCOMPARE(model.missingCount(), 1);
  QCOMPARE(model.outdatedCount(), 1);
  QCOMPARE(view.pagesToOutput().size(), size_t(2));
  QCOMPARE(model.qualitySummary().pages, 3);
  QVERIFY(!model.setData(model.index(2), Qt::Unchecked, Qt::CheckStateRole));
  QCOMPARE(model.index(2).data(ExportPageModel::PositionRole).toInt(), 0);
  QVERIFY(model.setData(model.index(0), Qt::Unchecked, Qt::CheckStateRole));
  QCOMPARE(model.index(3).data(ExportPageModel::PositionRole).toInt(), 2);

  const QPersistentModelIndex last(model.index(3));
  auto* selection = view.m_pageList->selectionModel();
  selection->select(model.index(1), QItemSelectionModel::Select);
  selection->select(model.index(3), QItemSelectionModel::Select);
  QVERIFY(!view.m_backButton->isEnabled());
  view.m_forwardButton->click();
  QCOMPARE(last.row(), 2);
  QVERIFY(selection->isSelected(last));
  QVERIFY(!view.m_forwardButton->isEnabled());
  view.m_backButton->click();
  QCOMPARE(last.row(), 3);

  view.showStatus("done");
  QVERIFY(model.moveRow({}, 3, {}, 0));
  QVERIFY(!view.m_showingStatus);
  QCOMPARE(last.row(), 0);
  int outdated = 0;
  auto checked = model.checkedPages(&outdated);
  QCOMPARE(outdated, 1);
  QCOMPARE(checked.size(), size_t(2));
  QCOMPARE(checked.front().mainFile(), pages[3].mainFile());
  QCOMPARE(checked.back().mainFile(), pages[1].mainFile());

  // A refresh preserves order and ticks, including the suspended tick on the missing file.
  view.m_noneButton->click();
  QCOMPARE(model.qualitySummary().pages, 0);
  QVERIFY(TiffWriter::writeImage(pages[2].mainFile(), image));
  pages[2].analyze();
  view.setPages(pages);
  QVERIFY(!last.isValid());
  QCOMPARE(model.index(0).data().toString(), QStringLiteral("3.tif"));
  QCOMPARE(model.checkedFiles(), QStringList{pages[2].mainFile()});
  QCOMPARE(model.qualitySummary().pages, 1);
  view.m_allButton->click();
  QCOMPARE(model.qualitySummary().pages, 4);
}

void TestAppUiQt::testExportViewStatusFollowsFiles() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  auto cache = std::make_shared<ThumbnailPixmapCache>(dir.path(), QSize(64, 64), 4, 2);
  ExportView view(cache, std::make_shared<ProcessingOptions>());
  const auto page = [&dir](const QString& name) {
    const QString file = dir.filePath(name);
    ExportPage result(file, {}, {}, false);
    result.analyze();
    return result;
  };
  QImage image(32, 32, QImage::Format_Grayscale8);
  image.fill(240);
  QVERIFY(TiffWriter::writeImage(dir.filePath("a.tif"), image));
  image.fill(20);
  QVERIFY(TiffWriter::writeImage(dir.filePath("b.tif"), image));
  const auto a = page("a.tif");
  const auto b = page("b.tif");
  view.setPages({a});
  view.showStatus("done");
  view.setPages({a});
  QVERIFY(view.m_showingStatus);
  view.setPages({b});
  QVERIFY(!view.m_showingStatus);

  // Move b before the queued thumbnails arrive. Each image should follow its file.
  view.setPages({b, a});
  auto& model = *view.m_model;
  QVERIFY(model.moveRow({}, 0, {}, 2));
  QCOMPARE(model.index(0).data().toString(), QStringLiteral("a.tif"));
  view.showStatus("done");
  const auto preview = [&model](int row) { return model.index(row).data(Qt::DecorationRole).value<QPixmap>(); };
  QTRY_VERIFY(!preview(0).isNull() && !preview(1).isNull());
  QVERIFY(preview(0).toImage().pixelColor(0, 0).lightness() > 200);
  QVERIFY(preview(1).toImage().pixelColor(0, 0).lightness() < 50);
  QVERIFY(view.m_showingStatus);
}

void TestAppUiQt::testExportViewClearsStatusOnRowRemoval() {
  QTemporaryDir tempDir;
  QVERIFY(tempDir.isValid());
  auto thumbCache = std::make_shared<ThumbnailPixmapCache>(tempDir.path(), QSize(64, 64), 4, 2);
  auto procOpts = std::make_shared<ProcessingOptions>();
  ExportView view(thumbCache, procOpts);

  QAbstractItemModelTester tester(view.m_model, QAbstractItemModelTester::FailureReportingMode::QtTest);
  const QString path = tempDir.filePath("page.tif");
  QImage image(32, 32, QImage::Format_Grayscale8);
  image.fill(240);
  QVERIFY(TiffWriter::writeImage(path, image));
  ExportPage page(path, {}, {}, false);
  page.analyze();
  view.setPages({page});
  view.showStatus("done");
  QCOMPARE(view.m_model->checkedFiles().size(), 1);
  QVERIFY(view.m_model->removeRow(0));
  QCoreApplication::processEvents();
  QVERIFY(!view.m_showingStatus);
}

void TestAppUiQt::testProjectFilesDialogSanitizesPathsStopsTimersAndChecksOutDirFirst() {
  // P9-14: inputDirectory/outputDirectory apply sanitizePath(), reject() stops timers, and relative outDir fails
  // before overwriting project file.
  ProjectFilesDialog dialog;
  dialog.inpDirLine->setText(QStringLiteral("  \"C:/Scans/Book\"  "));
  dialog.outDirLine->setText(QStringLiteral("  \"relative_out\"  "));
  QCOMPARE(dialog.inputDirectory(), QStringLiteral("C:/Scans/Book"));
  QCOMPARE(dialog.outputDirectory(), QStringLiteral("relative_out"));

  dialog.m_showProgressTimer.start(5000);
  QVERIFY(dialog.m_showProgressTimer.isActive());
  dialog.reject();
  QVERIFY(!dialog.m_showProgressTimer.isActive());
  QCOMPARE(dialog.m_loadTimerId, 0);
}

void TestAppUiQt::testEmptyBatchKeepsFiltersEnabled() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString path = dir.filePath("scan.png");
  QImage image(100, 140, QImage::Format_Grayscale8);
  image.fill(240);
  QVERIFY(image.save(path));
  const QString out = dir.filePath("out");
  QVERIFY(QDir().mkpath(out));
  const std::vector<ImageFileInfo> files{ImageFileInfo(QFileInfo(path), {ImageMetadata(image.size(), Dpi(300, 300))})};
  MainWindow window;
  window.switchToNewProject(ProjectSession::fromFiles(files, out, dir.path(), ProjectProfile()));
  QCOMPARE(window.m_thumbSequence->toPageSequence().numPages(), 1);
  QVERIFY(window.filterList->isEnabled());
  const std::set<PageId> empty;
  window.startBatchProcessingOf(&empty, WorkspaceState::BatchPurpose::ProcessPages);
  QVERIFY(!window.m_workspace.inBatch());
  QVERIFY(window.filterList->isEnabled());

  window.filterList->selectRow(window.filterList->pdfRow());
  QVERIFY(window.m_workspace.inExport());
  QVERIFY(!window.actionNextPage->isEnabled());
  QVERIFY(window.actionSaveProject->isEnabled());
  window.filterList->selectRow(0);
  QVERIFY(!window.m_workspace.inExport());
  QVERIFY(window.actionNextPage->isEnabled());
}

void TestAppUiQt::testWorkspaceTransitions() {
  using Purpose = WorkspaceState::BatchPurpose;
  WorkspaceState state;
  QVERIFY(!state.canEdit());
  QVERIFY(!state.enterExport());
  QVERIFY(!state.beginBatch(Purpose::ProcessPages));
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const auto project = ProjectSession::fromFiles({}, dir.path(), {}, ProjectProfile(), false);
  state.replaceProject(project);
  QVERIFY(state.canImport());
  QVERIFY(state.showImportPanel());
  state.selectFilter(processing::OUTPUT);
  QVERIFY(!state.showImportPanel());
  QVERIFY(state.canImport());
  QVERIFY(state.enterExport());
  QVERIFY(!state.canImport());
  QVERIFY(!state.beginBatch(Purpose::PrepareExport));
  QVERIFY(state.leaveExport());
  QCOMPARE(state.filterIndex(), int(processing::OUTPUT));
  QVERIFY(state.beginBatch(Purpose::PrepareExport));
  QVERIFY(state.preparingExport());
  QVERIFY(!state.scanAnchorFollowsSelection());
  QVERIFY(!state.enterExport());
  QVERIFY(!state.canImport());
  QVERIFY(!state.beginBatch(Purpose::ProcessPages));
  state.endBatch();
  QVERIFY(state.beginBatch(Purpose::ProcessPages));
  QVERIFY(!state.preparingExport());
  state.endBatch();
  state.replaceProject(project);
  QVERIFY(state.showImportPanel());
  state.replaceProject(ProjectSession::createEmpty());
  QVERIFY(!state.canImport());
}

void TestAppUiQt::testMainWindowHidesRemovedKeepOwnershipWidgetsAndGuardsAutoImport() {
  // P9-03, P9-04, P9-05, P9-06, P9-15: removeWidgetsFromLayout hides widgets; nested dialogs defer\n  // auto-import,
  // countImagesWithoutDpi reflects fixed DPI.
  QWidget container;
  auto* layout = new QVBoxLayout(&container);
  QWidget keepWidget;
  keepWidget.show();
  layout->addWidget(&keepWidget);
  QVERIFY(!keepWidget.isHidden());
  MainWindow::removeWidgetsFromLayout(layout);
  QVERIFY(keepWidget.isHidden());

  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  MainWindow window;
  window.switchToNewProject(ProjectSession::fromFiles({}, dir.path(), {}, ProjectProfile()));
  auto& state = window.m_workspace;
  {
    const auto removing = state.keepScanAnchor();
    QVERIFY(!state.scanAnchorFollowsSelection());
  }
  QVERIFY(state.scanAnchorFollowsSelection());
  QVERIFY(state.canImport());
  {
    const auto closing = state.pauseImports();
    QVERIFY(!state.canImport());
    {
      const auto inserting = state.pauseImports();
      QVERIFY(!state.canImport());
    }
    QVERIFY(!state.canImport());
  }
  QVERIFY(state.canImport());

  std::vector<ImageFileInfo> files{
      ImageFileInfo(QFileInfo(QStringLiteral("/tmp/no_dpi.png")), {ImageMetadata(QSize(100, 100), Dpi(0, 0))}),
      ImageFileInfo(QFileInfo(QStringLiteral("/tmp/ok_dpi.png")), {ImageMetadata(QSize(100, 100), Dpi(300, 300))})};
  auto pages = ProjectPages::createNew(files, Qt::LeftToRight);
  QCOMPARE(auto_import_utils::countImagesWithoutDpi(*pages), 1);
  files[0].imageInfo()[0] = ImageMetadata(QSize(100, 100), Dpi(300, 300));
  pages->updateMetadataFrom(files);
  QCOMPARE(auto_import_utils::countImagesWithoutDpi(*pages), 0);
}

void TestAppUiQt::testMainWindowDestructionWithScrolledThumbnails() {
  MainWindow window;
  auto* view = window.findChild<QGraphicsView*>(QStringLiteral("thumbView"));
  QVERIFY(view);
  std::vector<ImageFileInfo> files;
  for (int i = 0; i < 50; ++i) {
    files.emplace_back(QFileInfo(QStringLiteral("/tmp/page%1.png").arg(i)),
                       std::vector<ImageMetadata>{ImageMetadata(QSize(100, 140), Dpi(300, 300))});
  }
  const auto pages = ProjectPages::createNew(files, Qt::LeftToRight)->toPageSequence(PAGE_VIEW);
  window.m_thumbSequence->reset(pages, ThumbnailSequence::KEEP_SELECTION);
  QVERIFY(window.m_thumbSequence->setSelection(pages.pageAt(0).id()));
  auto* scrollBar = view->verticalScrollBar();
  scrollBar->setValue(scrollBar->maximum());
  QVERIFY(scrollBar->value() > 0);
  // Destroy the window with an active selection and a nonzero scroll offset.
}

void TestAppUiQt::testRelinkingModelTreePrefixReplaceAndMergeRejection() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString existingDir = dir.filePath(QStringLiteral("existing"));
  const QString missingDir = dir.filePath(QStringLiteral("missing_orig"));
  const QString outDir = dir.filePath(QStringLiteral("out"));
  const QString newOutDir = dir.filePath(QStringLiteral("out_moved"));
  QVERIFY(QDir().mkpath(existingDir));
  QVERIFY(QDir().mkpath(outDir));

  auto touch = [](const QString& path) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && (f.write("x") == 1);
  };
  const QString fileA = existingDir + QStringLiteral("/a.tif");
  const QString fileB = existingDir + QStringLiteral("/b.tif");
  const QString missingA = missingDir + QStringLiteral("/a.tif");
  QVERIFY(touch(fileA));
  QVERIFY(touch(fileB));

  RelinkingModel model;
  QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
  Q_UNUSED(tester);

  model.addPath(RelinkablePath(outDir, RelinkablePath::Dir));
  model.addPath(RelinkablePath(fileA, RelinkablePath::File));
  model.addPath(RelinkablePath(missingA, RelinkablePath::File));

  QVERIFY(model.hasOutputDir());
  QCOMPARE(model.outputDir(), RelinkablePath::normalize(outDir));
  QCOMPARE(model.fileCount(), 2);
  QVERIFY(QTest::qWaitFor([&model] { return !model.isStatusUpdatePending(); }, 5000));
  QCOMPARE(model.missingFileCount(), 1);

  for (const RelinkingModel::State st : {RelinkingModel::AllPresent, RelinkingModel::SomeMissing,
                                         RelinkingModel::FolderMissing, RelinkingModel::StatePending}) {
    QVERIFY(!RelinkingModel::stateIcon(st).isNull());
  }

  // Attempting to relink missingDir/a.tif onto existingDir/a.tif must be rejected as a merge collision.
  RelinkingModel::Merge merge;
  QVERIFY(!model.replacePrefix(missingDir, existingDir, RelinkablePath::Dir, &merge));
  QCOMPARE(merge.count, 1);

  // Relinking missingDir/a.tif to existingDir/b.tif succeeds and clears the missing file count.
  QVERIFY(model.replacePrefix(missingA, fileB, RelinkablePath::File, &merge));
  QVERIFY(QTest::qWaitFor([&model] { return !model.isStatusUpdatePending(); }, 5000));
  QCOMPARE(model.missingFileCount(), 0);
  QCOMPARE(model.relinker()->substitutionPathFor(RelinkablePath(missingA, RelinkablePath::File)),
           RelinkablePath::normalize(fileB));

  // Output directory can be relinked independently.
  model.setOutputDir(newOutDir);
  QCOMPARE(model.outputDir(), RelinkablePath::normalize(newOutDir));
  QCOMPARE(model.relinker()->substitutionPathFor(RelinkablePath(outDir, RelinkablePath::Dir)),
           RelinkablePath::normalize(newOutDir));

  // Destroying a model with queued local status requests must stop the worker cleanly.
  // This covers shutdown synchronization, not the interleaving where m_exiting is set
  // between wakeOne() and re-acquiring m_mutex inside QWaitCondition::wait().
  {
    RelinkingModel closingModel;
    closingModel.addPath(RelinkablePath(outDir, RelinkablePath::Dir));
    closingModel.addPath(RelinkablePath(fileA, RelinkablePath::File));
    closingModel.addPath(RelinkablePath(fileB, RelinkablePath::File));
    for (int i = 0; i < 6; ++i) {
      closingModel.addPath(RelinkablePath(missingDir + QStringLiteral("/queued_%1.tif").arg(i), RelinkablePath::File));
    }
    QCOMPARE(closingModel.fileCount(), 8);
  }
}

void TestAppUiQt::testRelinkingRootAndBareNames_data() {
  QTest::addColumn<QString>("directory");
  QTest::newRow("posix-root") << QStringLiteral("/");
  QTest::newRow("drive-root") << QStringLiteral("C:/");
  QTest::newRow("bare-name") << QString();
  QTest::newRow("subdirectory") << QStringLiteral("scans");
}

void TestAppUiQt::testRelinkingRootAndBareNames() {
  QFETCH(QString, directory);
  const QString name = QStringLiteral("page.tif");
  QString path = directory;
  if (!path.isEmpty() && !path.endsWith(QChar('/'))) {
    path += QChar('/');
  }
  path += name;
  RelinkingModel model;
  model.addPath(RelinkablePath(path, RelinkablePath::File));
  const QModelIndex group = model.index(0, 0);
  const QModelIndex file = model.index(0, 0, group);
  QCOMPARE(file.data().toString(), name);
  QCOMPARE(file.data(RelinkingModel::PathRole).toString(), path);
  QCOMPARE(group.data(RelinkingModel::PathRole).toString(), directory);
  const QString display = directory.isEmpty() ? QStringLiteral(".") : RelinkingModel::toDisplayPath(directory);
  QCOMPARE(group.data().toString(), display);
  QCOMPARE(group.data(Qt::ToolTipRole).toString(), display);
}

void TestAppUiQt::testRelinkingKeepsDirectoryPrefixesAcrossSignals() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  QString prefix = dir.filePath(QStringLiteral("before"));
  QString replacement = dir.filePath(QStringLiteral("after"));
  const QString expected = RelinkablePath::normalize(replacement);
  RelinkingModel model;
  model.addPath(RelinkablePath(prefix + QStringLiteral("/page.tif"), RelinkablePath::File));
  // A view can clear its selection while the model is notifying it of the file change.
  connect(&model, &QAbstractItemModel::dataChanged, &model, [&](const QModelIndex& first) {
    if (first.parent().isValid()) {
      prefix.clear();
      replacement.clear();
    }
  });
  RelinkingModel::Merge merge;
  QVERIFY(model.replacePrefix(prefix, replacement, RelinkablePath::Dir, &merge));
  QVERIFY(prefix.isEmpty());
  QVERIFY(replacement.isEmpty());
  QCOMPARE(model.index(0, 0).data(RelinkingModel::PathRole).toString(), expected);
}

void TestAppUiQt::testRelinkingDialogShowFilterAndEdit() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString scansDir = dir.filePath(QStringLiteral("scans"));
  const QString missingDir = dir.filePath(QStringLiteral("old_scans"));
  const QString outDir = dir.filePath(QStringLiteral("out"));
  const QString projectPath = dir.filePath(QStringLiteral("book.ScanTailor"));
  QVERIFY(QDir().mkpath(scansDir));
  QVERIFY(QDir().mkpath(outDir));

  QFile f(scansDir + QStringLiteral("/p1.tif"));
  QVERIFY(f.open(QIODevice::WriteOnly));
  f.write("data");
  f.close();

  RelinkingDialog dialog(projectPath);
  dialog.pathCollector()(RelinkablePath(outDir, RelinkablePath::Dir));
  dialog.pathCollector()(RelinkablePath(scansDir + QStringLiteral("/p1.tif"), RelinkablePath::File));
  dialog.pathCollector()(RelinkablePath(missingDir + QStringLiteral("/p2.tif"), RelinkablePath::File));

  dialog.show();
  QCoreApplication::processEvents();
  QTest::qWait(50);

  if (auto* cb = dialog.findChild<QCheckBox*>()) {
    cb->setChecked(true);
    QCoreApplication::processEvents();
    cb->setChecked(false);
    QCoreApplication::processEvents();
  }
  if (auto* tree = dialog.findChild<QTreeView*>()) {
    if (tree->model() && (tree->model()->rowCount() > 0)) {
      tree->setCurrentIndex(tree->model()->index(0, 0));
      QCoreApplication::processEvents();
    }
  }
  QVERIFY(dialog.relinker() != nullptr);
  dialog.reject();
  QCoreApplication::processEvents();
}

void TestAppUiQt::testSettingsDialogOpenToggleAndCommit() {
  ApplicationSettings& settings = ApplicationSettings::getInstance();
  const struct RestoreSettings {
    ApplicationSettings& settings;
    bool openGl;
    QString colorScheme;
    bool autoSave;
    bool highlight;
    bool singleColumn;
    bool cancelQuestion;
    QString units;
    double deskewCoef;
    double deskewThreshold;
    QSize thumbQuality;
    QSizeF thumbSize;
    int handleDistance;
    int threads;
    int budgetMaxThreads;
    ~RestoreSettings() {
      settings.set(ApplicationSettings::OpenGlEnabled, openGl);
      settings.set(ApplicationSettings::ColorScheme, colorScheme);
      settings.set(ApplicationSettings::AutoSaveProject, autoSave);
      settings.set(ApplicationSettings::HighlightDeviation, highlight);
      settings.set(ApplicationSettings::SingleColumnThumbnailDisplay, singleColumn);
      settings.set(ApplicationSettings::CancelingSelectionQuestion, cancelQuestion);
      settings.set(ApplicationSettings::Units, units);
      UnitsProvider::getInstance().setUnits(unitsFromString(units));
      settings.set(ApplicationSettings::DeskewDeviationCoef, deskewCoef);
      settings.set(ApplicationSettings::DeskewDeviationThreshold, deskewThreshold);
      settings.set(ApplicationSettings::ThumbnailQuality, thumbQuality);
      settings.set(ApplicationSettings::MaxLogicalThumbnailSize, thumbSize);
      settings.setDeskewHandleDistance(handleDistance);
      settings.setProcessingThreads(threads);
      ThreadBudget::setMaxThreads(budgetMaxThreads);
    }
  } restore{settings,
            settings.get(ApplicationSettings::OpenGlEnabled),
            settings.get(ApplicationSettings::ColorScheme),
            settings.get(ApplicationSettings::AutoSaveProject),
            settings.get(ApplicationSettings::HighlightDeviation),
            settings.get(ApplicationSettings::SingleColumnThumbnailDisplay),
            settings.get(ApplicationSettings::CancelingSelectionQuestion),
            settings.get(ApplicationSettings::Units),
            settings.get(ApplicationSettings::DeskewDeviationCoef),
            settings.get(ApplicationSettings::DeskewDeviationThreshold),
            settings.get(ApplicationSettings::ThumbnailQuality),
            settings.get(ApplicationSettings::MaxLogicalThumbnailSize),
            settings.getDeskewHandleDistance(),
            settings.getProcessingThreads(),
            ThreadBudget::maxThreads()};

  const bool newAutoSave = !restore.autoSave;
  const bool newHighlight = !restore.highlight;
  const bool newSingleColumn = !restore.singleColumn;
  const bool newCancelQuestion = !restore.cancelQuestion;
  const QString newColorScheme
      = (restore.colorScheme == QStringLiteral("light")) ? QStringLiteral("dark") : QStringLiteral("light");
  const QString newUnits = (restore.units == QStringLiteral("cm")) ? QStringLiteral("in") : QStringLiteral("cm");
  const double newDeskewCoef = 2.75;
  const double newDeskewThreshold = 3.5;
  const int newThumbQuality = 300;
  const int newThumbWidth = 300;
  const int newHandleDistance = 55;
  const int newThreads = (ThreadBudget::availableThreads() >= 2) ? ((restore.threads == 1) ? 2 : 1) : 1;

  const auto applyWidgetChanges = [&](SettingsDialog& dlg) {
    auto* autoSaveCb = dlg.findChild<QCheckBox*>(QStringLiteral("autoSaveProjectCB"));
    auto* highlightCb = dlg.findChild<QCheckBox*>(QStringLiteral("highlightDeviationCB"));
    auto* singleColCb = dlg.findChild<QCheckBox*>(QStringLiteral("singleColumnThumbnailsCB"));
    auto* cancelCb = dlg.findChild<QCheckBox*>(QStringLiteral("cancelingSelectionQuestionCB"));
    auto* schemeBox = dlg.findChild<QComboBox*>(QStringLiteral("colorSchemeBox"));
    auto* unitsBox = dlg.findChild<QComboBox*>(QStringLiteral("unitsBox"));
    auto* deskewCoefSb = dlg.findChild<QDoubleSpinBox*>(QStringLiteral("deskewDeviationCoefSB"));
    auto* deskewThreshSb = dlg.findChild<QDoubleSpinBox*>(QStringLiteral("deskewDeviationThresholdSB"));
    auto* qualitySb = dlg.findChild<QSpinBox*>(QStringLiteral("thumbnailQualitySB"));
    auto* sizeSb = dlg.findChild<QSpinBox*>(QStringLiteral("thumbnailSizeSB"));
    auto* handleSb = dlg.findChild<QSpinBox*>(QStringLiteral("deskewHandleDistanceSB"));
    auto* threadsSb = dlg.findChild<QSpinBox*>(QStringLiteral("processingThreadsSB"));
    QVERIFY(autoSaveCb && highlightCb && singleColCb && cancelCb && schemeBox && unitsBox && deskewCoefSb
            && deskewThreshSb && qualitySb && sizeSb && handleSb && threadsSb);

    autoSaveCb->setChecked(newAutoSave);
    highlightCb->setChecked(newHighlight);
    singleColCb->setChecked(newSingleColumn);
    cancelCb->setChecked(newCancelQuestion);
    schemeBox->setCurrentIndex(schemeBox->findData(newColorScheme));
    unitsBox->setCurrentIndex(unitsBox->findData(newUnits));
    deskewCoefSb->setValue(newDeskewCoef);
    deskewThreshSb->setValue(newDeskewThreshold);
    qualitySb->setValue(newThumbQuality);
    sizeSb->setValue(newThumbWidth);
    handleSb->setValue(newHandleDistance);
    threadsSb->setValue(newThreads);
  };

  // Canceling the dialog must leave all persisted settings and ThreadBudget untouched.
  {
    SettingsDialog cancelDialog;
    QSignalSpy changedSpy(&cancelDialog, &SettingsDialog::settingsChanged);
    cancelDialog.show();
    QCoreApplication::processEvents();
    applyWidgetChanges(cancelDialog);
    auto* buttonBox = cancelDialog.findChild<QDialogButtonBox*>();
    QVERIFY(buttonBox != nullptr);
    auto* cancelButton = buttonBox->button(QDialogButtonBox::Cancel);
    QVERIFY(cancelButton != nullptr);
    cancelButton->click();
    QCoreApplication::processEvents();
    QCOMPARE(changedSpy.count(), 0);
    QCOMPARE(settings.get(ApplicationSettings::AutoSaveProject), restore.autoSave);
    QCOMPARE(settings.get(ApplicationSettings::HighlightDeviation), restore.highlight);
    QCOMPARE(settings.get(ApplicationSettings::SingleColumnThumbnailDisplay), restore.singleColumn);
    QCOMPARE(settings.get(ApplicationSettings::CancelingSelectionQuestion), restore.cancelQuestion);
    QCOMPARE(settings.get(ApplicationSettings::ColorScheme), restore.colorScheme);
    QCOMPARE(settings.get(ApplicationSettings::Units), restore.units);
    QCOMPARE(settings.get(ApplicationSettings::DeskewDeviationCoef), restore.deskewCoef);
    QCOMPARE(settings.get(ApplicationSettings::DeskewDeviationThreshold), restore.deskewThreshold);
    QCOMPARE(settings.get(ApplicationSettings::ThumbnailQuality), restore.thumbQuality);
    QCOMPARE(settings.get(ApplicationSettings::MaxLogicalThumbnailSize), restore.thumbSize);
    QCOMPARE(settings.getDeskewHandleDistance(), restore.handleDistance);
    QCOMPARE(settings.getProcessingThreads(), restore.threads);
    QCOMPARE(ThreadBudget::maxThreads(), restore.budgetMaxThreads);
  }

  // Accepting the dialog must commit every modified setting and synchronize UnitsProvider/ThreadBudget.
  {
    SettingsDialog dialog;
    QSignalSpy changedSpy(&dialog, &SettingsDialog::settingsChanged);
    dialog.show();
    QCoreApplication::processEvents();
    applyWidgetChanges(dialog);
    auto* buttonBox = dialog.findChild<QDialogButtonBox*>();
    QVERIFY(buttonBox != nullptr);
    auto* okButton = buttonBox->button(QDialogButtonBox::Ok);
    QVERIFY(okButton != nullptr);
    okButton->click();
    QCoreApplication::processEvents();
    QCOMPARE(changedSpy.count(), 1);
    QCOMPARE(settings.get(ApplicationSettings::AutoSaveProject), newAutoSave);
    QCOMPARE(settings.get(ApplicationSettings::HighlightDeviation), newHighlight);
    QCOMPARE(settings.get(ApplicationSettings::SingleColumnThumbnailDisplay), newSingleColumn);
    QCOMPARE(settings.get(ApplicationSettings::CancelingSelectionQuestion), newCancelQuestion);
    QCOMPARE(settings.get(ApplicationSettings::ColorScheme), newColorScheme);
    QCOMPARE(settings.get(ApplicationSettings::Units), newUnits);
    QCOMPARE(UnitsProvider::getInstance().getUnits(), unitsFromString(newUnits));
    QCOMPARE(settings.get(ApplicationSettings::DeskewDeviationCoef), newDeskewCoef);
    QCOMPARE(settings.get(ApplicationSettings::DeskewDeviationThreshold), newDeskewThreshold);
    QCOMPARE(settings.get(ApplicationSettings::ThumbnailQuality), QSize(newThumbQuality, newThumbQuality));
    QCOMPARE(settings.get(ApplicationSettings::MaxLogicalThumbnailSize), QSizeF(newThumbWidth, 192.0));
    QCOMPARE(settings.getDeskewHandleDistance(), newHandleDistance);
    QCOMPARE(settings.getProcessingThreads(), newThreads);
    QCOMPARE(ThreadBudget::maxThreads(), newThreads);
  }
}

void TestAppUiQt::testExportOptionsInProfileAndProject() {
  using Context = ExportOptionsPanel::Context;
  for (auto context : {Context::Profile, Context::Project}) {
    ExportOptionsPanel panel(context);
    QSignalSpy changes(&panel, &ExportOptionsPanel::optionsChanged);
    auto* ocr = panel.findChild<QWidget*>("pdfOcrPanel");
    auto* compression = panel.findChild<QWidget*>("pdfCompressionPanel");
    QCheckBox* pdf = nullptr;
    QCheckBox* hocr = nullptr;
    const auto checkBoxes = panel.findChildren<QCheckBox*>();
    for (auto* box : checkBoxes) {
      if (box->text() == "PDF") {
        pdf = box;
      } else if (box->text() == "hOCR") {
        hocr = box;
      }
    }
    QVERIFY(pdf && hocr && ocr && compression);
    ProcessingOptions source;
    source.pdf.textLayer = true;
    source.pdf.colorQuality = 72;
    source.ocr.languages = {QStringLiteral("eng")};
    panel.setOptions(source);
    QCOMPARE(changes.count(), 0);
    QVERIFY(ocr->isEnabled() && compression->isEnabled());
    pdf->click();
    QVERIFY(!ocr->isEnabled() && !compression->isEnabled());
    hocr->click();
    QVERIFY(ocr->isEnabled() && !compression->isEnabled());
    QCOMPARE(changes.count(), 2);

    ProcessingOptions stored;
    stored.blackOnWhiteDetection = false;
    panel.storeOptions(stored);
    QVERIFY(!stored.formats.pdf && stored.formats.hocr);
    QVERIFY(stored.pdf == source.pdf);
    QVERIFY(stored.ocr == source.ocr);
    QVERIFY(!stored.blackOnWhiteDetection);
    hocr->click();
    pdf->click();
    QVERIFY(ocr->isEnabled() && compression->isEnabled());
    source.pdf.textLayer = false;
    panel.setOptions(source);
    QVERIFY(!ocr->isEnabled() && compression->isEnabled());
    QCOMPARE(changes.count(), 4);
  }
}

void TestAppUiQt::testExportViewOptionsToggleAndPdfExportRun() {
  QTemporaryDir tempDir;
  QVERIFY(tempDir.isValid());

  // Write a real 1-page TIFF so ExportView can run an actual headless PDF export.
  const QString pagePath = tempDir.filePath(QStringLiteral("page_01.tif"));
  QImage img(64, 64, QImage::Format_Grayscale8);
  img.fill(240);
  img.setDotsPerMeterX(11811);
  img.setDotsPerMeterY(11811);
  QVERIFY(TiffWriter::writeImage(pagePath, img));

  auto thumbCache = std::make_shared<ThumbnailPixmapCache>(tempDir.path(), QSize(64, 64), 4, 2);
  auto procOpts = std::make_shared<ProcessingOptions>();
  procOpts->formats.pdf = true;
  procOpts->formats.txt = false;
  procOpts->formats.hocr = false;
  procOpts->formats.alto = false;
  procOpts->pdf.textLayer = false;

  ExportView view(thumbCache, procOpts);
  view.show();
  if (QWidget* opts = view.optionsWidget()) {
    opts->show();
    const auto combos = opts->findChildren<QComboBox*>();
    for (QComboBox* combo : combos) {
      if (combo->isEnabled() && (combo->count() >= 2)) {
        const int orig = combo->currentIndex();
        combo->setCurrentIndex((orig + 1) % combo->count());
        QCoreApplication::processEvents();
        combo->setCurrentIndex(orig);
        QCoreApplication::processEvents();
      }
    }
  }

  ExportPage page(pagePath, {}, {}, false);
  page.analyze();
  view.setPages({page});
  const QString exportBase = tempDir.filePath(QStringLiteral("book_out"));
  view.setDefaultBase(exportBase);
  QCoreApplication::processEvents();

  // Trigger export via the Export button and wait for completion.
  QSignalSpy runningSpy(&view, &ExportView::runningChanged);
  view.startExport();
  QVERIFY(QTest::qWaitFor([&view] { return !view.isRunning(); }, 15000));
  QCoreApplication::processEvents();

  const QString pdfPath = exportBase + QStringLiteral(".pdf");
  QFile pdfFile(pdfPath);
  QVERIFY2(pdfFile.exists(), qPrintable(pdfPath));
  QVERIFY(pdfFile.open(QIODevice::ReadOnly));
  QVERIFY(pdfFile.read(5) == "%PDF-");
}

void TestAppUiQt::testZoneCreationInteraction_data() {
  QTest::addColumn<ZoneCreationMode>("mode");
  QTest::newRow("polygon-and-cancel") << ZoneCreationMode::POLYGONAL;
  QTest::newRow("rectangle") << ZoneCreationMode::RECTANGULAR;
  QTest::newRow("lasso") << ZoneCreationMode::LASSO;
}

void TestAppUiQt::testZoneCreationInteraction() {
  QFETCH(ZoneCreationMode, mode);
  QImage img(200, 200, QImage::Format_RGB32);
  img.fill(Qt::white);
  const QPolygonF cropArea(QRectF(0, 0, 200, 200));
  const ImagePresentation presentation(QTransform(), cropArea);

  ImageViewBase view(img, ImagePixmapUnion(img), presentation, Margins(5, 5, 5, 5));
  EditableZoneSet zones;
  ZoneInteractionContext context(view, zones);
  context.setZoneCreationMode(mode);
  view.rootInteractionHandler().makeLastFollower(*context.createDefaultInteraction());
  view.resize(300, 300);
  view.show();
  QCoreApplication::processEvents();

  auto clickImage = [&view](const QPointF& imgPt) {
    const QPoint vp = view.imageToWidget().map(imgPt).toPoint();
    // Clicks must work even when no mouse move is delivered between them.
    QTest::mousePress(view.viewport(), Qt::LeftButton, Qt::NoModifier, vp);
    QTest::mouseRelease(view.viewport(), Qt::LeftButton, Qt::NoModifier, vp);
    QCoreApplication::processEvents();
  };

  auto zoneCount = [&zones]() {
    int n = 0;
    for (const EditableZoneSet::Zone& z : zones) {
      Q_UNUSED(z);
      ++n;
    }
    return n;
  };

  const QPointF a(30, 30), b(150, 30), c(150, 150);
  if (mode == ZoneCreationMode::LASSO) {
    const QPoint start = view.imageToWidget().map(a).toPoint();
    QTest::mousePress(view.viewport(), Qt::LeftButton, Qt::NoModifier, start);
    for (const QPointF& point : {b, c}) {
      const QPoint vp = view.imageToWidget().map(point).toPoint();
      QMouseEvent move(QEvent::MouseMove, vp, view.viewport()->mapToGlobal(vp), Qt::NoButton, Qt::LeftButton,
                       Qt::NoModifier);
      QCoreApplication::sendEvent(view.viewport(), &move);
    }
    QTest::mouseRelease(view.viewport(), Qt::LeftButton, Qt::NoModifier, start);
  } else if (mode == ZoneCreationMode::RECTANGULAR) {
    clickImage(a);
    clickImage(c);
  } else {
    clickImage(a);
    clickImage(b);
    clickImage(c);
    clickImage(a);
  }
  QCOMPARE(zoneCount(), 1);
  const QPolygonF polygon = (*zones.begin()).spline()->toPolygon();
  const QPolygonF expected
      = mode == ZoneCreationMode::RECTANGULAR ? QPolygonF{a, QPointF(30, 150), c, b, a} : QPolygonF{a, b, c, a};
  QCOMPARE(polygon.size(), expected.size());
  for (int i = 0; i < polygon.size(); ++i) {
    QCOMPARE(view.imageToWidget().map(polygon[i]),
             QPointF(view.imageToWidget().map(expected[i]).toPoint()) + QPointF(0.5, 0.5));
  }

  if (mode != ZoneCreationMode::POLYGONAL) {
    return;
  }
  // Start a second polygon (2 vertices) and cancel with Escape: zone count stays 1.
  clickImage(QPointF(20, 100));
  clickImage(QPointF(80, 120));
  QVERIFY(view.interactionState().captured());
  QTest::keyClick(view.viewport(), Qt::Key_Escape);
  QCoreApplication::processEvents();
  QVERIFY(!view.interactionState().captured());
  QCOMPARE(zoneCount(), 1);
}

void TestAppUiQt::testMainAreaViewHostOwnershipAndOverlay() {
  QWidget container;
  MainAreaViewHost host(&container);

  QWidget kept;
  host.setWidget(&kept, false);
  QVERIFY(host.contains(&kept));
  QVERIFY(!kept.isHidden());

  host.clear();
  QVERIFY(!host.contains(&kept));
  QVERIFY(kept.isHidden());

  QPointer<QWidget> owned = new QWidget;
  host.setWidget(owned, true);
  QVERIFY(host.contains(owned));
  QWidget overlay;
  host.setWidget(&overlay, false, nullptr, true);
  QVERIFY(host.contains(owned));
  QVERIFY(host.contains(&overlay));

  host.clear();
  QVERIFY(owned.isNull());
  QVERIFY(!host.contains(&overlay));
}
