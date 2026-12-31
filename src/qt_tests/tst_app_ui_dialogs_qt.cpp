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
#include <QScopeGuard>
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

namespace {
auto restoreProfilesOnExit(const QString& first, const QString& second) {
  const QString previous = DefaultParamsProvider::getInstance().getProfileName();
  return qScopeGuard([previous, first, second] {
    DefaultParamsProfileManager mgr;
    mgr.deleteProfile(first);
    mgr.deleteProfile(second);
    auto restored = (previous == QLatin1String("Minimal"))   ? mgr.createMinimalProfile()
                    : (previous == QLatin1String("Default")) ? mgr.createDefaultProfile()
                                                             : mgr.readProfile(previous);
    if (restored) {
      DefaultParamsProvider::getInstance().setProfile(std::move(restored), previous);
    } else {
      DefaultParamsProvider::getInstance().setProfile(mgr.createDefaultProfile(), QStringLiteral("Default"));
    }
    ApplicationSettings::getInstance().set(ApplicationSettings::CurrentProfile,
                                           previous.isEmpty() ? QStringLiteral("Default") : previous);
  });
}

void confirmActiveMessageBox() {
  if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
    box->button(QMessageBox::Yes)->click();
  }
}
}  // namespace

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
  const QString testProfile = QStringLiteral("st_pilot_seg_%1").arg(QCoreApplication::applicationPid());
  const QString bothFlagsProfile = QStringLiteral("st_pilot_seg_both_%1").arg(QCoreApplication::applicationPid());

  const auto guard = restoreProfilesOnExit(testProfile, bothFlagsProfile);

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
  const QString testProfile = QStringLiteral("st_five_stages_%1").arg(QCoreApplication::applicationPid());
  const QString exactProfile = QStringLiteral("st_exact_len_%1").arg(QCoreApplication::applicationPid());

  const auto guard = restoreProfilesOnExit(testProfile, exactProfile);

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
  const QString profileA = QStringLiteral("st_despeckle_a_%1").arg(QCoreApplication::applicationPid());
  const QString profileB = QStringLiteral("st_despeckle_b_%1").arg(QCoreApplication::applicationPid());

  const auto guard = restoreProfilesOnExit(profileA, profileB);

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

void TestAppUiQt::testDefaultParamsDialogRejectsReservedSourceProfileName() {
  DefaultParamsProfileManager mgr;
  const QString previous = DefaultParamsProvider::getInstance().getProfileName();
  const auto cleanup = qScopeGuard([&] {
    mgr.deleteProfile(QStringLiteral("Source"));
    mgr.deleteProfile(QStringLiteral("source"));
    auto restored = (previous == QLatin1String("Minimal"))   ? mgr.createMinimalProfile()
                    : (previous == QLatin1String("Default")) ? mgr.createDefaultProfile()
                                                             : mgr.readProfile(previous);
    if (restored) {
      DefaultParamsProvider::getInstance().setProfile(std::move(restored), previous);
    } else {
      DefaultParamsProvider::getInstance().setProfile(mgr.createDefaultProfile(), QStringLiteral("Default"));
    }
    ApplicationSettings::getInstance().set(ApplicationSettings::CurrentProfile,
                                           previous.isEmpty() ? QStringLiteral("Default") : previous);
  });

  // Clean slate for the test-mode profile directory only.
  mgr.deleteProfile(QStringLiteral("Source"));
  mgr.deleteProfile(QStringLiteral("source"));

  for (const QString& attempt : {QStringLiteral("Source"), QStringLiteral("source")}) {
    DefaultParamsDialog dialog;
    auto* profileCB = dialog.findChild<QComboBox*>(QStringLiteral("profileCB"));
    auto* saveBtn = dialog.findChild<QPushButton*>(QStringLiteral("profileSaveButton"));
    QVERIFY(profileCB && saveBtn);

    const int defaultIdx = profileCB->findData(QStringLiteral("Default"));
    const int customIdx = profileCB->findData(QStringLiteral("Custom"));
    QVERIFY(defaultIdx >= 0 && customIdx >= 0);
    profileCB->setCurrentIndex(defaultIdx);
    profileCB->setCurrentIndex(customIdx);
    profileCB->setEditText(attempt);

    bool conflictShown = false;
    QTimer::singleShot(0, &dialog, [&conflictShown] {
      if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
        conflictShown = box->text().contains(QStringLiteral("default profile name"));
        box->accept();
      }
    });

    saveBtn->click();
    dialog.reject();

    QVERIFY2(conflictShown, qPrintable(QStringLiteral("Expected conflict dialog for '%1'").arg(attempt)));
    QVERIFY2(mgr.readProfile(attempt) == nullptr,
             qPrintable(QStringLiteral("Profile '%1' should not have been created").arg(attempt)));
  }
}
