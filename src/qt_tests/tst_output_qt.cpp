// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "tst_output_qt.h"

#include <ErrorWidget.h>
#include <FilterUiInterface.h>
#include <ImagePresentation.h>
#include <ImageTransformation.h>
#include <IncompleteThumbnail.h>
#include <OcrPanel.h>
#include <PageScopeGroupBox.h>
#include <PageSelectionAccessor.h>
#include <PageSelectionProvider.h>
#include <PageSequence.h>
#include <PdfCompressionPanel.h>
#include <ProcessingOptions.h>
#include <ProjectProfile.h>
#include <TiffCompressionPanel.h>
#include <filters/output/ColorParams.h>
#include <filters/output/DewarpingOptions.h>
#include <filters/output/Filter.h>
#include <filters/output/LastImageViewTab.h>
#include <filters/output/OutputImageParams.h>
#include <filters/output/OutputOptions.h>
#include <filters/output/OutputParams.h>
#include <filters/output/Settings.h>
#include <filters/output/ui/BinarizationPanel.h>
#include <filters/output/ui/DespeckleView.h>
#include <filters/output/ui/DewarpingView.h>
#include <filters/output/ui/FillZoneEditor.h>
#include <filters/output/ui/ImageView.h>
#include <filters/output/ui/OptionsWidget.h>
#include <filters/output/ui/OutputPanels.h>
#include <filters/output/ui/PictureZoneEditor.h>
#include <filters/output/ui/TabbedImageView.h>
#include <filters/output/ui/Thumbnail.h>
#include <tiff.h>

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPixmap>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollBar>
#include <QShortcut>
#include <QSignalSpy>
#include <QSlider>
#include <QSpinBox>
#include <QtTest/QtTest>
#include <cmath>
#include <memory>
#include <typeinfo>

#include "color_reduction_fields.h"
#include "filter_ui_checks.h"

using namespace output;

namespace {
// The tabs in the order the step adds them.
enum Tab { OUTPUT_TAB, PICTURE_ZONES_TAB, FILL_ZONES_TAB, DEWARPING_TAB, DESPECKLING_TAB, TAB_COUNT };

ProjectProfile mixedModeStartValues() {
  ProjectProfile startValues;
  startValues.defaults.outputOptions.colorParams.setColorMode(MIXED);
  return startValues;
}
}  // namespace

void TestOutputQt::testShowsPanelAndConnectedTabs() {
  // Showing a page puts the step's options panel and its tabs on screen, connected to each other,
  // and updates the page's thumbnail. In the default black and white mode, the picture zones tab
  // says it needs Mixed mode.
  filter_ui_checks::OnePageProject one;
  QVERIFY(one.isValid());
  const PageInfo page = one.page(PAGE_VIEW);
  const int filterIdx = one.project.stages->outputFilterIdx();
  filter_ui_checks::RecordingUi ui;
  const FilterResultPtr result = filter_ui_checks::showPage(one, page, filterIdx, ui);
  QVERIFY(result);
  QVERIFY(result->filter() == one.project.stages->filterAt(filterIdx));

  auto* const panel = dynamic_cast<OptionsWidget*>(ui.optionsWidget);
  QVERIFY(panel != nullptr);
  QCOMPARE(ui.optionsWidgetOwnership, FilterUiInterface::KEEP_OWNERSHIP);
  QCOMPARE(ui.invalidatedThumbnails.size(), size_t(1));
  QCOMPARE(ui.invalidatedThumbnails[0], page.id());

  auto* const tabs = dynamic_cast<TabbedImageView*>(ui.imageWidget.get());
  QVERIFY(tabs != nullptr);
  QCOMPARE(tabs->count(), int(TAB_COUNT));
  QVERIFY(dynamic_cast<ImageView*>(tabs->widget(OUTPUT_TAB)) != nullptr);
  QVERIFY(dynamic_cast<ErrorWidget*>(tabs->widget(PICTURE_ZONES_TAB)) != nullptr);
  auto* const fillZones = dynamic_cast<FillZoneEditor*>(tabs->widget(FILL_ZONES_TAB));
  QVERIFY(fillZones != nullptr);
  auto* const dewarping = dynamic_cast<DewarpingView*>(tabs->widget(DEWARPING_TAB));
  QVERIFY(dewarping != nullptr);
  auto* const despeckling = dynamic_cast<DespeckleView*>(tabs->widget(DESPECKLING_TAB));
  QVERIFY(despeckling != nullptr);

  // disconnect() only succeeds for a connection that exists.
  QVERIFY(QObject::disconnect(panel, &OptionsWidget::depthPerceptionChanged, dewarping,
                              &DewarpingView::depthPerceptionChanged));
  QVERIFY(QObject::disconnect(dewarping, &DewarpingView::distortionModelChanged, panel,
                              &OptionsWidget::distortionModelChanged));
  QVERIFY(QObject::disconnect(fillZones, &FillZoneEditor::invalidateThumbnail, panel,
                              qOverload<const PageId&>(&OptionsWidget::invalidateThumbnail)));
  QVERIFY(QObject::disconnect(panel, &OptionsWidget::despeckleLevelChanged, despeckling,
                              &DespeckleView::despeckleLevelChanged));
  QVERIFY(QObject::disconnect(tabs, &TabbedImageView::tabChanged, panel, &OptionsWidget::tabChanged));
}

void TestOutputQt::testMixedModeShowsPictureZones() {
  // In Mixed mode, the picture zones tab is the zone editor, connected to the panel.
  filter_ui_checks::OnePageProject one(mixedModeStartValues());
  QVERIFY(one.isValid());
  const PageInfo page = one.page(PAGE_VIEW);
  filter_ui_checks::RecordingUi ui;
  QVERIFY(filter_ui_checks::showPage(one, page, one.project.stages->outputFilterIdx(), ui));

  auto* const panel = dynamic_cast<OptionsWidget*>(ui.optionsWidget);
  QVERIFY(panel != nullptr);
  auto* const tabs = dynamic_cast<TabbedImageView*>(ui.imageWidget.get());
  QVERIFY(tabs != nullptr);
  auto* const pictureZones = dynamic_cast<PictureZoneEditor*>(tabs->widget(PICTURE_ZONES_TAB));
  QVERIFY(pictureZones != nullptr);
  QVERIFY(QObject::disconnect(pictureZones, &PictureZoneEditor::invalidateThumbnail, panel,
                              qOverload<const PageId&>(&OptionsWidget::invalidateThumbnail)));
}

void TestOutputQt::testThumbnailOfPage() {
  // Before the step has processed the page, its thumbnail says the page is incomplete; afterwards
  // it is the step's own, showing the output file.
  filter_ui_checks::OnePageProject one;
  QVERIFY(one.isValid());
  const PageInfo page = one.page(PAGE_VIEW);
  const int filterIdx = one.project.stages->outputFilterIdx();
  const std::unique_ptr<QGraphicsItem> before = filter_ui_checks::thumbnailFor(one, page, filterIdx);
  QVERIFY(before != nullptr);
  const QGraphicsItem& beforeItem = *before;
  QVERIFY(typeid(beforeItem) == typeid(IncompleteThumbnail));

  filter_ui_checks::RecordingUi ui;
  QVERIFY(filter_ui_checks::showPage(one, page, filterIdx, ui));
  const std::unique_ptr<QGraphicsItem> after = filter_ui_checks::thumbnailFor(one, page, filterIdx);
  QVERIFY(after != nullptr);
  const QGraphicsItem& afterItem = *after;
  QVERIFY(typeid(afterItem) == typeid(Thumbnail));
}

void TestOutputQt::testTabbedImageViewEmptyRectAndZeroScrollBar() {
  // P8-10: Empty rects or zero-length scrollbars in TabbedImageView must not divide by 0 / produce NaN.
  TabbedImageView tabs;
  QScrollBar horBar(Qt::Horizontal);
  QScrollBar verBar(Qt::Vertical);
  horBar.setRange(0, 0);
  horBar.setPageStep(0);
  verBar.setRange(0, 0);
  verBar.setPageStep(0);

  const QPointF zeroBarFocus = tabs.getFocus(QRectF(10.0, 20.0, 100.0, 200.0), horBar, verBar);
  QVERIFY(std::isfinite(zeroBarFocus.x()));
  QVERIFY(std::isfinite(zeroBarFocus.y()));
  const QPointF emptyRectFocus = tabs.getFocus(QRectF(), horBar, verBar);
  QVERIFY(std::isfinite(emptyRectFocus.x()));
  QVERIFY(std::isfinite(emptyRectFocus.y()));
  tabs.setFocus(horBar, verBar, QRectF(), QPointF(5.0, 5.0));
  tabs.setFocus(horBar, verBar, QRectF(0.0, 0.0, 100.0, 100.0), QPointF(50.0, 50.0));

  QImage img(40, 40, QImage::Format_ARGB32_Premultiplied);
  img.fill(Qt::white);
  auto* viewA = new ImageViewBase(img, ImagePixmapUnion(), ImagePresentation(QTransform(), QRectF(0, 0, 40, 40)));
  auto* viewB = new ImageViewBase(img, ImagePixmapUnion(), ImagePresentation(QTransform(), QRectF(0, 0, 40, 40)));
  tabs.addTab(viewA, QStringLiteral("A"), TAB_OUTPUT, QString());
  tabs.addTab(viewB, QStringLiteral("B"), TAB_DESPECKLING, QString());
  auto rectMap = std::make_unique<std::unordered_map<ImageViewTab, QRectF, std::hash<int>>>();
  (*rectMap)[TAB_OUTPUT] = QRectF();
  (*rectMap)[TAB_DESPECKLING] = QRectF(0, 0, 40, 40);
  tabs.setImageRectMap(std::move(rectMap));

  viewA->setZoomLevel(2.0);
  tabs.setCurrentIndex(0);
  tabs.setCurrentIndex(1);
  QCOMPARE(viewB->zoomLevel(), 1.0);
}

void TestOutputQt::testDewarpingViewDeleteKeyEmitsChangeAndNullptrSplineSafe() {
  // P8-12: initNewSpline(..., nullptr) and painting with invalid model / empty virtDisplayArea must not crash.
  XSpline nullOptSpline;
  DewarpingView::initNewSpline(nullOptSpline, QPointF(0.0, 0.0), QPointF(100.0, 0.0), nullptr);
  QCOMPARE(nullOptSpline.numControlPoints(), 2);

  QImage img(100, 100, QImage::Format_ARGB32_Premultiplied);
  img.fill(Qt::white);
  const PageId page(ImageId(QStringLiteral("dewarp.png")));
  {
    DewarpingView emptyView(img, ImagePixmapUnion(), QTransform(), QPolygonF(), QRectF(0, 0, 100, 100), page,
                            DewarpingOptions(MANUAL), dewarping::DistortionModel(), DepthPerception(2.0));
    emptyView.resize(120, 120);
    QPixmap target(120, 120);
    emptyView.render(&target);
    QVERIFY(emptyView.virtMarginArea(0).isEmpty());
  }

  // P8-11: Deleting a control point via 'D' must emit distortionModelChanged so Settings are updated.
  DewarpingOptions autoOpts(AUTO);
  XSpline topSpline;
  DewarpingView::initNewSpline(topSpline, QPointF(10.0, 20.0), QPointF(90.0, 20.0), &autoOpts);
  XSpline bottomSpline;
  DewarpingView::initNewSpline(bottomSpline, QPointF(10.0, 80.0), QPointF(90.0, 80.0), &autoOpts);
  dewarping::DistortionModel model;
  model.setTopCurve(dewarping::Curve(topSpline));
  model.setBottomCurve(dewarping::Curve(bottomSpline));

  DewarpingView view(img, ImagePixmapUnion(), QTransform(), QPolygonF(QRectF(0, 0, 100, 100)), QRectF(0, 0, 100, 100),
                     page, autoOpts, model, DepthPerception(2.0));
  view.resize(400, 400);
  view.show();
  QCoreApplication::processEvents();

  int changedCount = 0;
  QObject::connect(&view, &DewarpingView::distortionModelChanged,
                   [&changedCount](const dewarping::DistortionModel&) { ++changedCount; });

  const int pointsBefore = view.m_topSpline.spline().numControlPoints();
  const QPointF pt = view.sourceToWidget(view.m_topSpline.spline().controlPointPosition(1));
  QMouseEvent move(QEvent::MouseMove, pt, view.viewport()->mapToGlobal(pt.toPoint()), Qt::NoButton, Qt::NoButton,
                   Qt::NoModifier);
  move.ignore();
  QCoreApplication::sendEvent(view.viewport(), &move);

  emit view.m_removeControlPointShortcut->activated();
  QCOMPARE(view.m_topSpline.spline().numControlPoints(), pointsBefore - 1);
  QCOMPARE(changedCount, 1);
}

void TestOutputQt::testBinarizationPageSwitchStopsDelayedReload() {
  auto settings = std::make_shared<Settings>();
  const PageId first(ImageId("first.png"));
  const PageId second(ImageId("second.png"));
  OptionsWidget widget(settings, std::make_shared<ProcessingOptions>(), PageSelectionAccessor(nullptr),
                       std::make_shared<LastImageViewTab>());
  widget.preUpdateUI(first);
  auto* box = widget.findChild<QComboBox*>("thresholdMethodBox");
  auto* delta = widget.findChild<QSpinBox*>("methodDelta");
  auto* window = widget.findChild<QSpinBox*>("methodWindowSize");
  auto* coef = widget.findChild<QDoubleSpinBox*>("methodCoef");
  QVERIFY(box && delta && window && coef);
  QSignalSpy reloads(&widget, &FilterOptionsWidget::reloadRequested);
  for (auto method : {T_OTSU, T_SAUVOLA}) {
    box->setCurrentIndex(box->findData(method));
    reloads.clear();
    delta->setValue(method == T_OTSU ? 12 : 8);
    if (method == T_SAUVOLA) {
      window->setValue(51);
      coef->setValue(0.42);
    }
    QVERIFY(widget.hasPendingReload());
    widget.preUpdateUI(second);
    QVERIFY(!widget.hasPendingReload());
    QVERIFY(settings->isParamsNull(second));
    widget.preUpdateUI(first);
    QCOMPARE(delta->value(), method == T_OTSU ? 12 : 8);
    QTest::qWait(OptionsWidget::RELOAD_DELAY_MS + 100);
    QCOMPARE(reloads.count(), 0);
  }
  const auto bw = settings->getParams(first).colorParams().blackWhiteOptions();
  QCOMPARE(bw.values(T_OTSU).thresholdAdjustment, 12);
  QCOMPARE(bw.values(T_SAUVOLA).thresholdAdjustment, 8);
  QCOMPARE(window->value(), 51);
  QCOMPARE(coef->value(), 0.42);
  QCOMPARE(bw.values(T_SAUVOLA).windowSize, 51);
  QCOMPARE(bw.values(T_SAUVOLA).coef, 0.42);
  QSignalSpy thumbnails(&widget, qOverload<const PageId&>(&FilterOptionsWidget::invalidateThumbnail));
  delta->stepUp();
  window->stepUp();
  QTRY_COMPARE(reloads.count(), 1);
  QCOMPARE(thumbnails.count(), 1);
}

void TestOutputQt::testBinarizationPreservesUneditedValues() {
  BinarizationPanel panel;
  auto* box = panel.findChild<QComboBox*>("thresholdMethodBox");
  auto* delta = panel.findChild<QSpinBox*>("methodDelta");
  auto* window = panel.findChild<QSpinBox*>("methodWindowSize");
  auto* coef = panel.findChild<QDoubleSpinBox*>("methodCoef");
  QVERIFY(box && delta && window && coef);
  BlackWhiteOptions original;
  original.setBinarizationMethod(T_WOLF);
  original.setValues(T_WOLF, {3, 0.123456, 123});
  original.setColoredDimming(0.123456);
  int edits = 0;
  connect(&panel, &BinarizationPanel::edited, this, [&] { ++edits; });
  panel.load(original);
  QCOMPARE(edits, 0);
  QCOMPARE(delta->value(), 3);
  delta->stepUp();
  box->setCurrentIndex(box->findData(T_OTSU));
  QVERIFY(window->isHidden() && coef->isHidden());
  delta->setValue(17);
  box->setCurrentIndex(box->findData(T_WOLF));
  QVERIFY(!window->isHidden() && !coef->isHidden());
  QCOMPARE(delta->value(), 4);
  QCOMPARE(edits, 4);

  BlackWhiteOptions saved;
  saved.setNormalizeIllumination(!original.normalizeIllumination());
  saved.segmenter().enabled = true;
  panel.save(saved);
  QCOMPARE(saved.values(T_OTSU).thresholdAdjustment, 17);
  QCOMPARE(saved.values(T_WOLF).coef, 0.123456);
  QCOMPARE(saved.getColoredDimming(), original.getColoredDimming());
  QCOMPARE(saved.normalizeIllumination(), !original.normalizeIllumination());
  QVERIFY(saved.segmenter().enabled);
  panel.load(original);
  QCOMPARE(delta->value(), 3);
  QCOMPARE(edits, 4);
}

void TestOutputQt::testOutputToggles() {
  auto settings = std::make_shared<Settings>();
  const PageId page(ImageId(QStringLiteral("toggles.png")));
  OptionsWidget widget(settings, std::make_shared<ProcessingOptions>(), PageSelectionAccessor(nullptr),
                       std::make_shared<LastImageViewTab>());
  widget.preUpdateUI(page);
  const auto current = [&] { return settings->getParams(page).colorParams(); };
  int reloads = 0;
  connect(&widget, &FilterOptionsWidget::reloadRequested, [&] { ++reloads; });

  auto* outside = widget.findChild<QCheckBox*>("fillOutsidePageBoxCB");
  auto* offcut = widget.findChild<QCheckBox*>("fillOffcutCB");
  auto* fillMargins = widget.findChild<QCheckBox*>("fillMarginsCB");
  QVERIFY(outside && offcut && fillMargins);
  outside->click();
  QVERIFY(current().colorCommonOptions().fillOutsidePageBox());
  QVERIFY(!offcut->isChecked());
  offcut->click();
  QVERIFY(current().colorCommonOptions().fillOffcut());
  QVERIFY(!current().colorCommonOptions().fillOutsidePageBox());
  QCOMPARE(reloads, 2);

  auto* dimming = widget.findChild<QDoubleSpinBox*>("coloredDimmingSB");
  auto* smoothing = widget.findChild<QCheckBox*>("savitzkyGolaySmoothingCB");
  QVERIFY(dimming && smoothing);
  dimming->stepUp();
  QVERIFY(widget.hasPendingReload());
  const bool smooth = current().blackWhiteOptions().isSavitzkyGolaySmoothingEnabled();
  smoothing->click();
  QCOMPARE(current().blackWhiteOptions().isSavitzkyGolaySmoothingEnabled(), !smooth);
  QVERIFY(!widget.hasPendingReload());
  QCOMPARE(reloads, 3);
  const bool margins = current().colorCommonOptions().fillMargins();
  fillMargins->click();
  QCOMPARE(current().colorCommonOptions().fillMargins(), !margins);
  QCOMPARE(current().blackWhiteOptions().isSavitzkyGolaySmoothingEnabled(), !smooth);
  QCOMPARE(reloads, 4);
}

void TestOutputQt::testMixedIllumination() {
  ColorParams params;
  params.setColorMode(MIXED);
  BlackWhiteOptions bw;
  bw.setNormalizeIllumination(true);
  params.setBlackWhiteOptions(bw);
  ColorCommonOptions color;
  color.setNormalizeIllumination(true);
  params.setColorCommonOptions(color);

  ColorModePanel panel;
  auto* main = panel.findChild<QCheckBox*>("equalizeIlluminationCB");
  auto* pictures = panel.findChild<QCheckBox*>("equalizeIlluminationColorCB");
  QVERIFY(main && pictures);
  using Policy = ColorModePanel::MixedIllumination;
  for (auto policy : {Policy::KeepColor, Policy::ClearColor}) {
    QSignalSpy edits(&panel, &ColorModePanel::illuminationEdited);
    panel.load(params, policy);
    QCOMPARE(edits.count(), 0);
    QVERIFY(pictures->isChecked());
    main->click();
    QVERIFY(!pictures->isChecked() && !pictures->isEnabled());
    ColorParams saved;
    panel.save(saved);
    QCOMPARE(saved.colorMode(), MIXED);
    QVERIFY(!saved.blackWhiteOptions().normalizeIllumination());
    QCOMPARE(saved.colorCommonOptions().normalizeIllumination(), policy == Policy::KeepColor);
    main->click();
    QVERIFY(pictures->isEnabled());
    QCOMPARE(pictures->isChecked(), policy == Policy::KeepColor);
    QCOMPARE(edits.count(), 2);
  }
}

void TestOutputQt::testSharedOutputPanels() {
  PictureShapePanel pictures;
  QSignalSpy changes(&pictures, &PictureShapePanel::edited);
  PictureShapeOptions shape;
  shape.setPictureShape(RECTANGULAR_SHAPE);
  shape.setSensitivity(42);
  pictures.load(shape);
  QVERIFY(changes.isEmpty());
  auto* sensitivity = pictures.findChild<QSpinBox*>("pictureShapeSensitivitySB");
  auto* selector = pictures.findChild<QComboBox*>("pictureShapeSelector");
  QVERIFY(sensitivity && selector);
  sensitivity->stepUp();
  QCOMPARE(pictures.value().getSensitivity(), 42 + sensitivity->singleStep());
  selector->setCurrentIndex(selector->findData(OFF_SHAPE));
  QVERIFY(!sensitivity->isEnabled());
  QCOMPARE(changes.count(), 2);
  QCOMPARE(changes[0][0].toBool(), true);
  QCOMPARE(changes[1][0].toBool(), false);

  SplittingPanel splitting;
  QSignalSpy edits(&splitting, &SplittingPanel::edited);
  SplittingOptions options;
  options.setSplitOutput(true);
  options.setSplittingMode(BLACK_AND_WHITE_FOREGROUND);
  options.setOriginalBackgroundEnabled(true);
  splitting.load(options);
  auto* foreground = splitting.findChild<QRadioButton*>("colorForegroundRB");
  auto* background = splitting.findChild<QCheckBox*>("originalBackgroundCB");
  QVERIFY(foreground && background && background->isEnabled());
  foreground->click();
  QVERIFY(!background->isEnabled());
  QCOMPARE(splitting.value().getSplittingMode(), COLOR_FOREGROUND);
  QVERIFY(splitting.value().isOriginalBackgroundEnabled());
  QCOMPARE(edits.count(), 1);
}

void TestOutputQt::testEnhancementControls() {
  auto settings = std::make_shared<Settings>();
  const PageId page(ImageId(QStringLiteral("filters.png")));
  OptionsWidget widget(settings, std::make_shared<ProcessingOptions>(), PageSelectionAccessor(nullptr),
                       std::make_shared<LastImageViewTab>());
  widget.preUpdateUI(page);
  auto* wienerCB = widget.findChild<QCheckBox*>("wienerCB");
  auto* wienerOptionsWidget = widget.findChild<QWidget*>("wienerOptionsWidget");
  auto* wienerCoef = widget.findChild<QDoubleSpinBox*>("wienerCoef");
  auto* wienerWindowSize = widget.findChild<QSpinBox*>("wienerWindowSize");
  auto* chromaCB = widget.findChild<QCheckBox*>("chromaCB");
  auto* chromaGrayLimit = widget.findChild<QSpinBox*>("chromaGrayLimit");
  QVERIFY(wienerCB && wienerOptionsWidget && wienerCoef && wienerWindowSize && chromaCB && chromaGrayLimit);
  const auto current = [&] { return settings->getParams(page).colorParams().colorCommonOptions(); };
  int reloads = 0;
  connect(&widget, &FilterOptionsWidget::reloadRequested, [&] { ++reloads; });

  wienerCB->click();
  QCOMPARE(current().wienerCoef(), 0.1);
  QVERIFY(!wienerOptionsWidget->isHidden());
  wienerCoef->setValue(0.4);
  wienerWindowSize->setValue(9);
  QCOMPARE(current().wienerWindowSize(), 9);
  QVERIFY(widget.m_delayedReloadRequest.isActive());
  wienerCB->click();
  QCOMPARE(current().wienerCoef(), 0.0);
  QVERIFY(wienerOptionsWidget->isHidden());
  QVERIFY(!widget.m_delayedReloadRequest.isActive());
  widget.preUpdateUI(page);
  wienerCB->click();
  QCOMPARE(current().wienerCoef(), 0.4);
  QCOMPARE(reloads, 3);

  chromaCB->click();
  QVERIFY(current().chromaDenoise());
  chromaGrayLimit->setValue(51);
  QCOMPARE(current().chromaGrayLimit(), 51);
  chromaCB->click();
  QVERIFY(!current().chromaDenoise());
  QCOMPARE(reloads, 5);
}

void TestOutputQt::testSeparateTextAndPageColorReduction() {
  auto settings = std::make_shared<Settings>();
  const PageId page(ImageId(QStringLiteral("colors.png")));
  OptionsWidget ui(settings, std::make_shared<ProcessingOptions>(), PageSelectionAccessor(nullptr),
                   std::make_shared<LastImageViewTab>());
  ui.preUpdateUI(page);
  const ColorReductionFields fields{ui};
  QVERIFY(fields.complete());
  ui.colorModeChanged(MIXED);
  QVERIFY(!fields.reductionCB->isEnabled());
  fields.segCB->click();
  QVERIFY(fields.reductionCB->isEnabled());
  fields.reductionCB->setCurrentIndex(2);
  QVERIFY(!fields.kmeansSB->isHidden());
  QVERIFY(fields.postLevelSB->isHidden());
  fields.kmeansSB->setValue(8);
  fields.redSB->setValue(-12);
  fields.greenSB->setValue(15);
  fields.blueSB->setValue(21);
  fields.noiseSB->setValue(5);
  QVERIFY(ui.m_delayedReloadRequest.isActive());
  fields.fixBlackCB->click();
  QVERIFY(!ui.m_delayedReloadRequest.isActive());

  ui.colorModeChanged(COLOR_GRAYSCALE);
  QCOMPARE(fields.reductionCB->currentIndex(), 0);
  fields.reductionCB->setCurrentIndex(1);
  QVERIFY(fields.kmeansSB->isHidden());
  QVERIFY(!fields.postLevelSB->isHidden());
  fields.postLevelSB->setValue(9);
  fields.postNormCB->click();
  fields.postBwCB->click();
  ui.colorModeChanged(BLACK_AND_WHITE);
  QCOMPARE(fields.reductionCB->currentIndex(), 2);
  const ColorParams saved = settings->getParams(page).colorParams();
  const auto segmenter = saved.blackWhiteOptions().segmenter();
  QVERIFY(segmenter.kmeans && !segmenter.posterize);
  QCOMPARE(segmenter.kmeansColors, 8);
  QVERIFY(!segmenter.kmeansBlackFixed);
  QCOMPARE(segmenter.redThresholdAdjustment, -12);
  QCOMPARE(segmenter.greenThresholdAdjustment, 15);
  QCOMPARE(segmenter.blueThresholdAdjustment, 21);
  QCOMPARE(segmenter.noiseReduction, 5);
  const auto poster = saved.colorCommonOptions().getPosterizationOptions();
  QVERIFY(poster.isEnabled() && poster.isNormalizationEnabled() && !poster.isForceBlackAndWhite());
  QCOMPARE(poster.getLevel(), 9);
}

void TestOutputQt::testColorSegmenterNoDuplicateReloadOrCrossFieldNormalization() {
  auto settings = std::make_shared<Settings>();
  const PageId page(ImageId(QStringLiteral("seg_panel.png")));

  Params initial;
  ColorParams cp = initial.colorParams();
  cp.setColorMode(MIXED);
  BlackWhiteOptions bw = cp.blackWhiteOptions();
  auto& seg = bw.segmenter();
  seg.enabled = true;
  seg.noiseReduction = 9;
  seg.redThresholdAdjustment = -11;
  seg.greenThresholdAdjustment = 22;
  seg.blueThresholdAdjustment = -33;
  seg.posterize = true;
  seg.kmeans = true;
  seg.kmeansColors = 11;
  seg.kmeansBlackFixed = false;
  cp.setBlackWhiteOptions(bw);
  initial.setColorParams(cp);
  settings->setParams(page, initial);

  OptionsWidget ui(settings, std::make_shared<ProcessingOptions>(), PageSelectionAccessor(nullptr),
                   std::make_shared<LastImageViewTab>());
  QSignalSpy reloadSpy(&ui, &FilterOptionsWidget::reloadRequested);

  // No-op UI refresh must not emit any reload or start delayed reload.
  ui.preUpdateUI(page);
  const ColorReductionFields fields{ui};
  QVERIFY(fields.complete());
  QCOMPARE(reloadSpy.count(), 0);
  QVERIFY(!ui.hasPendingReload());
  QCOMPARE(fields.reductionCB->currentIndex(), 2);

  // Editing one numeric field must delay reload and MUST NOT normalize simultaneously-true text flags.
  fields.redSB->setValue(-19);
  QCOMPARE(reloadSpy.count(), 0);
  QVERIFY(ui.hasPendingReload());
  {
    const auto afterEdit = settings->getParams(page).colorParams().blackWhiteOptions().segmenter();
    QVERIFY(afterEdit.enabled);
    QCOMPARE(afterEdit.noiseReduction, 9);
    QCOMPARE(afterEdit.redThresholdAdjustment, -19);
    QCOMPARE(afterEdit.greenThresholdAdjustment, 22);
    QCOMPARE(afterEdit.blueThresholdAdjustment, -33);
    QVERIFY(afterEdit.posterize);
    QVERIFY(afterEdit.kmeans);
    QCOMPARE(afterEdit.kmeansColors, 11);
    QVERIFY(!afterEdit.kmeansBlackFixed);
  }

  // Remaining spinboxes also trigger delayed reload only.
  fields.noiseSB->setValue(14);
  fields.greenSB->setValue(-25);
  fields.blueSB->setValue(31);
  fields.kmeansSB->setValue(7);
  QCOMPARE(reloadSpy.count(), 0);
  QVERIFY(ui.hasPendingReload());

  // Single clicks and combo changes emit reloadRequested exactly once (no double recomputation).
  fields.fixBlackCB->click();
  QCOMPARE(reloadSpy.count(), 1);
  QVERIFY(!ui.hasPendingReload());

  fields.reductionCB->setCurrentIndex(1);  // Posterize
  QCOMPARE(reloadSpy.count(), 2);
  fields.reductionCB->setCurrentIndex(0);  // None
  QCOMPARE(reloadSpy.count(), 3);
  fields.reductionCB->setCurrentIndex(2);  // K-means
  QCOMPARE(reloadSpy.count(), 4);

  // Disabling color segmentation emits reloadRequested once and preserves all 8 other values across reopen.
  fields.segCB->click();
  QCOMPARE(reloadSpy.count(), 5);
  QVERIFY(!ui.hasPendingReload());
  {
    const auto disabled = settings->getParams(page).colorParams().blackWhiteOptions().segmenter();
    QVERIFY(!disabled.enabled);
    QCOMPARE(disabled.noiseReduction, 14);
    QCOMPARE(disabled.redThresholdAdjustment, -19);
    QCOMPARE(disabled.greenThresholdAdjustment, -25);
    QCOMPARE(disabled.blueThresholdAdjustment, 31);
    QVERIFY(!disabled.posterize);
    QVERIFY(disabled.kmeans);
    QCOMPARE(disabled.kmeansColors, 7);
    QVERIFY(disabled.kmeansBlackFixed);
  }

  ui.preUpdateUI(page);
  QCOMPARE(reloadSpy.count(), 5);
  QVERIFY(!fields.segCB->isChecked());
  QCOMPARE(fields.noiseSB->value(), 14);
  QCOMPARE(fields.redSB->value(), -19);
  QCOMPARE(fields.greenSB->value(), -25);
  QCOMPARE(fields.blueSB->value(), 31);
  QCOMPARE(fields.kmeansSB->value(), 7);
  QVERIFY(fields.fixBlackCB->isChecked());
  QCOMPARE(fields.reductionCB->currentIndex(), 2);
}

void TestOutputQt::testOptionsWidgetSignalsNullIndexImmediateSwitchAndPostDeskew() {
  auto settings = std::make_shared<Settings>();
  auto procOpts = std::make_shared<ProcessingOptions>();
  const PageId page(ImageId(QStringLiteral("opts.png")));
  OptionsWidget widget(settings, procOpts, PageSelectionAccessor(nullptr), std::make_shared<LastImageViewTab>());
  widget.preUpdateUI(page);

  auto* methodBox = widget.findChild<QComboBox*>(QStringLiteral("thresholdMethodBox"));
  auto* coef = widget.findChild<QDoubleSpinBox*>("methodCoef");
  QVERIFY(methodBox && coef);
  QCOMPARE(methodBox->count(), int(BlackWhiteOptions::METHOD_COUNT));

  int reloadCount = 0;
  QObject::connect(&widget, &FilterOptionsWidget::reloadRequested, [&reloadCount]() { ++reloadCount; });

  methodBox->setCurrentIndex(-1);
  QCOMPARE(reloadCount, 0);
  auto* dimming = widget.findChild<QDoubleSpinBox*>(QStringLiteral("coloredDimmingSB"));
  QVERIFY(dimming != nullptr);
  dimming->setValue(0.5);
  QVERIFY(widget.m_delayedReloadRequest.isActive());

  const int wolfIdx = methodBox->findData(int(T_WOLF));
  QVERIFY(wolfIdx >= 0);
  methodBox->setCurrentIndex(wolfIdx);
  QVERIFY(!coef->isHidden());
  QCOMPARE(settings->getParams(page).colorParams().blackWhiteOptions().getBinarizationMethod(), T_WOLF);
  QCOMPARE(reloadCount, 1);
  QVERIFY(!widget.m_delayedReloadRequest.isActive());

  // P8-14: ColorParams with non-default chromaGrayLimit/wienerWindowSize updated during tabChanged must not trigger
  // extra reloads.
  ColorParams customColor = settings->getParams(page).colorParams();
  ColorCommonOptions common = customColor.colorCommonOptions();
  common.setChromaGrayLimit(12);
  common.setWienerCoef(0.4);
  common.setWienerWindowSize(7);
  customColor.setColorCommonOptions(common);
  settings->setColorParams(page, customColor);
  widget.preUpdateUI(page);
  reloadCount = 0;
  widget.tabChanged(TAB_OUTPUT);
  QVERIFY(!widget.m_delayedReloadRequest.isActive());
  QCOMPARE(reloadCount, 0);

  // P8-16: Switching AUTO -> MANUAL with active needPostDeskew and matching curves must reload.
  DewarpingOptions savedDewarp(AUTO, true);
  DewarpingOptions currentDewarp(MANUAL, true);
  dewarping::DistortionModel model;
  model.setTopCurve(dewarping::Curve(std::vector<QPointF>{QPointF(0, 10), QPointF(100, 10)}));
  model.setBottomCurve(dewarping::Curve(std::vector<QPointF>{QPointF(0, 90), QPointF(100, 90)}));

  settings->setDewarpingOptions(page, currentDewarp);
  settings->setDistortionModel(page, model);
  const ImageTransformation xform(QRectF(0, 0, 100, 100), Dpi(300, 300));
  Params rendered(Dpi(300, 300), customColor, SplittingOptions(), PictureShapeOptions(), model, DepthPerception(2.0),
                  savedDewarp, 1.0);
  rendered.setBlackOnWhite(false);
  OutputImageParams savedImgParams(QSize(100, 100), QRect(0, 0, 100, 100), xform, rendered, OutputProcessingParams());
  settings->setOutputParams(
      page, OutputParams(savedImgParams, OutputFileParams(), OutputFileParams(), OutputFileParams(), OutputFileParams(),
                         OutputFileParams(), OutputFileParams(), OutputFileParams(), ZoneSet(), ZoneSet()));
  widget.preUpdateUI(page);
  reloadCount = 0;
  widget.reloadIfNecessary();
  QCOMPARE(reloadCount, 1);
}

void TestOutputQt::testDpiAndDespecklePanels() {
  DpiPanel dpi;
  QSignalSpy dpiEdits(&dpi, &DpiPanel::edited);
  dpi.load(Dpi(600, 600));
  QCOMPARE(dpi.value(), Dpi(600, 600));
  QVERIFY(dpiEdits.isEmpty());

  auto* selector = dpi.findChild<QComboBox*>(QStringLiteral("dpiSelector"));
  QVERIFY(selector != nullptr);
  QCOMPARE(selector->currentText(), QStringLiteral("600 dpi"));
  selector->setEditText(QStringLiteral("400"));
  emit selector->lineEdit()->editingFinished();
  QCOMPARE(dpi.value(), Dpi(400, 400));
  QCOMPARE(dpiEdits.count(), 1);
  QCOMPARE(dpiEdits[0][0].value<Dpi>(), Dpi(400, 400));

  // Unchanged edit does not re-emit.
  emit selector->lineEdit()->editingFinished();
  QCOMPARE(dpiEdits.count(), 1);

  dpi.setProfileMode();
  QVERIFY(selector->toolTip().contains(QStringLiteral("72")));

  DespecklePanel despeckle;
  auto* check = despeckle.findChild<QCheckBox*>(QStringLiteral("despeckleCB"));
  auto* slider = despeckle.findChild<QSlider*>(QStringLiteral("despeckleSlider"));
  auto* valueLabel = despeckle.findChild<QLabel*>(QStringLiteral("despeckleValueLabel"));
  QVERIFY(check && slider && valueLabel);
  QCOMPARE(slider->minimum(), OutputOptions::MIN_UI_DESPECKLE_TENTHS);
  QCOMPARE(slider->maximum(), OutputOptions::MAX_UI_DESPECKLE_TENTHS);
  QCOMPARE(slider->singleStep(), OutputOptions::UI_DESPECKLE_STEP_TENTHS);
  QCOMPARE(slider->pageStep(), 5);

  QSignalSpy despeckleEdits(&despeckle, &DespecklePanel::edited);
  despeckle.load(0.0);
  QVERIFY(despeckleEdits.isEmpty());
  QVERIFY(!check->isChecked());
  QVERIFY(!slider->isEnabled());
  QVERIFY(!valueLabel->isEnabled());
  QCOMPARE(despeckle.value(), 0.0);

  despeckle.load(0.5);
  QVERIFY(despeckleEdits.isEmpty());
  QVERIFY(check->isChecked());
  QVERIFY(slider->isEnabled());
  QCOMPARE(slider->value(), OutputOptions::MIN_UI_DESPECKLE_TENTHS);
  QCOMPARE(despeckle.value(), 0.5);

  despeckle.load(0.6);
  QVERIFY(despeckleEdits.isEmpty());
  QCOMPARE(slider->value(), 6);
  QCOMPARE(despeckle.value(), 0.6);

  despeckle.load(2.5);
  QVERIFY(despeckleEdits.isEmpty());
  QVERIFY(check->isChecked());
  QVERIFY(slider->isEnabled());
  QCOMPARE(slider->value(), 25);
  QCOMPARE(despeckle.value(), 2.5);

  despeckle.load(3.5);
  QVERIFY(despeckleEdits.isEmpty());
  QCOMPARE(slider->value(), OutputOptions::MAX_UI_DESPECKLE_TENTHS);
  QCOMPARE(despeckle.value(), 3.5);

  slider->setValue(18);
  QCOMPARE(despeckleEdits.count(), 1);
  QCOMPARE(despeckleEdits[0][0].toDouble(), 1.8);
  QCOMPARE(despeckleEdits[0][1].toBool(), true);
  QCOMPARE(despeckle.value(), 1.8);

  check->click();
  QVERIFY(!slider->isEnabled());
  QCOMPARE(despeckle.value(), 0.0);
  QCOMPARE(despeckleEdits.count(), 2);
  QCOMPARE(despeckleEdits[1][0].toDouble(), 0.0);
  QCOMPARE(despeckleEdits[1][1].toBool(), false);

  despeckle.setProfileMode();
  QCOMPARE(slider->minimum(), OutputOptions::MIN_UI_DESPECKLE_TENTHS);
  QCOMPARE(slider->maximum(), OutputOptions::MAX_UI_DESPECKLE_TENTHS);
  QCOMPARE(slider->singleStep(), OutputOptions::UI_DESPECKLE_STEP_TENTHS);
  QCOMPARE(slider->pageStep(), 5);

  despeckleEdits.clear();
  despeckle.load(0.0);
  QVERIFY(despeckleEdits.isEmpty());
  QVERIFY(!check->isChecked());
  QVERIFY(!slider->isEnabled());
  QCOMPARE(despeckle.value(), 0.0);

  despeckle.load(0.5);
  QVERIFY(despeckleEdits.isEmpty());
  QVERIFY(check->isChecked());
  QCOMPARE(slider->value(), OutputOptions::MIN_UI_DESPECKLE_TENTHS);
  QCOMPARE(despeckle.value(), 0.5);

  despeckle.load(3.5);
  QVERIFY(despeckleEdits.isEmpty());
  QVERIFY(check->isChecked());
  QCOMPARE(slider->value(), OutputOptions::MAX_UI_DESPECKLE_TENTHS);
  QCOMPARE(despeckle.value(), 3.5);
}

void TestOutputQt::testDeferredOrigPreviewAndDespeckleState() {
  filter_ui_checks::OnePageProject one(mixedModeStartValues());
  QVERIFY(one.isValid());
  const PageInfo page = one.page(PAGE_VIEW);
  const int filterIdx = one.project.stages->outputFilterIdx();

  // 1. On TAB_OUTPUT (default), DewarpingView and PictureZoneEditor defer their orig preview
  //    and DespeckleView defers building DespeckleState until their tabs are opened.
  {
    filter_ui_checks::RecordingUi ui;
    QVERIFY(filter_ui_checks::showPage(one, page, filterIdx, ui));
    auto* const tabs = dynamic_cast<TabbedImageView*>(ui.imageWidget.get());
    QVERIFY(tabs != nullptr);
    auto* const outputView = dynamic_cast<ImageView*>(tabs->widget(OUTPUT_TAB));
    auto* const pictureZones = dynamic_cast<PictureZoneEditor*>(tabs->widget(PICTURE_ZONES_TAB));
    auto* const fillZones = dynamic_cast<FillZoneEditor*>(tabs->widget(FILL_ZONES_TAB));
    auto* const dewarping = dynamic_cast<DewarpingView*>(tabs->widget(DEWARPING_TAB));
    auto* const despeckling = dynamic_cast<DespeckleView*>(tabs->widget(DESPECKLING_TAB));
    QVERIFY(outputView && pictureZones && fillZones && dewarping && despeckling);

    QVERIFY(!outputView->downscaledPixmap().isNull());
    QVERIFY(!fillZones->downscaledPixmap().isNull());
    QVERIFY(pictureZones->downscaledPixmap().isNull());
    QVERIFY(dewarping->downscaledPixmap().isNull());
    QCOMPARE(despeckling->currentIndex(), 0);

    // Switching to Picture Zones builds the downscaled orig preview once in the background
    // and shares the resulting QPixmap with DewarpingView.
    tabs->setCurrentIndex(PICTURE_ZONES_TAB);
    QTRY_VERIFY_WITH_TIMEOUT(!pictureZones->downscaledPixmap().isNull(), 5000);
    QVERIFY(!dewarping->downscaledPixmap().isNull());
    QCOMPARE(pictureZones->downscaledPixmap().cacheKey(), dewarping->downscaledPixmap().cacheKey());

    // Switching to Despeckling builds DespeckleState + visualization asynchronously,
    // and slider changes continue to work afterwards.
    tabs->show();
    tabs->setCurrentIndex(DESPECKLING_TAB);
    QTRY_VERIFY_WITH_TIMEOUT(despeckling->currentIndex() > 0, 5000);
    bool handled = false;
    despeckling->despeckleLevelChanged(2.0, &handled);
    QVERIFY(handled);
    QTRY_VERIFY_WITH_TIMEOUT(despeckling->currentIndex() > 0, 5000);
  }

  // 2. When TAB_DEWARPING or TAB_DESPECKLING was the last active tab, its data is prepared eagerly.
  {
    one.project.stages->outputFilter()->lastTab()->set(TAB_DEWARPING);
    filter_ui_checks::RecordingUi ui;
    QVERIFY(filter_ui_checks::showPage(one, page, filterIdx, ui));
    auto* const tabs = dynamic_cast<TabbedImageView*>(ui.imageWidget.get());
    QVERIFY(tabs != nullptr);
    auto* const dewarping = dynamic_cast<DewarpingView*>(tabs->widget(DEWARPING_TAB));
    auto* const pictureZones = dynamic_cast<PictureZoneEditor*>(tabs->widget(PICTURE_ZONES_TAB));
    QVERIFY(dewarping && pictureZones);
    QVERIFY(!dewarping->downscaledPixmap().isNull());
    QVERIFY(!pictureZones->downscaledPixmap().isNull());
  }

  {
    one.project.stages->outputFilter()->lastTab()->set(TAB_DESPECKLING);
    filter_ui_checks::RecordingUi ui;
    QVERIFY(filter_ui_checks::showPage(one, page, filterIdx, ui));
    auto* const tabs = dynamic_cast<TabbedImageView*>(ui.imageWidget.get());
    QVERIFY(tabs != nullptr);
    auto* const despeckling = dynamic_cast<DespeckleView*>(tabs->widget(DESPECKLING_TAB));
    QVERIFY(despeckling != nullptr);
    QVERIFY(despeckling->currentIndex() > 0);
  }

  // 3. Destroying TabbedImageView immediately after triggering deferred work must cancel cleanly.
  {
    one.project.stages->outputFilter()->lastTab()->set(TAB_OUTPUT);
    filter_ui_checks::RecordingUi ui;
    QVERIFY(filter_ui_checks::showPage(one, page, filterIdx, ui));
    auto* const tabs = dynamic_cast<TabbedImageView*>(ui.imageWidget.get());
    QVERIFY(tabs != nullptr);
    tabs->setCurrentIndex(DEWARPING_TAB);
    tabs->setCurrentIndex(DESPECKLING_TAB);
    ui.imageWidget.reset();
    QCoreApplication::processEvents();
  }
}

void TestOutputQt::testPanelSignalConnections() {
  // OcrPanel: currentIndexChanged emits optionsChanged and updates the stored page layout.
  {
    OcrPanel ocr;
    QSignalSpy changes(&ocr, &OcrPanel::optionsChanged);
    auto* layoutBox = ocr.findChild<QComboBox*>();
    QVERIFY(layoutBox != nullptr);
    QVERIFY(layoutBox->count() >= 2);
    const int initialIndex = layoutBox->currentIndex();
    const int nextIndex = (initialIndex + 1) % layoutBox->count();
    layoutBox->setCurrentIndex(nextIndex);
    QCOMPARE(changes.count(), 1);
    QCOMPARE(ocr.pageLayout(), layoutBox->itemData(nextIndex).toInt());
    ProcessingOptions::Ocr stored;
    ocr.storeOptions(stored);
    QCOMPARE(stored.pageLayout, ocr.pageLayout());
  }

  // PdfCompressionPanel: combo index and quality spinbox changes emit compressionChanged once each.
  {
    PdfCompressionPanel pdf;
    QSignalSpy changes(&pdf, &PdfCompressionPanel::compressionChanged);
    ProcessingOptions::Pdf opts;
    opts.colorCompression = PdfCompression::DEFLATE;
    opts.colorQuality = 70;
    opts.paletteCompression = PdfCompression::NONE;
    opts.paletteQuality = 65;
    opts.bitonalCompression = PdfCompression::CCITT_G4;
    opts.backgroundScale = 1;
    pdf.setOptions(opts);
    QCOMPARE(changes.count(), 0);
    QVERIFY(!pdf.colorQualityBox()->isEnabled());
    QVERIFY(!pdf.paletteQualityBox()->isEnabled());

    const int jpegColorIdx = pdf.colorCompressionBox()->findData(static_cast<int>(PdfCompression::JPEG));
    QVERIFY(jpegColorIdx >= 0);
    pdf.colorCompressionBox()->setCurrentIndex(jpegColorIdx);
    QCOMPARE(changes.count(), 1);
    QVERIFY(pdf.colorQualityBox()->isEnabled());

    pdf.colorQualityBox()->setValue(82);
    QCOMPARE(changes.count(), 2);

    const int jp2PaletteIdx = pdf.paletteCompressionBox()->findData(static_cast<int>(PdfCompression::JPEG2000));
    QVERIFY(jp2PaletteIdx >= 0);
    pdf.paletteCompressionBox()->setCurrentIndex(jp2PaletteIdx);
    QCOMPARE(changes.count(), 3);
    QVERIFY(pdf.paletteQualityBox()->isEnabled());

    pdf.paletteQualityBox()->setValue(91);
    QCOMPARE(changes.count(), 4);

    const int jbig2Idx = pdf.bitonalCompressionBox()->findData(static_cast<int>(PdfCompression::JBIG2));
    QVERIFY(jbig2Idx >= 0);
    pdf.bitonalCompressionBox()->setCurrentIndex(jbig2Idx);
    QCOMPARE(changes.count(), 5);

    const auto boxes = pdf.findChildren<QComboBox*>();
    QCOMPARE(boxes.size(), 4);
    QComboBox* backgroundScaleBox = nullptr;
    for (QComboBox* box : boxes) {
      if ((box != pdf.colorCompressionBox()) && (box != pdf.paletteCompressionBox())
          && (box != pdf.bitonalCompressionBox())) {
        backgroundScaleBox = box;
      }
    }
    QVERIFY(backgroundScaleBox != nullptr);
    const int halfScaleIdx = backgroundScaleBox->findData(2);
    QVERIFY(halfScaleIdx >= 0);
    backgroundScaleBox->setCurrentIndex(halfScaleIdx);
    QCOMPARE(changes.count(), 6);

    ProcessingOptions::Pdf stored;
    pdf.storeOptions(stored);
    QCOMPARE(stored.colorCompression, PdfCompression::JPEG);
    QCOMPARE(stored.colorQuality, 82);
    QCOMPARE(stored.paletteCompression, PdfCompression::JPEG2000);
    QCOMPARE(stored.paletteQuality, 91);
    QCOMPARE(stored.bitonalCompression, PdfCompression::JBIG2);
    QCOMPARE(stored.backgroundScale, 2);
  }

  // TiffCompressionPanel: combo changes emit compressionChanged(false), quality emits compressionChanged(true).
  {
    TiffCompressionPanel tiff;
    QSignalSpy changes(&tiff, &TiffCompressionPanel::compressionChanged);
    TiffWriter::Compression opts;
    opts.color = COMPRESSION_DEFLATE;
    opts.jpegQuality = 75;
    opts.palette = COMPRESSION_NONE;
    opts.bw = COMPRESSION_CCITTFAX4;
    tiff.setCompression(opts);
    QCOMPARE(changes.count(), 0);

    const auto boxes = tiff.findChildren<QComboBox*>();
    auto* qualityBox = tiff.findChild<QSpinBox*>();
    QCOMPARE(boxes.size(), 3);
    QVERIFY(qualityBox != nullptr);
    QVERIFY(!qualityBox->isEnabled());

    // Color combo: switch to JPEG, enabling the quality spinbox.
    const int jpegIdx = boxes[0]->findData(COMPRESSION_JPEG);
    QVERIFY(jpegIdx >= 0);
    boxes[0]->setCurrentIndex(jpegIdx);
    QCOMPARE(changes.count(), 1);
    QCOMPARE(changes.at(0).at(0).toBool(), false);
    QVERIFY(qualityBox->isEnabled());

    // Palette combo: switch to Deflate.
    const int deflateIdx = boxes[1]->findData(COMPRESSION_DEFLATE);
    QVERIFY(deflateIdx >= 0);
    boxes[1]->setCurrentIndex(deflateIdx);
    QCOMPARE(changes.count(), 2);
    QCOMPARE(changes.at(1).at(0).toBool(), false);

    // B/W combo: switch to LZW.
    const int lzwIdx = boxes[2]->findData(COMPRESSION_LZW);
    QVERIFY(lzwIdx >= 0);
    boxes[2]->setCurrentIndex(lzwIdx);
    QCOMPARE(changes.count(), 3);
    QCOMPARE(changes.at(2).at(0).toBool(), false);

    // Quality spinbox: emit compressionChanged(true).
    qualityBox->setValue(88);
    QCOMPARE(changes.count(), 4);
    QCOMPARE(changes.at(3).at(0).toBool(), true);

    const TiffWriter::Compression stored = tiff.compression();
    QCOMPARE(stored.color, COMPRESSION_JPEG);
    QCOMPARE(stored.jpegQuality, 88);
    QCOMPARE(stored.palette, COMPRESSION_DEFLATE);
    QCOMPARE(stored.bw, COMPRESSION_LZW);
  }

  // PageScopeGroupBox: switching radio buttons emits scopeChanged once per newly checked option.
  {
    struct StubProvider : public PageSelectionProvider {
      PageSequence pages;
      explicit StubProvider(PageSequence seq) : pages(std::move(seq)) {}
      PageSequence allPages() const override { return pages; }
      std::set<PageId> selectedPages() const override { return {}; }
    };

    std::vector<ImageInfo> infos;
    for (int i = 0; i < 3; ++i) {
      infos.emplace_back(ImageId(QStringLiteral("scope_sig_%1.png").arg(i)),
                         ImageMetadata(QSize(200, 300), Dpi(300, 300)), 1, false, false);
    }
    const auto projectPages = std::make_shared<ProjectPages>(infos, Qt::LeftToRight);
    const PageSequence seq = projectPages->toPageSequence(PAGE_VIEW);
    const PageSelectionAccessor accessor(std::make_shared<StubProvider>(seq));

    PageScopeGroupBox group;
    group.setPages(seq.pageAt(0).id(), accessor);
    QSignalSpy changes(&group, &PageScopeGroupBox::scopeChanged);
    const auto radios = group.findChildren<QRadioButton*>();
    QVERIFY(radios.size() >= 2);
    QVERIFY(radios[0]->isChecked());

    radios[1]->setChecked(true);
    QCOMPARE(changes.count(), 1);
    QVERIFY(group.isAllPages());
    QCOMPARE(group.pages().size(), size_t(3));

    // Re-setting the already checked radio button must not emit scopeChanged again.
    radios[1]->setChecked(true);
    QCOMPARE(changes.count(), 1);

    radios[0]->setChecked(true);
    QCOMPARE(changes.count(), 2);
    QVERIFY(group.isThisPageOnly());
  }
}
