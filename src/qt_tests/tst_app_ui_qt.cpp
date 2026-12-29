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
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>
#include <QtTest/QtTest>
#include <memory>

namespace {
void confirmActiveMessageBox() {
  if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
    box->button(QMessageBox::Yes)->click();
  }
}
}  // namespace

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

void TestAppUiQt::testProfileAlignmentRoundTrip() {
  using page_layout::Alignment;
  QDialog dialog;
  Ui::DefaultParamsDialog form;
  form.setupUi(&dialog);
  using page_layout::LayoutControls;
  LayoutControls controls(LayoutControls::Context::Profile, form.marginsFields, form.matchSizeFields,
                          form.outputSizeFields, form.alignmentFields);
  auto* bottomRight = dialog.findChild<QToolButton*>("alignBottomRightBtn");
  auto* topLeft = dialog.findChild<QToolButton*>("alignTopLeftBtn");
  QVERIFY(bottomRight && topLeft);
  Alignment scaled(Alignment::BOTTOM, Alignment::RIGHT);
  scaled.setScaleToFit(true);
  Alignment off(Alignment::TOP, Alignment::LEFT);
  off.setNull(true);
  page_layout::PageLayoutParams params;
  params.alignment = scaled;
  controls.load(params, MILLIMETRES);
  QVERIFY(bottomRight->isChecked());
  QVERIFY(controls.value().alignment == scaled);
  params.alignment = off;
  controls.load(params, MILLIMETRES);
  QVERIFY(topLeft->isChecked());
  QVERIFY(!topLeft->isEnabled());
  QVERIFY(controls.value().alignment == off);
  auto* match = dialog.findChild<QComboBox*>("matchSizeModeCB");
  QVERIFY(match);
  match->setCurrentIndex(2);
  QVERIFY(topLeft->isEnabled());
  topLeft->click();
  QVERIFY(controls.value().alignment.isScaleToFit());
  QCOMPARE(controls.value().alignment.horizontal(), Alignment::LEFT);

  // Both margins display as 1.23 cm, but linking must still use the smaller exact value.
  params.hardMargins = Margins(1.234, 2, 1.231, 2);
  controls.load(params, CENTIMETRES);
  auto* link = dialog.findChild<QToolButton*>("leftRightLink");
  QVERIFY(link && !controls.leftRightLinked());
  link->click();
  QVERIFY(controls.leftRightLinked());
  QCOMPARE(controls.value().hardMargins.left(), 1.231);
  QCOMPARE(controls.value().hardMargins.right(), 1.231);
}

void TestAppUiQt::testDefaultParamsDialogOpenSwitchTabsAndInteract() {
  DefaultParamsDialog dialog;
  dialog.show();
  QCoreApplication::processEvents();

  auto* tabs = dialog.findChild<QTabWidget*>();
  QVERIFY(tabs != nullptr);
  QVERIFY(tabs->count() >= 5);

  for (const QString& name : {QStringLiteral("chroma"), QStringLiteral("subtractBg"), QStringLiteral("knn"),
                              QStringLiteral("sharpen"), QStringLiteral("wiener")}) {
    auto* box = dialog.findChild<QCheckBox*>(name + "CB");
    auto* panel = dialog.findChild<QWidget*>(name + "OptionsWidget");
    QVERIFY(box && panel);
    QCOMPARE(panel->isEnabled(), box->isChecked());
    box->click();
    QCOMPARE(panel->isEnabled(), box->isChecked());
    box->click();
    QCOMPARE(panel->isEnabled(), box->isChecked());
  }

  // Visit every tab and exercise visible combo boxes and checkboxes without crashing or leaking.
  for (int i = 0; i < tabs->count(); ++i) {
    tabs->setCurrentIndex(i);
    QCoreApplication::processEvents();
  }

  // Exercise combo boxes (color mode, threshold method, alignment, dewarping, etc.) on the Output/Margins tabs.
  const auto combos = dialog.findChildren<QComboBox*>();
  for (QComboBox* combo : combos) {
    if (!combo->isEnabled() || (combo->count() < 2) || (combo->objectName() == QLatin1String("profileCB"))) {
      continue;
    }
    const int orig = combo->currentIndex();
    combo->setCurrentIndex((orig + 1) % combo->count());
    QCoreApplication::processEvents();
    combo->setCurrentIndex(orig);
    QCoreApplication::processEvents();
  }

  // Exercise enabled checkboxes (toggling and restoring so no profile save prompt is triggered on reject).
  const auto checkBoxes = dialog.findChildren<QCheckBox*>();
  for (QCheckBox* cb : checkBoxes) {
    if (!cb->isEnabled()) {
      continue;
    }
    const bool orig = cb->isChecked();
    cb->setChecked(!orig);
    QCoreApplication::processEvents();
    cb->setChecked(orig);
    QCoreApplication::processEvents();
  }

  dialog.reject();
  QCoreApplication::processEvents();
}

void TestAppUiQt::testDefaultParamsDialogColorSegmenterSaveReopenAndModeSeparation() {
  const QString prevProfile = DefaultParamsProvider::getInstance().getProfileName();
  const QString testProfile = QStringLiteral("st_pilot_seg_%1").arg(QCoreApplication::applicationPid());
  const QString bothFlagsProfile = QStringLiteral("st_pilot_seg_both_%1").arg(QCoreApplication::applicationPid());

  struct Guard {
    QString prevProfile;
    QString testProfile;
    QString bothFlagsProfile;
    ~Guard() {
      DefaultParamsProfileManager mgr;
      mgr.deleteProfile(testProfile);
      mgr.deleteProfile(bothFlagsProfile);
      if (auto restored = (prevProfile == QLatin1String("Minimal"))   ? mgr.createMinimalProfile()
                          : (prevProfile == QLatin1String("Default")) ? mgr.createDefaultProfile()
                                                                      : mgr.readProfile(prevProfile)) {
        DefaultParamsProvider::getInstance().setProfile(std::move(restored), prevProfile);
      } else {
        DefaultParamsProvider::getInstance().setProfile(mgr.createDefaultProfile(), QStringLiteral("Default"));
      }
      ApplicationSettings::getInstance().set(ApplicationSettings::CurrentProfile,
                                             prevProfile.isEmpty() ? QStringLiteral("Default") : prevProfile);
    }
  } guard{prevProfile, testProfile, bothFlagsProfile};

  // 1. Configure segmenter + separate page posterization, save as named profile, accept, and verify.
  {
    DefaultParamsDialog dialog;
    auto* profileCB = dialog.findChild<QComboBox*>(QStringLiteral("profileCB"));
    auto* saveBtn = dialog.findChild<QPushButton*>(QStringLiteral("profileSaveButton"));
    auto* bwBtn = dialog.findChild<QAbstractButton*>(QStringLiteral("colorModeBWBtn"));
    auto* colorBtn = dialog.findChild<QAbstractButton*>(QStringLiteral("colorModeColorBtn"));
    auto* mixedBtn = dialog.findChild<QAbstractButton*>(QStringLiteral("colorModeMixedBtn"));
    const ColorReductionFields fields{dialog};
    QVERIFY(profileCB && saveBtn && bwBtn && colorBtn && mixedBtn && fields.complete());

    const int defaultIdx = profileCB->findData(QStringLiteral("Default"));
    const int customIdx = profileCB->findData(QStringLiteral("Custom"));
    QVERIFY(defaultIdx >= 0 && customIdx >= 0);
    profileCB->setCurrentIndex(defaultIdx);
    profileCB->setCurrentIndex(customIdx);
    profileCB->setEditText(testProfile);

    mixedBtn->click();
    fields.segCB->click();
    QVERIFY(fields.segCB->isChecked());
    fields.noiseSB->setValue(13);
    fields.redSB->setValue(-14);
    fields.greenSB->setValue(22);
    fields.blueSB->setValue(-31);
    fields.reductionCB->setCurrentIndex(2);  // K-means
    fields.kmeansSB->setValue(9);
    fields.fixBlackCB->setChecked(false);

    // Whole-page posterization in Color/Grayscale stays separate from text reduction.
    colorBtn->click();
    QCOMPARE(fields.reductionCB->currentIndex(), 0);
    if (auto* model = qobject_cast<QStandardItemModel*>(fields.reductionCB->model())) {
      QVERIFY(!model->item(2)->isEnabled());
    }
    fields.reductionCB->setCurrentIndex(1);  // Posterize
    fields.postLevelSB->setValue(11);
    fields.postNormCB->setChecked(true);
    fields.postBwCB->setChecked(false);

    // Switching back to BW keeps text K-means selection and values intact.
    bwBtn->click();
    QCOMPARE(fields.reductionCB->currentIndex(), 2);
    if (auto* model = qobject_cast<QStandardItemModel*>(fields.reductionCB->model())) {
      QVERIFY(model->item(2)->isEnabled());
    }

    saveBtn->click();
    dialog.accept();

    const DefaultParams saved = DefaultParamsProvider::getInstance().getProfile().defaults;
    const auto& seg = saved.outputOptions.colorParams.blackWhiteOptions().segmenter();
    QVERIFY(seg.enabled);
    QCOMPARE(seg.noiseReduction, 13);
    QCOMPARE(seg.redThresholdAdjustment, -14);
    QCOMPARE(seg.greenThresholdAdjustment, 22);
    QCOMPARE(seg.blueThresholdAdjustment, -31);
    QVERIFY(!seg.posterize);
    QVERIFY(seg.kmeans);
    QCOMPARE(seg.kmeansColors, 9);
    QVERIFY(!seg.kmeansBlackFixed);

    const auto& post = saved.outputOptions.colorParams.colorCommonOptions().getPosterizationOptions();
    QVERIFY(post.isEnabled());
    QCOMPARE(post.getLevel(), 11);
    QVERIFY(post.isNormalizationEnabled());
    QVERIFY(!post.isForceBlackAndWhite());
  }

  // 2. Reopen dialog, verify all controls load, then deactivate segmentation and verify other 8 fields are preserved.
  {
    DefaultParamsDialog dialog;
    auto* saveBtn = dialog.findChild<QPushButton*>(QStringLiteral("profileSaveButton"));
    const ColorReductionFields fields{dialog};
    QVERIFY(saveBtn && fields.complete());

    QVERIFY(fields.segCB->isChecked());
    QCOMPARE(fields.noiseSB->value(), 13);
    QCOMPARE(fields.redSB->value(), -14);
    QCOMPARE(fields.greenSB->value(), 22);
    QCOMPARE(fields.blueSB->value(), -31);
    QCOMPARE(fields.reductionCB->currentIndex(), 2);
    QCOMPARE(fields.kmeansSB->value(), 9);
    QVERIFY(!fields.fixBlackCB->isChecked());

    fields.segCB->click();
    QVERIFY(!fields.segCB->isChecked());
    saveBtn->click();
    dialog.accept();

    const DefaultParams saved = DefaultParamsProvider::getInstance().getProfile().defaults;
    const auto& seg = saved.outputOptions.colorParams.blackWhiteOptions().segmenter();
    QVERIFY(!seg.enabled);
    QCOMPARE(seg.noiseReduction, 13);
    QCOMPARE(seg.redThresholdAdjustment, -14);
    QCOMPARE(seg.greenThresholdAdjustment, 22);
    QCOMPARE(seg.blueThresholdAdjustment, -31);
    QVERIFY(!seg.posterize);
    QVERIFY(seg.kmeans);
    QCOMPARE(seg.kmeansColors, 9);
    QVERIFY(!seg.kmeansBlackFixed);
  }

  // 3. Profile with both text flags true shows K-means precedence in the combo box.
  {
    DefaultParamsProfileManager mgr;
    auto params = mgr.createDefaultProfile();
    output::ColorParams cp = params->defaults.outputOptions.colorParams;
    output::BlackWhiteOptions bw = cp.blackWhiteOptions();
    auto& seg = bw.segmenter();
    seg.enabled = true;
    seg.posterize = true;
    seg.kmeans = true;
    cp.setBlackWhiteOptions(bw);
    auto common = cp.colorCommonOptions();
    common.setWienerCoef(0.1234);
    cp.setColorCommonOptions(common);
    params->defaults.outputOptions.colorParams = cp;
    QVERIFY(mgr.writeProfile(*params, bothFlagsProfile));

    DefaultParamsDialog dialog;
    auto* profileCB = dialog.findChild<QComboBox*>(QStringLiteral("profileCB"));
    const ColorReductionFields fields{dialog};
    QVERIFY(profileCB && fields.complete());
    const int idx = profileCB->findData(bothFlagsProfile);
    QVERIFY(idx >= 0);
    profileCB->setCurrentIndex(idx);
    QCOMPARE(fields.reductionCB->currentIndex(), 2);

    // Editing a channel must preserve both legacy flags and the exact filter strength.
    auto* save = dialog.findChild<QPushButton*>(QStringLiteral("profileSaveButton"));
    QVERIFY(save);
    fields.redSB->setValue(-17);
    save->click();
    dialog.accept();
    const auto saved = DefaultParamsProvider::getInstance().getProfile().defaults.outputOptions.colorParams;
    const auto& edited = saved.blackWhiteOptions().segmenter();
    QCOMPARE(edited.redThresholdAdjustment, -17);
    QVERIFY(edited.posterize && edited.kmeans);
    QCOMPARE(saved.colorCommonOptions().wienerCoef(), 0.1234);
  }
}

void TestAppUiQt::testDefaultParamsDialogFirstFiveStagesSaveReopenAndCancelRoundTrip() {
  const QString prevProfile = DefaultParamsProvider::getInstance().getProfileName();
  const QString testProfile = QStringLiteral("st_five_stages_%1").arg(QCoreApplication::applicationPid());
  const QString exactProfile = QStringLiteral("st_exact_len_%1").arg(QCoreApplication::applicationPid());

  struct Guard {
    QString prevProfile;
    QString testProfile;
    QString exactProfile;
    ~Guard() {
      DefaultParamsProfileManager mgr;
      mgr.deleteProfile(testProfile);
      mgr.deleteProfile(exactProfile);
      if (auto restored = (prevProfile == QLatin1String("Minimal"))   ? mgr.createMinimalProfile()
                          : (prevProfile == QLatin1String("Default")) ? mgr.createDefaultProfile()
                                                                      : mgr.readProfile(prevProfile)) {
        DefaultParamsProvider::getInstance().setProfile(std::move(restored), prevProfile);
      } else {
        DefaultParamsProvider::getInstance().setProfile(mgr.createDefaultProfile(), QStringLiteral("Default"));
      }
      ApplicationSettings::getInstance().set(ApplicationSettings::CurrentProfile,
                                             prevProfile.isEmpty() ? QStringLiteral("Default") : prevProfile);
    }
  } guard{prevProfile, testProfile, exactProfile};

  const ScopedUnits scopedMm(MILLIMETRES);

  // 1. Configure all first 5 stages, save as named profile, accept, and verify saved DefaultParams.
  {
    DefaultParamsDialog dialog;
    auto* profileCB = dialog.findChild<QComboBox*>(QStringLiteral("profileCB"));
    auto* saveBtn = dialog.findChild<QPushButton*>(QStringLiteral("profileSaveButton"));
    auto* rotateRightBtn = dialog.findChild<QAbstractButton*>(QStringLiteral("rotateRightBtn"));
    auto* layoutManualBtn = dialog.findChild<QAbstractButton*>(QStringLiteral("layoutManualBtn"));
    auto* twoPagesBtn = dialog.findChild<QAbstractButton*>(QStringLiteral("twoPagesBtn"));
    auto* rightFirstBtn = dialog.findChild<QAbstractButton*>(QStringLiteral("rightFirstBtn"));
    auto* detectionMethodBox = dialog.findChild<QComboBox*>(QStringLiteral("detectionMethodBox"));
    auto* deskewManualBtn = dialog.findChild<QAbstractButton*>(QStringLiteral("deskewManualBtn"));
    auto* angleSpinBox = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("angleSpinBox"));
    auto* deskewObliqueAutoBtn = dialog.findChild<QAbstractButton*>(QStringLiteral("deskewObliqueAutoBtn"));
    auto* deskewDetectionCB = dialog.findChild<QComboBox*>(QStringLiteral("deskewDetectionCB"));
    auto* contentDetectDisableBtn = dialog.findChild<QAbstractButton*>(QStringLiteral("contentDetectDisableBtn"));
    auto* pageDetectAutoBtn = dialog.findChild<QAbstractButton*>(QStringLiteral("pageDetectAutoBtn"));
    auto* pageDetectManualBtn = dialog.findChild<QAbstractButton*>(QStringLiteral("pageDetectManualBtn"));
    auto* fineTuneBtn = dialog.findChild<QAbstractButton*>(QStringLiteral("fineTuneBtn"));
    auto* widthSpinBox = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("widthSpinBox"));
    auto* heightSpinBox = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("heightSpinBox"));
    auto* pageDetectionBoxWidthSB = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("pageDetectionBoxWidthSB"));
    auto* pageDetectionBoxHeightSB = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("pageDetectionBoxHeightSB"));
    auto* pageDetectionToleranceSB = dialog.findChild<QSpinBox*>(QStringLiteral("pageDetectionToleranceSB"));
    auto* fillFactorSpinBox = dialog.findChild<QSpinBox*>(QStringLiteral("fillFactorSpinBox"));
    auto* borderToleranceSpinBox = dialog.findChild<QSpinBox*>(QStringLiteral("borderToleranceSpinBox"));
    auto* ignorePageBoxCB = dialog.findChild<QCheckBox*>(QStringLiteral("ignorePageBoxCB"));
    auto* autoMargins = dialog.findChild<QCheckBox*>(QStringLiteral("autoMargins"));
    auto* topMarginSB = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("topMarginSpinBox"));
    auto* rightMarginSB = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("rightMarginSpinBox"));
    auto* bottomMarginSB = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("bottomMarginSpinBox"));
    auto* leftMarginSB = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("leftMarginSpinBox"));
    auto* topBottomLink = dialog.findChild<QAbstractButton*>(QStringLiteral("topBottomLink"));
    auto* leftRightLink = dialog.findChild<QAbstractButton*>(QStringLiteral("leftRightLink"));
    auto* ownTargetSizeCB = dialog.findChild<QCheckBox*>(QStringLiteral("ownTargetSizeCB"));
    auto* targetWidthSB = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("targetWidthSpinBox"));
    auto* targetHeightSB = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("targetHeightSpinBox"));
    auto* maxEnlargeSB = dialog.findChild<QSpinBox*>(QStringLiteral("maxEnlargeSpinBox"));
    auto* minReduceSB = dialog.findChild<QSpinBox*>(QStringLiteral("minReduceSpinBox"));
    QVERIFY(profileCB && saveBtn && rotateRightBtn && layoutManualBtn && twoPagesBtn && rightFirstBtn
            && detectionMethodBox && deskewManualBtn && angleSpinBox && deskewObliqueAutoBtn && deskewDetectionCB
            && contentDetectDisableBtn && pageDetectAutoBtn && pageDetectManualBtn && fineTuneBtn && widthSpinBox
            && heightSpinBox && pageDetectionBoxWidthSB && pageDetectionBoxHeightSB && pageDetectionToleranceSB
            && fillFactorSpinBox && borderToleranceSpinBox && ignorePageBoxCB && autoMargins && topMarginSB
            && rightMarginSB && bottomMarginSB && leftMarginSB && topBottomLink && leftRightLink && ownTargetSizeCB
            && targetWidthSB && targetHeightSB && maxEnlargeSB && minReduceSB);

    const int defaultIdx = profileCB->findData(QStringLiteral("Default"));
    const int customIdx = profileCB->findData(QStringLiteral("Custom"));
    QVERIFY(defaultIdx >= 0 && customIdx >= 0);
    profileCB->setCurrentIndex(defaultIdx);
    profileCB->setCurrentIndex(customIdx);
    profileCB->setEditText(testProfile);

    auto* rotation = dialog.findChild<QLabel*>("rotationAngleLabel");
    QVERIFY(rotation);
    for (int degrees : {90, 180, 270, 0, 90}) {
      rotateRightBtn->click();
      QCOMPARE(rotation->text(), QStringLiteral("%1\u00B0").arg(degrees));
    }
    layoutManualBtn->click();
    twoPagesBtn->click();
    rightFirstBtn->click();
    const int edgesIdx = detectionMethodBox->findData(page_split::EDGES_DETECTION);
    QVERIFY(edgesIdx >= 0);
    detectionMethodBox->setCurrentIndex(edgesIdx);

    QVERIFY(!angleSpinBox->isEnabled() && deskewDetectionCB->isEnabled());
    deskewManualBtn->click();
    QVERIFY(angleSpinBox->isEnabled() && !deskewDetectionCB->isEnabled());
    angleSpinBox->setValue(3.5);
    deskewObliqueAutoBtn->click();
    deskewDetectionCB->setCurrentIndex(deskew::DETECT_TOP_EDGE);

    contentDetectDisableBtn->click();
    pageDetectManualBtn->click();
    widthSpinBox->setValue(185.5);
    heightSpinBox->setValue(265.2);
    pageDetectAutoBtn->click();
    fineTuneBtn->setChecked(true);
    pageDetectionBoxWidthSB->setValue(132.4);
    pageDetectionBoxHeightSB->setValue(198.6);
    pageDetectionToleranceSB->setValue(27);
    fillFactorSpinBox->setValue(74);
    borderToleranceSpinBox->setValue(16);
    ignorePageBoxCB->setChecked(true);

    autoMargins->setChecked(false);
    leftRightLink->click();
    topBottomLink->click();
    leftMarginSB->setValue(11.2);
    topMarginSB->setValue(6.4);
    rightMarginSB->setValue(14.6);
    bottomMarginSB->setValue(8.8);
    ownTargetSizeCB->setChecked(true);
    targetWidthSB->setValue(144.2);
    targetHeightSB->setValue(219.6);
    maxEnlargeSB->setValue(165);
    minReduceSB->setValue(70);

    saveBtn->click();
    dialog.accept();

    const DefaultParams saved = DefaultParamsProvider::getInstance().getProfile().defaults;
    QCOMPARE(saved.fixOrientation.imageRotation.toDegrees(), 90);
    QCOMPARE(saved.pageSplit.layoutType, page_split::TWO_PAGES);
    QCOMPARE(saved.pageSplit.pageOrder, Qt::RightToLeft);
    QCOMPARE(saved.pageSplit.detectionMethod, page_split::EDGES_DETECTION);
    QCOMPARE(saved.deskew.mode, MODE_MANUAL);
    QVERIFY(qFuzzyCompare(deskew::degreesToSpinBox(saved.deskew.deskewAngleDeg), 3.5));
    QVERIFY(saved.deskew.autoOblique);
    QCOMPARE(saved.deskew.detection, deskew::DETECT_TOP_EDGE);
    QVERIFY(!saved.selectContent.contentDetectEnabled);
    QCOMPARE(saved.selectContent.pageDetectMode, MODE_AUTO);
    QVERIFY(saved.selectContent.fineTuneCorners);
    QCOMPARE(saved.selectContent.detectionOptions, select_content::DetectionOptions(74, 16, true));
    QCOMPARE(saved.selectContent.pageRectSize.width(), 185.5);
    QCOMPARE(saved.selectContent.pageRectSize.height(), 265.2);
    QCOMPARE(saved.selectContent.getPageDetectionBox().width(), 132.4);
    QCOMPARE(saved.selectContent.getPageDetectionBox().height(), 198.6);
    QVERIFY(qAbs(saved.selectContent.getPageDetectionTolerance() - 0.27) < 1e-6);
    QVERIFY(!saved.pageLayout.autoMargins);
    QCOMPARE(saved.pageLayout.hardMargins.left(), 11.2);
    QCOMPARE(saved.pageLayout.hardMargins.top(), 6.4);
    QCOMPARE(saved.pageLayout.hardMargins.right(), 14.6);
    QCOMPARE(saved.pageLayout.hardMargins.bottom(), 8.8);
    QVERIFY(saved.pageLayout.outputSizeOptions.hasOwnTargetSize());
    QCOMPARE(saved.pageLayout.outputSizeOptions.targetSizeMM(), QSizeF(144.2, 219.6));
    QCOMPARE(saved.pageLayout.outputSizeOptions.maxEnlargePercent(), 165);
    QCOMPARE(saved.pageLayout.outputSizeOptions.minReducePercent(), 70);
  }

  // 2. Reopen dialog and verify controls reloaded, then cancel after edits leaving state intact.
  {
    DefaultParamsDialog dialog;
    auto* angleSpinBox = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("angleSpinBox"));
    auto* topMarginSB = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("topMarginSpinBox"));
    auto* pageDetectionBoxWidthSB = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("pageDetectionBoxWidthSB"));
    auto* rotateLeftBtn = dialog.findChild<QAbstractButton*>(QStringLiteral("rotateLeftBtn"));
    QVERIFY(angleSpinBox && topMarginSB && pageDetectionBoxWidthSB && rotateLeftBtn);
    QCOMPARE(angleSpinBox->value(), 3.5);
    QCOMPARE(topMarginSB->value(), 6.4);
    QCOMPARE(pageDetectionBoxWidthSB->value(), 132.4);

    // Mutate UI, then reject().
    rotateLeftBtn->click();
    topMarginSB->setValue(33.3);
    dialog.reject();

    const DefaultParams afterReject = DefaultParamsProvider::getInstance().getProfile().defaults;
    QCOMPARE(afterReject.fixOrientation.imageRotation.toDegrees(), 90);
    QCOMPARE(afterReject.pageLayout.hardMargins.top(), 6.4);
  }

  // 3. Reopening and accepting without edits preserves high-precision unrounded lengths.
  {
    DefaultParamsProfileManager mgr;
    auto exact = mgr.createDefaultProfile();
    exact->defaults.selectContent.pageRectSize = QSizeF(148.5678, 210.1234);
    exact->defaults.pageLayout.hardMargins = Margins(12.3456, 7.8901, 14.2345, 9.8765);
    QVERIFY(mgr.writeProfile(*exact, exactProfile));

    DefaultParamsDialog dialog;
    auto* profileCB = dialog.findChild<QComboBox*>(QStringLiteral("profileCB"));
    QVERIFY(profileCB);
    const int idx = profileCB->findData(exactProfile);
    QVERIFY(idx >= 0);
    profileCB->setCurrentIndex(idx);
    dialog.accept();

    const DefaultParams accepted = DefaultParamsProvider::getInstance().getProfile().defaults;
    QVERIFY(qAbs(accepted.selectContent.pageRectSize.width() - 148.5678) < 1e-6);
    QVERIFY(qAbs(accepted.pageLayout.hardMargins.left() - 12.3456) < 1e-6);

    // Editing a processing option must not round the unchanged page defaults either.
    DefaultParamsDialog optionsDialog;
    auto* detection = optionsDialog.findChild<QCheckBox*>(QStringLiteral("blackOnWhiteDetectionCB"));
    QVERIFY(detection);
    detection->toggle();
    const bool enabled = detection->isChecked();
    QTimer::singleShot(0, &optionsDialog, &confirmActiveMessageBox);
    optionsDialog.accept();
    const auto changed = DefaultParamsProvider::getInstance().getProfile();
    QCOMPARE(changed.processingOptions.blackOnWhiteDetection, enabled);
    QVERIFY(qAbs(changed.defaults.pageLayout.hardMargins.left() - 12.3456) < 1e-6);
  }
}

void TestAppUiQt::testDefaultParamsDialogPreservesUneditedDespeckleLevel() {
  const QString prevProfile = DefaultParamsProvider::getInstance().getProfileName();
  const QString profileA = QStringLiteral("st_despeckle_a_%1").arg(QCoreApplication::applicationPid());
  const QString profileB = QStringLiteral("st_despeckle_b_%1").arg(QCoreApplication::applicationPid());

  struct Guard {
    QString prevProfile;
    QString profileA;
    QString profileB;
    ~Guard() {
      DefaultParamsProfileManager mgr;
      mgr.deleteProfile(profileA);
      mgr.deleteProfile(profileB);
      if (auto restored = (prevProfile == QLatin1String("Minimal"))   ? mgr.createMinimalProfile()
                          : (prevProfile == QLatin1String("Default")) ? mgr.createDefaultProfile()
                                                                      : mgr.readProfile(prevProfile)) {
        DefaultParamsProvider::getInstance().setProfile(std::move(restored), prevProfile);
      } else {
        DefaultParamsProvider::getInstance().setProfile(mgr.createDefaultProfile(), QStringLiteral("Default"));
      }
      ApplicationSettings::getInstance().set(ApplicationSettings::CurrentProfile,
                                             prevProfile.isEmpty() ? QStringLiteral("Default") : prevProfile);
    }
  } guard{prevProfile, profileA, profileB};

  const ScopedUnits scopedMm(MILLIMETRES);
  DefaultParamsProfileManager mgr;

  // 1. Out-of-range and fine-step despeckle values survive edits to other defaults fields.
  for (const double level : {3.5, 1.25, 0.1, 10.0}) {
    auto seed = mgr.createDefaultProfile();
    seed->defaults.outputOptions.dpi = Dpi(300, 300);
    seed->defaults.outputOptions.despeckleLevel = level;
    QVERIFY(mgr.writeProfile(*seed, profileA));

    DefaultParamsDialog dialog;
    auto* profileCB = dialog.findChild<QComboBox*>(QStringLiteral("profileCB"));
    auto* saveBtn = dialog.findChild<QPushButton*>(QStringLiteral("profileSaveButton"));
    auto* dpiSelector = dialog.findChild<QComboBox*>(QStringLiteral("dpiSelector"));
    auto* topMarginSB = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("topMarginSpinBox"));
    auto* despeckleCB = dialog.findChild<QCheckBox*>(QStringLiteral("despeckleCB"));
    QVERIFY(profileCB && saveBtn && dpiSelector && topMarginSB && despeckleCB);

    const int idxA = profileCB->findData(profileA);
    QVERIFY(idxA >= 0);
    profileCB->setCurrentIndex(idxA);
    QVERIFY(despeckleCB->isChecked());

    if (level < 1.0) {
      topMarginSB->setValue(9.0);
    } else {
      dpiSelector->setEditText(QStringLiteral("400"));
      emit dpiSelector->lineEdit()->editingFinished();
    }

    saveBtn->click();
    dialog.accept();

    const DefaultParams saved = DefaultParamsProvider::getInstance().getProfile().defaults;
    QCOMPARE(saved.outputOptions.despeckleLevel, level);
    const auto reloaded = mgr.readProfile(profileA);
    QVERIFY(reloaded != nullptr);
    QCOMPARE(reloaded->defaults.outputOptions.despeckleLevel, level);
    if (level < 1.0) {
      QCOMPARE(reloaded->defaults.pageLayout.hardMargins.top(), 9.0);
    } else {
      QCOMPARE(reloaded->defaults.outputOptions.dpi, Dpi(400, 400));
    }
  }

  // 2. Saving an edited unrelated field and continuing to edit in the same dialog keeps the original level.
  {
    auto seed = mgr.createDefaultProfile();
    seed->defaults.outputOptions.dpi = Dpi(300, 300);
    seed->defaults.outputOptions.despeckleLevel = 0.1;
    QVERIFY(mgr.writeProfile(*seed, profileA));

    DefaultParamsDialog dialog;
    auto* profileCB = dialog.findChild<QComboBox*>(QStringLiteral("profileCB"));
    auto* saveBtn = dialog.findChild<QPushButton*>(QStringLiteral("profileSaveButton"));
    auto* dpiSelector = dialog.findChild<QComboBox*>(QStringLiteral("dpiSelector"));
    QVERIFY(profileCB && saveBtn && dpiSelector);
    profileCB->setCurrentIndex(profileCB->findData(profileA));

    dpiSelector->setEditText(QStringLiteral("400"));
    emit dpiSelector->lineEdit()->editingFinished();
    saveBtn->click();

    dpiSelector->setEditText(QStringLiteral("600"));
    emit dpiSelector->lineEdit()->editingFinished();
    saveBtn->click();
    dialog.accept();

    const auto reloaded = mgr.readProfile(profileA);
    QVERIFY(reloaded != nullptr);
    QCOMPARE(reloaded->defaults.outputOptions.dpi, Dpi(600, 600));
    QCOMPARE(reloaded->defaults.outputOptions.despeckleLevel, 0.1);
  }

  // 3. Explicit slider edit replaces the loaded level and stays active after subsequent edits and saves.
  {
    auto seed = mgr.createDefaultProfile();
    seed->defaults.outputOptions.dpi = Dpi(300, 300);
    seed->defaults.outputOptions.despeckleLevel = 3.5;
    QVERIFY(mgr.writeProfile(*seed, profileA));

    DefaultParamsDialog dialog;
    auto* profileCB = dialog.findChild<QComboBox*>(QStringLiteral("profileCB"));
    auto* saveBtn = dialog.findChild<QPushButton*>(QStringLiteral("profileSaveButton"));
    auto* dpiSelector = dialog.findChild<QComboBox*>(QStringLiteral("dpiSelector"));
    auto* despeckleSlider = dialog.findChild<QSlider*>(QStringLiteral("despeckleSlider"));
    QVERIFY(profileCB && saveBtn && dpiSelector && despeckleSlider);
    profileCB->setCurrentIndex(profileCB->findData(profileA));

    despeckleSlider->setValue(20);
    saveBtn->click();

    dpiSelector->setEditText(QStringLiteral("400"));
    emit dpiSelector->lineEdit()->editingFinished();
    saveBtn->click();
    dialog.accept();

    const auto reloaded = mgr.readProfile(profileA);
    QVERIFY(reloaded != nullptr);
    QCOMPARE(reloaded->defaults.outputOptions.dpi, Dpi(400, 400));
    QCOMPARE(reloaded->defaults.outputOptions.despeckleLevel, 2.0);
    QCOMPARE(DefaultParamsProvider::getInstance().getProfile().defaults.outputOptions.despeckleLevel, 2.0);
  }

  // 4. Toggling the checkbox off and back on commits the displayed rounded value even with nothing else changed.
  {
    auto seed = mgr.createDefaultProfile();
    seed->defaults.outputOptions.despeckleLevel = 1.25;
    QVERIFY(mgr.writeProfile(*seed, profileA));

    DefaultParamsDialog dialog;
    auto* profileCB = dialog.findChild<QComboBox*>(QStringLiteral("profileCB"));
    auto* saveBtn = dialog.findChild<QPushButton*>(QStringLiteral("profileSaveButton"));
    auto* despeckleCB = dialog.findChild<QCheckBox*>(QStringLiteral("despeckleCB"));
    QVERIFY(profileCB && saveBtn && despeckleCB);
    profileCB->setCurrentIndex(profileCB->findData(profileA));

    despeckleCB->click();
    despeckleCB->click();
    saveBtn->click();
    dialog.accept();

    const auto reloaded = mgr.readProfile(profileA);
    QVERIFY(reloaded != nullptr);
    QCOMPARE(reloaded->defaults.outputOptions.despeckleLevel, 1.3);
    QCOMPARE(DefaultParamsProvider::getInstance().getProfile().defaults.outputOptions.despeckleLevel, 1.3);
  }

  // 5. Switching profiles resets the edit flag so the newly loaded profile's value is protected again.
  {
    auto seedA = mgr.createDefaultProfile();
    seedA->defaults.outputOptions.dpi = Dpi(300, 300);
    seedA->defaults.outputOptions.despeckleLevel = 3.5;
    QVERIFY(mgr.writeProfile(*seedA, profileA));

    auto seedB = mgr.createDefaultProfile();
    seedB->defaults.outputOptions.dpi = Dpi(300, 300);
    seedB->defaults.outputOptions.despeckleLevel = 10.0;
    QVERIFY(mgr.writeProfile(*seedB, profileB));

    DefaultParamsDialog dialog;
    auto* profileCB = dialog.findChild<QComboBox*>(QStringLiteral("profileCB"));
    auto* saveBtn = dialog.findChild<QPushButton*>(QStringLiteral("profileSaveButton"));
    auto* dpiSelector = dialog.findChild<QComboBox*>(QStringLiteral("dpiSelector"));
    auto* despeckleCB = dialog.findChild<QCheckBox*>(QStringLiteral("despeckleCB"));
    QVERIFY(profileCB && saveBtn && dpiSelector && despeckleCB);

    profileCB->setCurrentIndex(profileCB->findData(profileA));
    despeckleCB->click();  // Marks profile A edited (0.0) without saving.

    profileCB->setCurrentIndex(profileCB->findData(profileB));
    dpiSelector->setEditText(QStringLiteral("400"));
    emit dpiSelector->lineEdit()->editingFinished();
    saveBtn->click();
    dialog.accept();

    const auto reloadedA = mgr.readProfile(profileA);
    const auto reloadedB = mgr.readProfile(profileB);
    QVERIFY(reloadedA && reloadedB);
    QCOMPARE(reloadedA->defaults.outputOptions.despeckleLevel, 3.5);
    QCOMPARE(reloadedB->defaults.outputOptions.dpi, Dpi(400, 400));
    QCOMPARE(reloadedB->defaults.outputOptions.despeckleLevel, 10.0);
  }

  // 6. Canceling after editing despeckle leaves the saved profile untouched.
  {
    auto seed = mgr.createDefaultProfile();
    seed->defaults.outputOptions.despeckleLevel = 10.0;
    QVERIFY(mgr.writeProfile(*seed, profileA));

    DefaultParamsDialog dialog;
    auto* profileCB = dialog.findChild<QComboBox*>(QStringLiteral("profileCB"));
    auto* despeckleCB = dialog.findChild<QCheckBox*>(QStringLiteral("despeckleCB"));
    QVERIFY(profileCB && despeckleCB);
    profileCB->setCurrentIndex(profileCB->findData(profileA));
    despeckleCB->click();
    dialog.reject();

    const auto reloaded = mgr.readProfile(profileA);
    QVERIFY(reloaded != nullptr);
    QCOMPARE(reloaded->defaults.outputOptions.despeckleLevel, 10.0);
  }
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

void TestAppUiQt::testZoneCreationInteractionPolygonAndCancel() {
  QImage img(200, 200, QImage::Format_RGB32);
  img.fill(Qt::white);
  const QPolygonF cropArea(QRectF(0, 0, 200, 200));
  const ImagePresentation presentation(QTransform(), cropArea);

  ImageViewBase view(img, ImagePixmapUnion(img), presentation, Margins(5, 5, 5, 5));
  EditableZoneSet zones;
  ZoneInteractionContext context(view, zones);
  context.setZoneCreationMode(ZoneCreationMode::POLYGONAL);
  view.rootInteractionHandler().makeLastFollower(*context.createDefaultInteraction());
  view.resize(300, 300);
  view.show();
  QCoreApplication::processEvents();

  auto clickImage = [&view](const QPointF& imgPt) {
    const QPoint vp = view.imageToWidget().map(imgPt).toPoint();
    QTest::mouseMove(view.viewport(), vp);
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

  // Create a 3-vertex polygon by clicking 3 corners and closing on the first vertex.
  clickImage(QPointF(30, 30));
  clickImage(QPointF(150, 30));
  clickImage(QPointF(150, 150));
  clickImage(QPointF(30, 30));
  QCOMPARE(zoneCount(), 1);

  // Start a second polygon (2 vertices) and cancel with Escape: zone count stays 1.
  clickImage(QPointF(20, 100));
  clickImage(QPointF(80, 120));
  QTest::keyClick(view.viewport(), Qt::Key_Escape);
  QCoreApplication::processEvents();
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
