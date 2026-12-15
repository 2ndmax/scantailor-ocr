// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "tst_fix_orientation_qt.h"

#include <ApplicationSettings.h>
#include <FilterData.h>
#include <FilterOptionsWidget.h>
#include <FilterResult.h>
#include <FilterUiFactory.h>
#include <FilterUiInterface.h>
#include <ImageViewBase.h>
#include <IncompleteThumbnail.h>
#include <MainWindow.h>
#include <NullTaskStatus.h>
#include <OutputFileNameGenerator.h>
#include <PageInfo.h>
#include <PageSelectionAccessor.h>
#include <PageSequence.h>
#include <ProjectPages.h>
#include <ProjectProfile.h>
#include <ProjectReader.h>
#include <StageListView.h>
#include <StageSequence.h>
#include <ThumbnailBase.h>
#include <ThumbnailDataBase.h>
#include <UnitsProvider.h>
#include <filters/fix_orientation/Filter.h>
#include <filters/fix_orientation/Settings.h>
#include <filters/fix_orientation/Task.h>
#include <filters/fix_orientation/ui/ApplyDialog.h>
#include <filters/fix_orientation/ui/ImageView.h>
#include <filters/fix_orientation/ui/OptionsWidget.h>
#include <filters/fix_orientation/ui/OrientationDetectionDialog.h>
#include <filters/page_layout/Filter.h>
#include <filters/page_layout/Params.h>
#include <filters/page_layout/Settings.h>
#include <filters/page_split/Filter.h>
#include <filters/page_split/LayoutType.h>
#include <filters/page_split/Settings.h>
#include <filters/select_content/ui/ImageView.h>

#include <QAbstractButton>
#include <QAction>
#include <QCheckBox>
#include <QCoreApplication>
#include <QDir>
#include <QDomDocument>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QImage>
#include <QPushButton>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QtTest/QtTest>
#include <memory>
#include <typeinfo>
#include <vector>

#include "filter_ui_checks.h"
#include "length_field_checks.h"
#include "test_project.h"
#include "tst_project_xml.h"

using namespace fix_orientation;
using filter_ui_checks::RecordingUi;

namespace {
PageInfo pageInfo(const ImageId& imageId, const QSize& size, const Dpi& dpi = Dpi(300, 300)) {
  return PageInfo(PageId(imageId), ImageMetadata(size, dpi), 1, false, false);
}

OrthogonalRotation quarterTurns(const int count) {
  OrthogonalRotation rotation;
  for (int i = 0; i < count; ++i) {
    rotation.nextClockwiseDirection();
  }
  return rotation;
}

QDoubleSpinBox* spinBox(const QWidget& widget, const char* name) {
  return widget.findChild<QDoubleSpinBox*>(name);
}
}  // namespace

void TestFixOrientationQt::testZeroRotationIsSaved() {
  // An image without a saved rotation gets the default rotation when loaded, so a rotation of 0
  // must be saved too.
  const auto makeFixOrientationEl = [](QDomDocument& doc, const QString& imageId) {
    QDomElement fixOrientationEl = doc.createElement("fix-orientation");
    QDomElement imageEl = doc.createElement("image");
    imageEl.setAttribute("id", imageId);
    imageEl.appendChild(OrthogonalRotation().toXml(doc, "rotation"));
    fixOrientationEl.appendChild(imageEl);
    return fixOrientationEl;
  };
  const auto makeFilter = [](const ProjectReader&) { return std::make_shared<Filter>(); };

  const QDomElement rotationEl = ProjectXml::saveAndReload("fix-orientation", makeFixOrientationEl, makeFilter)
                                     .firstChildElement("image")
                                     .firstChildElement("rotation");
  QVERIFY(!rotationEl.isNull());
  QCOMPARE(OrthogonalRotation(rotationEl).toDegrees(), 0);
}

void TestFixOrientationQt::testTrimFieldsFollowRotation() {
  const ScopedUnits pixelUnits(PIXELS);
  // The trim fields refer to the view; the trim is saved for the source image.
  auto settings = std::make_shared<Settings>();
  const ImageId image("page.png");
  ImageTrim trim;
  trim.enabled = true;
  trim.left = 10;
  settings->setTrim(image, trim);

  OptionsWidget widget(settings, PageSelectionAccessor(nullptr));
  // A quarter turn clockwise shows the left edge at the top.
  widget.preUpdateUI(pageInfo(image, QSize(400, 300)), quarterTurns(1));
  QDoubleSpinBox* const top = spinBox(widget, "trimTopSpin");
  QDoubleSpinBox* const left = spinBox(widget, "trimLeftSpin");
  QDoubleSpinBox* const right = spinBox(widget, "trimRightSpin");
  QVERIFY(top != nullptr);
  QVERIFY(left != nullptr);
  QVERIFY(right != nullptr);
  QCOMPARE(top->value(), 10);
  QCOMPARE(left->value(), 0);

  // ... and the top edge at the right.
  right->setValue(20);
  const ImageTrim saved(settings->getTrim(image));
  QCOMPARE(saved.left, 10);
  QCOMPARE(saved.top, 20);
  QCOMPARE(saved.right, 0);
  QCOMPARE(saved.bottom, 0);
}

void TestFixOrientationQt::testTrimFieldsKeepValuesOnPageSwitch() {
  const ScopedUnits pixelUnits(PIXELS);
  // The maximum of a field depends on the opposite field. Those of the previous page must not cut
  // the values of the next one.
  auto settings = std::make_shared<Settings>();
  const ImageId first("first.png");
  const ImageId second("second.png");
  ImageTrim firstTrim;
  firstTrim.enabled = true;
  firstTrim.left = 3000;
  settings->setTrim(first, firstTrim);
  ImageTrim secondTrim;
  secondTrim.enabled = true;
  secondTrim.right = 1500;
  settings->setTrim(second, secondTrim);

  OptionsWidget widget(settings, PageSelectionAccessor(nullptr));
  widget.preUpdateUI(pageInfo(first, QSize(4000, 3000)), OrthogonalRotation());
  widget.preUpdateUI(pageInfo(second, QSize(4000, 3000)), OrthogonalRotation());
  QDoubleSpinBox* const right = spinBox(widget, "trimRightSpin");
  QDoubleSpinBox* const top = spinBox(widget, "trimTopSpin");
  QVERIFY(right != nullptr);
  QVERIFY(top != nullptr);
  QCOMPARE(right->value(), 1500);

  top->setValue(5);
  QCOMPARE(settings->getTrim(second).right, 1500);
  QCOMPARE(settings->getTrim(second).top, 5);
}

void TestFixOrientationQt::testTrimFieldsShowWhatIsComputed() {
  const ScopedUnits pixelUnits(PIXELS);
  // A trim that does not fit the image, e.g. after the image was replaced by a smaller one: the fields
  // show the values that are used (ImageTrim::toInnerRect() redistributes them), not cut ones.
  auto settings = std::make_shared<Settings>();
  const ImageId image("small.png");
  ImageTrim trim;
  trim.enabled = true;
  trim.left = 3000;
  trim.right = 3000;
  settings->setTrim(image, trim);

  OptionsWidget widget(settings, PageSelectionAccessor(nullptr));
  widget.preUpdateUI(pageInfo(image, QSize(400, 300)), OrthogonalRotation());
  QDoubleSpinBox* const left = spinBox(widget, "trimLeftSpin");
  QDoubleSpinBox* const right = spinBox(widget, "trimRightSpin");
  QVERIFY(left != nullptr);
  QVERIFY(right != nullptr);
  const QRect inner = trim.toInnerRect(QSize(400, 300));
  QCOMPARE(left->value(), inner.left());
  QCOMPARE(right->value(), 400 - inner.left() - inner.width());
  QCOMPARE(left->value() + right->value() + inner.width(), 400);
}

void TestFixOrientationQt::testViewFollowsChangesDuringLoading() {
  const ScopedUnits pixelUnits(PIXELS);
  // Rotating a page while it is processed must not be undone when it is shown, and the view must
  // show the rotation and the trim.
  StageSequence stages(std::make_shared<ProjectPages>());
  auto filter = stages.fixOrientationFilter();
  const ImageId image("page.png");
  const PageInfo info(pageInfo(image, QSize(400, 300)));
  RecordingUi ui;
  auto filterUi = createFilterUi(filter, PageSelectionAccessor(nullptr));
  filterUi->preUpdateUI(&ui, info);

  QImage pixels(400, 300, QImage::Format_RGB32);
  pixels.fill(Qt::white);
  FilterData data(pixels);
  const FilterResultPtr result = fix_orientation::process(NullTaskStatus(), data, info.id(), filter->settings(),
                                                          filter->imageSettings(), filter, StepMode::INTERACTIVE_END);

  auto* widget = dynamic_cast<OptionsWidget*>(ui.optionsWidget);
  QVERIFY(widget != nullptr);
  auto* const rotateRight = widget->findChild<QAbstractButton*>("rotateRightBtn");
  auto* const trimEnabled = widget->findChild<QCheckBox*>("trimEnabledCheck");
  QDoubleSpinBox* const top = spinBox(*widget, "trimTopSpin");
  QVERIFY(rotateRight != nullptr);
  QVERIFY(trimEnabled != nullptr);
  QVERIFY(top != nullptr);
  rotateRight->click();
  result->updateUI(&ui);
  filterUi->showResult(*result, &ui);

  const OutputFileNameGenerator noOutDir;
  const std::unique_ptr<ThumbnailDataBase> thumbAfterRot
      = stages.cachedThumbnail(info, StageSequence::fixOrientationFilterIdx(), noOutDir);
  QVERIFY(thumbAfterRot != nullptr);
  QCOMPARE(thumbAfterRot->xform().preRotation().toDegrees(), 90);

  const auto* view = dynamic_cast<ImageViewBase*>(ui.imageWidget.get());
  QVERIFY(view != nullptr);
  QCOMPARE(view->virtualDisplayRect().size(), QSizeF(300, 400));

  trimEnabled->setChecked(true);
  top->setValue(10);
  QCOMPARE(view->virtualDisplayRect().size(), QSizeF(300, 390));

  const std::unique_ptr<ThumbnailDataBase> thumbAfterTrim
      = stages.cachedThumbnail(info, StageSequence::fixOrientationFilterIdx(), noOutDir);
  QVERIFY(thumbAfterTrim != nullptr);
  QCOMPARE(thumbAfterTrim->xform().preRotation().toDegrees(), 90);
  QCOMPARE(thumbAfterTrim->xform().resultingRect().size(), QSizeF(300, 390));
}

void TestFixOrientationQt::testTrimFieldsShowTheUnits() {
  // The trim fields show the unit of the program settings, converted with the resolution of the
  // image; the trim is still saved in pixels.
  const ScopedUnits millimeters(MILLIMETRES);
  auto settings = std::make_shared<Settings>();
  const ImageId image("page.png");
  ImageTrim trim;
  trim.enabled = true;
  trim.left = 300;
  settings->setTrim(image, trim);

  OptionsWidget widget(settings, PageSelectionAccessor(nullptr));
  widget.preUpdateUI(pageInfo(image, QSize(4000, 3000)), OrthogonalRotation());
  QDoubleSpinBox* const left = spinBox(widget, "trimLeftSpin");
  QDoubleSpinBox* const right = spinBox(widget, "trimRightSpin");
  QVERIFY(left != nullptr);
  QVERIFY(right != nullptr);
  QVERIFY(left->suffix().endsWith("mm"));
  QCOMPARE(left->value(), 25.4);  // 300 px at 300 dpi

  right->setValue(50.8);
  QCOMPARE(settings->getTrim(image).right, 600);
  QCOMPARE(settings->getTrim(image).left, 300);
}

void TestFixOrientationQt::testTrimFieldsSetDecimalsStepAndUnit() {
  const struct {
    Units units;
    int decimals;
    double step;
  } formats[] = {{PIXELS, 0, 1.0}, {MILLIMETRES, 1, 1.0}, {CENTIMETRES, 2, 0.01}, {INCHES, 2, 0.01}};
  auto settings = std::make_shared<Settings>();
  OptionsWidget widget(settings, PageSelectionAccessor(nullptr));
  widget.preUpdateUI(pageInfo(ImageId("page.png"), QSize(400, 300)), quarterTurns(0));
  for (const auto& format : formats) {
    const ScopedUnits scopedUnits(format.units);
    for (const char* name : {"trimTopSpin", "trimBottomSpin", "trimLeftSpin", "trimRightSpin"}) {
      QVERIFY2(lengthFieldShows(spinBox(widget, name), format.units, format.decimals, format.step), name);
    }
  }
}

void TestFixOrientationQt::testTrimFieldsKeepTheOtherEdges() {
  // A field shows a rounded value: 30 px at 600 dpi are 1.27 mm, shown as 1.3 mm. Changing another
  // field must not convert that rounded value back (it would give 31 px).
  const ScopedUnits millimeters(MILLIMETRES);
  auto settings = std::make_shared<Settings>();
  const ImageId image("page.png");
  ImageTrim trim;
  trim.enabled = true;
  trim.left = 30;
  settings->setTrim(image, trim);

  OptionsWidget widget(settings, PageSelectionAccessor(nullptr));
  widget.preUpdateUI(pageInfo(image, QSize(4000, 3000), Dpi(600, 600)), OrthogonalRotation());
  QDoubleSpinBox* const top = spinBox(widget, "trimTopSpin");
  QVERIFY(top != nullptr);
  top->setValue(10.0);
  QCOMPARE(settings->getTrim(image).left, 30);
  QCOMPARE(settings->getTrim(image).top, 236);  // 10 mm at 600 dpi are 236.2 px
}

void TestFixOrientationQt::testTrimFieldsFollowAUnitChange() {
  const ScopedUnits pixelUnits(PIXELS);
  auto settings = std::make_shared<Settings>();
  const ImageId image("page.png");
  ImageTrim trim;
  trim.enabled = true;
  trim.top = 600;
  settings->setTrim(image, trim);

  OptionsWidget widget(settings, PageSelectionAccessor(nullptr));
  widget.preUpdateUI(pageInfo(image, QSize(4000, 3000)), OrthogonalRotation());
  QDoubleSpinBox* const top = spinBox(widget, "trimTopSpin");
  QVERIFY(top != nullptr);
  QCOMPARE(top->value(), 600.0);

  UnitsProvider::getInstance().setUnits(INCHES);
  QCOMPARE(top->value(), 2.0);
  QCOMPARE(settings->getTrim(image).top, 600);
}

void TestFixOrientationQt::testTrimFieldsShowPixelsWithoutResolution() {
  // Without a resolution there is nothing to convert with.
  const ScopedUnits millimeters(MILLIMETRES);
  auto settings = std::make_shared<Settings>();
  const ImageId image("page.png");
  ImageTrim trim;
  trim.enabled = true;
  trim.left = 40;
  settings->setTrim(image, trim);

  OptionsWidget widget(settings, PageSelectionAccessor(nullptr));
  widget.preUpdateUI(pageInfo(image, QSize(400, 300), Dpi()), OrthogonalRotation());
  QDoubleSpinBox* const left = spinBox(widget, "trimLeftSpin");
  QVERIFY(left != nullptr);
  QVERIFY(left->suffix().endsWith("px"));
  QCOMPARE(left->value(), 40.0);
}

void TestFixOrientationQt::testApplyDialogNeedsAnOption() {
  filter_ui_checks::checkApplyDialogNeedsAnOption<ApplyDialog>("applyRotationCheckBox", "applyTrimCheckBox");
}

void TestFixOrientationQt::testShowsPanelAndConnectedView() {
  // Showing a page puts the step's options panel and its image view on screen, connected to each
  // other, and updates the page's thumbnail.
  filter_ui_checks::OnePageProject one;
  QVERIFY(one.isValid());
  const PageInfo page = one.page(IMAGE_VIEW);
  const int filterIdx = one.project.stages->fixOrientationFilterIdx();
  RecordingUi ui;
  const FilterResultPtr result = filter_ui_checks::showPage(one, page, filterIdx, ui);
  QVERIFY(result);
  QVERIFY(result->filter() == one.project.stages->filterAt(filterIdx));

  auto* const panel = dynamic_cast<OptionsWidget*>(ui.optionsWidget);
  QVERIFY(panel != nullptr);
  QCOMPARE(ui.optionsWidgetOwnership, FilterUiInterface::KEEP_OWNERSHIP);
  auto* const view = dynamic_cast<ImageView*>(ui.imageWidget.get());
  QVERIFY(view != nullptr);
  QCOMPARE(ui.invalidatedThumbnails.size(), size_t(1));
  QCOMPARE(ui.invalidatedThumbnails[0].imageId(), page.imageId());

  // disconnect() only succeeds for a connection that exists.
  QVERIFY(QObject::disconnect(panel, &OptionsWidget::rotationOrTrimChanged, view, &ImageView::setRotationAndTrim));
}

void TestFixOrientationQt::testThumbnailOfPage() {
  // The step has no parameters to wait for: its thumbnail is the plain page.
  filter_ui_checks::OnePageProject one;
  QVERIFY(one.isValid());
  const std::unique_ptr<QGraphicsItem> thumbnail
      = filter_ui_checks::thumbnailFor(one, one.page(IMAGE_VIEW), one.project.stages->fixOrientationFilterIdx());
  QVERIFY(thumbnail != nullptr);
  const QGraphicsItem& thumbnailItem = *thumbnail;
  QVERIFY(typeid(thumbnailItem) == typeid(ThumbnailBase));
}

void TestFixOrientationQt::testOrientationDetectionButtonRequestsDetection() {
  // The button opens the dialog, and the panel passes its choice on to the main window: the pages
  // and whether the book rule is on. The panel is where the choice could get lost.
  // The dialog asks the page selection for its choices, which the project of filter_ui_checks
  // leaves out, so the panel gets one of its own.
  filter_ui_checks::OnePageProject one;
  QVERIFY(one.isValid());
  const PageInfo page = one.page(IMAGE_VIEW);
  OptionsWidget widget(std::make_shared<Settings>(),
                       PageSelectionAccessor(std::make_shared<filter_ui_checks::EmptyPageSelectionProvider>()));
  widget.preUpdateUI(page, OrthogonalRotation());
  OptionsWidget* const panel = &widget;

  std::vector<std::pair<std::set<PageId>, bool>> requests;
  QObject::connect(
      panel, &FilterOptionsWidget::orientationDetectionRequested, panel,
      [&requests](const std::set<PageId>& pages, const bool bookRule) { requests.emplace_back(pages, bookRule); });

  auto* const button = panel->findChild<QPushButton*>("orientationDetectionBtn");
  QVERIFY(button != nullptr);
  button->click();
  auto* const dialog = panel->findChild<OrientationDetectionDialog*>();
  QVERIFY(dialog != nullptr);
  auto* const bookRule = dialog->findChild<QCheckBox*>("bookRuleCheckBox");
  auto* const buttonBox = dialog->findChild<QDialogButtonBox*>("buttonBox");
  QVERIFY(bookRule != nullptr);
  QVERIFY(buttonBox != nullptr);
  bookRule->setChecked(true);
  buttonBox->button(QDialogButtonBox::Ok)->click();

  QCOMPARE(requests.size(), size_t(1));
  QVERIFY(requests[0].first == std::set<PageId>{page.id()});
  QCOMPARE(requests[0].second, true);
}

void TestFixOrientationQt::testOrientationDetectionDialogHasBookRuleOptionOff() {
  const PageSelectionAccessor accessor(std::make_shared<filter_ui_checks::EmptyPageSelectionProvider>());
  OrientationDetectionDialog dialog(nullptr, PageId(ImageId("page.png")), accessor);
  auto* const bookRule = dialog.findChild<QCheckBox*>("bookRuleCheckBox");
  QVERIFY(bookRule != nullptr);
  QVERIFY(!bookRule->isChecked());
}

void TestFixOrientationQt::testOrientationDetectionDialogDeliversBookRuleInSignal() {
  const PageSelectionAccessor accessor(std::make_shared<filter_ui_checks::EmptyPageSelectionProvider>());
  OrientationDetectionDialog dialog(nullptr, PageId(ImageId("page.png")), accessor);
  auto* const bookRule = dialog.findChild<QCheckBox*>("bookRuleCheckBox");
  QVERIFY(bookRule != nullptr);
  bookRule->setChecked(true);

  // "This page only" is the preset scope; it has to give the current page, as the detection has not
  // run on it yet.
  std::vector<std::pair<std::set<PageId>, bool>> accepted;
  QObject::connect(
      &dialog, &OrientationDetectionDialog::detectionRequested,
      [&accepted](const std::set<PageId>& pages, const bool bookRule) { accepted.emplace_back(pages, bookRule); });
  auto* const buttonBox = dialog.findChild<QDialogButtonBox*>("buttonBox");
  QVERIFY(buttonBox != nullptr);
  buttonBox->button(QDialogButtonBox::Ok)->click();

  QCOMPARE(accepted.size(), size_t(1));
  QVERIFY(accepted[0].first == std::set<PageId>{PageId(ImageId("page.png"))});
  QCOMPARE(accepted[0].second, true);
}

void TestFixOrientationQt::testOrientationDetectionDialogHidesBeforeSignal() {
  const PageSelectionAccessor accessor(std::make_shared<filter_ui_checks::EmptyPageSelectionProvider>());
  OrientationDetectionDialog dialog(nullptr, PageId(ImageId("page.png")), accessor);
  dialog.show();
  QVERIFY(dialog.isVisible());

  bool visibleDuringSignal = true;
  QObject::connect(&dialog, &OrientationDetectionDialog::detectionRequested,
                   [&](const std::set<PageId>&, bool) { visibleDuringSignal = dialog.isVisible(); });
  auto* const buttonBox = dialog.findChild<QDialogButtonBox*>("buttonBox");
  QVERIFY(buttonBox != nullptr);
  buttonBox->button(QDialogButtonBox::Ok)->click();

  QVERIFY(!visibleDuringSignal);
  QCOMPARE(dialog.result(), static_cast<int>(QDialog::Accepted));

  // Verify WA_DeleteOnClose path through OptionsWidget does not crash when events process during emission.
  filter_ui_checks::OnePageProject one;
  QVERIFY(one.isValid());
  const PageInfo page = one.page(IMAGE_VIEW);
  OptionsWidget widget(std::make_shared<Settings>(),
                       PageSelectionAccessor(std::make_shared<filter_ui_checks::EmptyPageSelectionProvider>()));
  widget.preUpdateUI(page, OrthogonalRotation());

  bool panelDialogHidden = false;
  QObject::connect(&widget, &FilterOptionsWidget::orientationDetectionRequested, &widget,
                   [&](const std::set<PageId>&, bool) {
                     auto* const dlg = widget.findChild<OrientationDetectionDialog*>();
                     panelDialogHidden = dlg && !dlg->isVisible();
                     QCoreApplication::processEvents();
                   });
  auto* const detBtn = widget.findChild<QPushButton*>("orientationDetectionBtn");
  QVERIFY(detBtn != nullptr);
  detBtn->click();
  auto* const dlg = widget.findChild<OrientationDetectionDialog*>();
  QVERIFY(dlg != nullptr);
  auto* const box = dlg->findChild<QDialogButtonBox*>("buttonBox");
  QVERIFY(box != nullptr);
  box->button(QDialogButtonBox::Ok)->click();
  QVERIFY(panelDialogHidden);
}

void TestFixOrientationQt::testMainWindowStageSwitchPropagatesOrientations() {
  QTemporaryDir tmp;
  QVERIFY(tmp.isValid());

  const auto createSpreadProject = [&](const QString& subDirName, bool manualUncut) -> QString {
    QDir root(tmp.filePath(subDirName));
    QDir inDir(root.filePath(QStringLiteral("in")));
    QDir outDir(root.filePath(QStringLiteral("out")));
    if (!inDir.mkpath(QStringLiteral(".")) || !outDir.mkpath(QStringLiteral("."))) {
      return {};
    }
    const ImageFileInfo spread
        = test_pages::saveScan(test_pages::twoPageSpread(), inDir.filePath(QStringLiteral("spread.png")));
    if (spread.imageInfo().empty()) {
      return {};
    }
    const ProjectProfile defaults;
    test_pages::TestProject proj({spread}, outDir.absolutePath(), defaults);
    if (manualUncut) {
      const ImageId imgId(spread.fileInfo().absoluteFilePath());
      page_split::Settings::UpdateAction act;
      act.setLayoutType(page_split::SINGLE_PAGE_UNCUT);
      proj.stages->pageSplitFilter()->settings()->updatePage(imgId, act);
      proj.pages->setLayoutTypeFor(imgId, ProjectPages::ONE_PAGE_LAYOUT);
    }
    const QString path = root.filePath(QStringLiteral("project.ScanTailor"));
    return proj.write(path) ? path : QString();
  };

  struct SettingsGuard {
    ApplicationSettings& s = ApplicationSettings::getInstance();
    bool gl = s.get(ApplicationSettings::OpenGlEnabled);
    bool autoSave = s.get(ApplicationSettings::AutoSaveProject);
    ~SettingsGuard() {
      s.set(ApplicationSettings::OpenGlEnabled, gl);
      s.set(ApplicationSettings::AutoSaveProject, autoSave);
    }
  } guard;
  ApplicationSettings::getInstance().set(ApplicationSettings::OpenGlEnabled, false);
  ApplicationSettings::getInstance().set(ApplicationSettings::AutoSaveProject, false);

  const QString autoProjPath = createSpreadProject(QStringLiteral("auto_proj"), false);
  const QString manualProjPath = createSpreadProject(QStringLiteral("manual_proj"), true);
  QVERIFY(!autoProjPath.isEmpty());
  QVERIFY(!manualProjPath.isEmpty());

  MainWindow mw;
  auto* filterList = mw.findChild<StageListView*>(QStringLiteral("filterList"));
  auto* thumbView = mw.findChild<QGraphicsView*>(QStringLiteral("thumbView"));
  QVERIFY(filterList != nullptr);
  QVERIFY(thumbView != nullptr);

  // Unloaded project: stage switching must not crash.
  filterList->selectRow(StageSequence::pageSplitFilterIdx());
  QCoreApplication::processEvents();
  filterList->selectRow(StageSequence::fixOrientationFilterIdx());
  QCoreApplication::processEvents();

  // Open auto-split landscape spread project (Fix Orientation shows IMAGE_VIEW: 1 image).
  mw.openProject(autoProjPath);
  QVERIFY(QTest::qWaitFor(
      [&]() {
        return mw.allPages().numPages() == 1
               && mw.findChild<QAbstractButton*>(QStringLiteral("rotateRightBtn")) != nullptr;
      },
      10000));

  // Verify initial landscape state at 0° produces 2 logical pages in PAGE_VIEW (Deskew).
  filterList->selectRow(StageSequence::deskewFilterIdx());
  QVERIFY(
      QTest::qWaitFor([&]() { return filterList->currentIndex().row() == StageSequence::deskewFilterIdx(); }, 5000));
  QCoreApplication::processEvents();
  QCOMPARE(mw.allPages().numPages(), 2);
  QCOMPARE(mw.allPages().pageAt(0).id().subPage(), PageId::LEFT_PAGE);
  QCOMPARE(mw.allPages().pageAt(1).id().subPage(), PageId::RIGHT_PAGE);

  // Return to Fix Orientation, rotate 90° (portrait), jump directly to Deskew (skipping Split Pages).
  filterList->selectRow(StageSequence::fixOrientationFilterIdx());
  QVERIFY(QTest::qWaitFor(
      [&]() {
        return filterList->currentIndex().row() == StageSequence::fixOrientationFilterIdx()
               && mw.findChild<QAbstractButton*>(QStringLiteral("rotateRightBtn")) != nullptr;
      },
      5000));
  auto* rotateRight = mw.findChild<QAbstractButton*>(QStringLiteral("rotateRightBtn"));
  QVERIFY(rotateRight != nullptr);
  rotateRight->click();
  QCoreApplication::processEvents();

  filterList->selectRow(StageSequence::deskewFilterIdx());
  QVERIFY(
      QTest::qWaitFor([&]() { return filterList->currentIndex().row() == StageSequence::deskewFilterIdx(); }, 5000));
  QCoreApplication::processEvents();

  const PageSequence afterCollapse = mw.allPages();
  QCOMPARE(afterCollapse.numPages(), 1);
  QCOMPARE(afterCollapse.pageAt(0).id().subPage(), PageId::SINGLE_PAGE);
  QVERIFY(thumbView->scene() != nullptr && !thumbView->scene()->items().isEmpty());

  // Return to Fix Orientation, rotate another 90° (180° = landscape again), switch to Split Pages then Deskew.
  filterList->selectRow(StageSequence::fixOrientationFilterIdx());
  QVERIFY(QTest::qWaitFor(
      [&]() {
        return filterList->currentIndex().row() == StageSequence::fixOrientationFilterIdx()
               && mw.findChild<QAbstractButton*>(QStringLiteral("rotateRightBtn")) != nullptr;
      },
      5000));
  rotateRight = mw.findChild<QAbstractButton*>(QStringLiteral("rotateRightBtn"));
  QVERIFY(rotateRight != nullptr);
  rotateRight->click();
  QCoreApplication::processEvents();

  filterList->selectRow(StageSequence::pageSplitFilterIdx());
  QVERIFY(
      QTest::qWaitFor([&]() { return filterList->currentIndex().row() == StageSequence::pageSplitFilterIdx(); }, 5000));
  QCoreApplication::processEvents();
  filterList->selectRow(StageSequence::deskewFilterIdx());
  QVERIFY(
      QTest::qWaitFor([&]() { return filterList->currentIndex().row() == StageSequence::deskewFilterIdx(); }, 5000));
  QCoreApplication::processEvents();

  const PageSequence afterExpand = mw.allPages();
  QCOMPARE(afterExpand.numPages(), 2);
  QCOMPARE(afterExpand.pageAt(0).id().subPage(), PageId::LEFT_PAGE);
  QCOMPARE(afterExpand.pageAt(1).id().subPage(), PageId::RIGHT_PAGE);

  // Switch to another project whose manual SINGLE_PAGE_UNCUT layout must stay untouched across rotations.
  mw.openProject(manualProjPath);
  QVERIFY(QTest::qWaitFor(
      [&]() {
        return mw.allPages().numPages() == 1
               && mw.findChild<QAbstractButton*>(QStringLiteral("rotateRightBtn")) != nullptr;
      },
      10000));
  rotateRight = mw.findChild<QAbstractButton*>(QStringLiteral("rotateRightBtn"));
  QVERIFY(rotateRight != nullptr);
  rotateRight->click();
  QCoreApplication::processEvents();

  filterList->selectRow(StageSequence::deskewFilterIdx());
  QCoreApplication::processEvents();
  QCOMPARE(mw.allPages().numPages(), 1);
  QCOMPARE(mw.allPages().pageAt(0).id().subPage(), PageId::SINGLE_PAGE);

  // Rotate to 180° (back to landscape): manual SINGLE_PAGE_UNCUT must still keep 1 page.
  filterList->selectRow(StageSequence::fixOrientationFilterIdx());
  QVERIFY(QTest::qWaitFor(
      [&]() {
        return filterList->currentIndex().row() == StageSequence::fixOrientationFilterIdx()
               && mw.findChild<QAbstractButton*>(QStringLiteral("rotateRightBtn")) != nullptr;
      },
      5000));
  rotateRight = mw.findChild<QAbstractButton*>(QStringLiteral("rotateRightBtn"));
  QVERIFY(rotateRight != nullptr);
  rotateRight->click();
  QCoreApplication::processEvents();

  filterList->selectRow(StageSequence::deskewFilterIdx());
  QCoreApplication::processEvents();
  QCOMPARE(mw.allPages().numPages(), 1);
  QCOMPARE(mw.allPages().pageAt(0).id().subPage(), PageId::SINGLE_PAGE);
}

void TestFixOrientationQt::testMainWindowStageSwitchPropagatesContentBoxes() {
  QTemporaryDir tmp;
  QVERIFY(tmp.isValid());

  const auto createProcessedProject = [&](const QString& subDirName, int extraSpread) -> QString {
    QDir root(tmp.filePath(subDirName));
    QDir inDir(root.filePath(QStringLiteral("in")));
    QDir outDir(root.filePath(QStringLiteral("out")));
    if (!inDir.mkpath(QStringLiteral(".")) || !outDir.mkpath(QStringLiteral("."))) {
      return {};
    }
    std::vector<ImageFileInfo> files;
    const ImageFileInfo page0
        = test_pages::saveScan(test_pages::skewedPage(), inDir.filePath(QStringLiteral("p0.png")));
    if (page0.imageInfo().empty()) {
      return {};
    }
    files.push_back(page0);
    if (extraSpread) {
      const ImageFileInfo spread
          = test_pages::saveScan(test_pages::twoPageSpread(), inDir.filePath(QStringLiteral("spread.png")));
      if (spread.imageInfo().empty()) {
        return {};
      }
      files.push_back(spread);
    } else {
      const ImageFileInfo page1
          = test_pages::saveScan(test_pages::skewedPage(), inDir.filePath(QStringLiteral("p1.png")));
      if (page1.imageInfo().empty()) {
        return {};
      }
      files.push_back(page1);
    }

    const ProjectProfile defaults;
    test_pages::TestProject proj(files, outDir.absolutePath(), defaults);
    if (extraSpread) {
      page_split::Settings::UpdateAction act;
      act.setLayoutType(page_split::SINGLE_PAGE_UNCUT);
      proj.stages->pageSplitFilter()->settings()->updatePage(ImageId(page0.fileInfo().absoluteFilePath()), act);
    }
    if (proj.stages->processAll(nullptr, proj.outFileNameGen, StageSequence::pageLayoutFilterIdx()).cancelled) {
      return {};
    }
    const QString path = root.filePath(QStringLiteral("project.ScanTailor"));
    return proj.write(path) ? path : QString();
  };

  struct SettingsGuard {
    ApplicationSettings& s = ApplicationSettings::getInstance();
    bool gl = s.get(ApplicationSettings::OpenGlEnabled);
    bool autoSave = s.get(ApplicationSettings::AutoSaveProject);
    ~SettingsGuard() {
      s.set(ApplicationSettings::OpenGlEnabled, gl);
      s.set(ApplicationSettings::AutoSaveProject, autoSave);
    }
  } guard;
  ApplicationSettings::getInstance().set(ApplicationSettings::OpenGlEnabled, false);
  ApplicationSettings::getInstance().set(ApplicationSettings::AutoSaveProject, false);

  const QString proj1Path = createProcessedProject(QStringLiteral("proj1"), 1);
  const QString proj2Path = createProcessedProject(QStringLiteral("proj2"), 0);
  QVERIFY(!proj1Path.isEmpty());
  QVERIFY(!proj2Path.isEmpty());

  const auto readLayoutPageSizes = [](const QString& projectPath) -> std::vector<std::pair<PageId, QSizeF>> {
    const ProjectReader::FileResult fileRes = ProjectReader::readFile(projectPath);
    if (!fileRes.reader) {
      return {};
    }
    const ProjectSession session = ProjectSession::load(*fileRes.reader, ProjectProfile());
    std::vector<std::pair<PageId, QSizeF>> out;
    for (const PageInfo& p : session.pages->toPageSequence(PAGE_VIEW)) {
      const auto params = session.stages->pageLayoutFilter()->settings()->getPageParams(p.id());
      out.emplace_back(p.id(), params ? params->contentSizeMM() : QSizeF());
    }
    return out;
  };

  const auto countIncompleteThumbnails = [](QGraphicsView* thumbView) -> int {
    int count = 0;
    if (thumbView && thumbView->scene()) {
      for (QGraphicsItem* item : thumbView->scene()->items()) {
        if (dynamic_cast<IncompleteThumbnail*>(item)) {
          ++count;
        }
      }
    }
    return count;
  };

  MainWindow mw;
  auto* filterList = mw.findChild<StageListView*>(QStringLiteral("filterList"));
  auto* thumbView = mw.findChild<QGraphicsView*>(QStringLiteral("thumbView"));
  auto* saveAction = mw.findChild<QAction*>(QStringLiteral("actionSaveProject"));
  QVERIFY(filterList != nullptr);
  QVERIFY(thumbView != nullptr);
  QVERIFY(saveAction != nullptr);

  // Switching before any project is loaded must stay safe.
  filterList->selectRow(StageSequence::pageLayoutFilterIdx());
  QCoreApplication::processEvents();
  filterList->selectRow(StageSequence::fixOrientationFilterIdx());
  QCoreApplication::processEvents();

  mw.openProject(proj1Path);
  QVERIFY(QTest::qWaitFor(
      [&]() {
        return mw.allPages().numPages() == 2
               && mw.findChild<QAbstractButton*>(QStringLiteral("rotateRightBtn")) != nullptr;
      },
      10000));

  // 1. Direct jump across BOTH thresholds (FIX_ORIENTATION -> MARGINS):
  // Rotate first page 90 deg so its select_content becomes invalid while the spread remains valid.
  auto* rotateRight = mw.findChild<QAbstractButton*>(QStringLiteral("rotateRightBtn"));
  QVERIFY(rotateRight != nullptr);
  rotateRight->click();
  QCoreApplication::processEvents();

  filterList->selectRow(StageSequence::pageLayoutFilterIdx());
  QVERIFY(QTest::qWaitFor([&]() { return filterList->currentIndex().row() == StageSequence::pageLayoutFilterIdx(); },
                          5000));
  QCoreApplication::processEvents();
  // Wait for thumbnails in MARGINS to build/layout.
  QVERIFY(QTest::qWaitFor([&]() { return countIncompleteThumbnails(thumbView) == 1; }, 5000));
  // Orientation propagation also ran: p0 (1) + spread (LEFT+RIGHT = 2) = 3 logical pages.
  QCOMPARE(mw.allPages().numPages(), 3);

  saveAction->trigger();
  QCoreApplication::processEvents();
  const auto afterJump = readLayoutPageSizes(proj1Path);
  QCOMPARE(afterJump.size(), size_t(3));
  QVERIFY(afterJump[0].second.isEmpty());
  QVERIFY(!afterJump[1].second.isEmpty());
  QVERIFY(!afterJump[2].second.isEmpty());

  // 2. Switch back to FIX_ORIENTATION (un-rotate 270 deg back to 0 deg) or edit content in SELECT_CONTENT,
  const auto findSelectContentPanel = [&mw]() -> FilterOptionsWidget* {
    for (FilterOptionsWidget* w : mw.findChildren<FilterOptionsWidget*>()) {
      if (QByteArray(w->metaObject()->className()) == "select_content::OptionsWidget") {
        return w;
      }
    }
    return nullptr;
  };

  // then enter MARGINS, go back to SELECT_CONTENT, edit again, and re-enter MARGINS.
  filterList->selectRow(StageSequence::selectContentFilterIdx());
  QVERIFY(QTest::qWaitFor(
      [&]() { return findSelectContentPanel() != nullptr && mw.findChild<select_content::ImageView*>() != nullptr; },
      10000));
  if (auto* scPanel = findSelectContentPanel()) {
    QMetaObject::invokeMethod(scPanel, "manualContentRectSet", Qt::DirectConnection,
                              Q_ARG(QRectF, QRectF(50, 50, 300, 450)));
  }
  QCoreApplication::processEvents();

  filterList->selectRow(StageSequence::pageLayoutFilterIdx());
  QVERIFY(QTest::qWaitFor([&]() { return filterList->currentIndex().row() == StageSequence::pageLayoutFilterIdx(); },
                          5000));
  QCoreApplication::processEvents();
  saveAction->trigger();
  QCoreApplication::processEvents();
  const auto afterFirstContent = readLayoutPageSizes(proj1Path);
  QCOMPARE(afterFirstContent.size(), size_t(3));
  const QSizeF sizeFirst = afterFirstContent[0].second;
  QVERIFY(!sizeFirst.isEmpty());

  // Return to SELECT_CONTENT, resize content box noticeably, re-enter MARGINS.
  filterList->selectRow(StageSequence::selectContentFilterIdx());
  QVERIFY(QTest::qWaitFor(
      [&]() { return findSelectContentPanel() != nullptr && mw.findChild<select_content::ImageView*>() != nullptr; },
      10000));
  if (auto* scPanel = findSelectContentPanel()) {
    QMetaObject::invokeMethod(scPanel, "manualContentRectSet", Qt::DirectConnection,
                              Q_ARG(QRectF, QRectF(100, 100, 150, 225)));
  }
  QCoreApplication::processEvents();

  filterList->selectRow(StageSequence::pageLayoutFilterIdx());
  QVERIFY(QTest::qWaitFor([&]() { return filterList->currentIndex().row() == StageSequence::pageLayoutFilterIdx(); },
                          5000));
  QCoreApplication::processEvents();
  saveAction->trigger();
  QCoreApplication::processEvents();
  const auto afterSecondContent = readLayoutPageSizes(proj1Path);
  QCOMPARE(afterSecondContent.size(), size_t(3));
  QVERIFY(!afterSecondContent[0].second.isEmpty());
  QVERIFY(afterSecondContent[0].second.width() < sizeFirst.width() * 0.7);
  QCOMPARE(countIncompleteThumbnails(thumbView), 0);

  // 3. Switch to project 2 and jump to MARGINS to confirm fresh project stages work.
  mw.openProject(proj2Path);
  QVERIFY(QTest::qWaitFor(
      [&]() {
        return mw.allPages().numPages() == 2
               && mw.findChild<QAbstractButton*>(QStringLiteral("rotateRightBtn")) != nullptr;
      },
      10000));
  filterList->selectRow(StageSequence::pageLayoutFilterIdx());
  QVERIFY(QTest::qWaitFor([&]() { return filterList->currentIndex().row() == StageSequence::pageLayoutFilterIdx(); },
                          5000));
  QCoreApplication::processEvents();
  QCOMPARE(mw.allPages().numPages(), 2);
  QVERIFY(thumbView->scene() != nullptr && !thumbView->scene()->items().isEmpty());
}
