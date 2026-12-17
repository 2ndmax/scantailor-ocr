// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "tst_core_qt.h"

#include <ApplicationSettings.h>
#include <BackgroundExecutor.h>
#include <ColorScheme.h>
#include <ColorSchemeManager.h>
#include <Dpi.h>
#include <Dpm.h>
#include <ErrorWidget.h>
#include <HqImageCache.h>
#include <IconPack.h>
#include <IconProvider.h>
#include <ImagePresentation.h>
#include <ImageTransformation.h>
#include <ImageViewBase.h>
#include <ImageViewCoordMapper.h>
#include <ImageViewInfoListener.h>
#include <OutOfMemoryHandler.h>
#include <PageSelectionAccessor.h>
#include <ProcessingController.h>
#include <ProjectReader.h>
#include <SmartFilenameOrdering.h>
#include <ThumbnailPixmapCache.h>
#include <Units.h>
#include <dewarping/Curve.h>
#include <dewarping/DistortionModel.h>
#include <filters/output/LastImageViewTab.h>
#include <filters/output/Settings.h>
#include <filters/output/ui/OptionsWidget.h>
#include <filters/page_split/Filter.h>
#include <filters/page_split/PageLayout.h>
#include <filters/page_split/ui/Thumbnail.h>
#include <foundation/Utils.h>

#include <ConnectionManager.h>
#include <QCheckBox>
#include <QComboBox>
#include <QDomDocument>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QLineEdit>
#include <QPainter>
#include <QPointer>
#include <QSignalSpy>
#include <QSpinBox>
#include <QStack>
#include <QStackedWidget>
#include <QString>
#include <QTemporaryDir>
#include <QtTest/QtTest>
#include <memory>
#include <stdexcept>
#include <vector>

#include "app/MainWindow.h"
#include "app/OutOfMemoryDialog.h"
#include "filter_ui_checks.h"
#include "tst_project_xml.h"

void TestCoreQt::testNestedUiRefresh() {
  QSpinBox field;
  QSignalSpy observer(&field, &QSpinBox::valueChanged);
  int edits = 0;
  auto onEdit = [&] { ++edits; };
  std::function<void()> setup;
  ConnectionManager links([&] { setup(); });
  setup = [&] { links.bind(&field, &QSpinBox::valueChanged, this, onEdit); };
  setup();
  for (int page = 0; page < 3; ++page) {
    {
      auto outer = links.block();
      {
        auto inner = links.block();
        field.stepUp();
      }
      field.stepUp();
    }
    QCOMPARE(edits, page);
    field.stepUp();
    QCOMPARE(edits, page + 1);
  }
  QCOMPARE(observer.count(), 9);
}

void TestCoreQt::testUnitsToString() {
  QCOMPARE(unitsToString(PIXELS), QString("px"));
  QCOMPARE(unitsToString(MILLIMETRES), QString("mm"));
  QCOMPARE(unitsToString(CENTIMETRES), QString("cm"));
  QCOMPARE(unitsToString(INCHES), QString("in"));
}

void TestCoreQt::testUnitsFromString() {
  QCOMPARE(unitsFromString(QString("px")), PIXELS);
  QCOMPARE(unitsFromString(QString("mm")), MILLIMETRES);
  QCOMPARE(unitsFromString(QString("cm")), CENTIMETRES);
  QCOMPARE(unitsFromString(QString("in")), INCHES);
  QCOMPARE(unitsFromString(QString("unknown")), MILLIMETRES);
}

void TestCoreQt::testUnitsToLocalizedString() {
  QString px = unitsToLocalizedString(PIXELS);
  QString mm = unitsToLocalizedString(MILLIMETRES);
  QVERIFY(!px.isEmpty());
  QVERIFY(!mm.isEmpty());
}

void TestCoreQt::testUtilsDoubleToString() {
  QCOMPARE(foundation::Utils::doubleToString(0.0), QString("0"));
  QVERIFY(foundation::Utils::doubleToString(123.456).contains("123"));
  QVERIFY(foundation::Utils::doubleToString(-42.5).startsWith("-"));
  // Read back unchanged, as the project file needs it (0.1 * 12 is 1.2000000000000002).
  for (const double value : {0.1 * 12, 0.1 * 3, 1.0 / 3.0, 1e-300}) {
    QCOMPARE(foundation::Utils::doubleToString(value).toDouble(), value);
  }
}

void TestCoreQt::testSmartFilenameOrdering() {
  const SmartFilenameOrdering less;
  const QFileInfo a("/etc/1.png");
  const QFileInfo b("/etc/2.png");
  QVERIFY(less(a, b));
  QVERIFY(!less(b, a));
  QVERIFY(!less(a, a));

  const QFileInfo c("/etc/a_0002.png");
  const QFileInfo d("/etc/a_1.png");
  QVERIFY(less(d, c));
}

void TestCoreQt::testPageSplitKeepsLayoutTypeWithoutParams() {
  // A page type chosen for a page that wasn't processed yet has no split line (params).
  // It must still be saved.
  const auto makePageSplitEl = [](QDomDocument& doc, const QString& imageId) {
    QDomElement pageSplitEl = doc.createElement("page-split");
    pageSplitEl.setAttribute("defaultLayoutType", "auto-detect");
    QDomElement imageEl = doc.createElement("image");
    imageEl.setAttribute("id", imageId);
    imageEl.setAttribute("layoutType", "single-uncut");
    pageSplitEl.appendChild(imageEl);
    return pageSplitEl;
  };
  const auto makeFilter
      = [](const ProjectReader& reader) { return std::make_shared<page_split::Filter>(reader.pages()); };

  const QDomElement savedEl
      = ProjectXml::saveAndReload("page-split", makePageSplitEl, makeFilter).firstChildElement("image");
  QVERIFY(!savedEl.isNull());
  QCOMPARE(savedEl.attribute("layoutType"), QString("single-uncut"));
}

void TestCoreQt::testOutputDisplayKeepsColorEqualization() {
  // Showing a page in mixed mode must not change its color setting; it only doesn't apply while
  // the black and white equalization is off.
  auto settings = std::make_shared<output::Settings>();
  const PageId page(ImageId("page.png"));
  output::ColorParams colorParams;
  colorParams.setColorMode(output::MIXED);
  output::BlackWhiteOptions blackWhiteOptions(colorParams.blackWhiteOptions());
  blackWhiteOptions.setNormalizeIllumination(false);
  colorParams.setBlackWhiteOptions(blackWhiteOptions);
  output::ColorCommonOptions colorCommonOptions(colorParams.colorCommonOptions());
  colorCommonOptions.setNormalizeIllumination(true);
  colorParams.setColorCommonOptions(colorCommonOptions);
  settings->setColorParams(page, colorParams);

  output::OptionsWidget widget(settings, std::make_shared<ProcessingOptions>(), PageSelectionAccessor(nullptr),
                               std::make_shared<output::LastImageViewTab>());
  widget.preUpdateUI(page);

  QVERIFY(settings->getParams(page).colorParams().colorCommonOptions().normalizeIllumination());
  auto* colorCB = widget.findChild<QCheckBox*>("equalizeIlluminationColorCB");
  QVERIFY(colorCB != nullptr);
  QVERIFY(!colorCB->isChecked());
  QVERIFY(!colorCB->isEnabled());
}

void TestCoreQt::testOutputStrengthFieldSetsTheValueItsMethodReads() {
  // The field for the strength of the method shown changes what the method reads, the other value
  // stays.
  for (const output::BinarizationMethod method : {output::T_SAUVOLA, output::T_WOLF}) {
    auto settings = std::make_shared<output::Settings>();
    const PageId page(ImageId("page.png"));
    output::ColorParams colorParams;
    colorParams.setColorMode(output::BLACK_AND_WHITE);
    output::BlackWhiteOptions blackWhiteOptions(colorParams.blackWhiteOptions());
    blackWhiteOptions.setBinarizationMethod(method);
    auto setStrength = [&](const output::BinarizationMethod ofMethod, const double strength) {
      output::BlackWhiteOptions::MethodValues values = blackWhiteOptions.values(ofMethod);
      values.coef = strength;
      blackWhiteOptions.setValues(ofMethod, values);
    };
    setStrength(output::T_SAUVOLA, 0.11);
    setStrength(output::T_WOLF, 0.22);
    colorParams.setBlackWhiteOptions(blackWhiteOptions);
    settings->setColorParams(page, colorParams);

    output::OptionsWidget widget(settings, std::make_shared<ProcessingOptions>(), PageSelectionAccessor(nullptr),
                                 std::make_shared<output::LastImageViewTab>());
    widget.preUpdateUI(page);

    auto* methodPanels = widget.findChild<QStackedWidget*>("binarizationOptions");
    QVERIFY(methodPanels != nullptr);
    QCOMPARE(methodPanels->currentIndex(), static_cast<int>(method));
    QDoubleSpinBox* strengthField = nullptr;
    for (QDoubleSpinBox* field : methodPanels->currentWidget()->findChildren<QDoubleSpinBox*>()) {
      if (field->objectName().endsWith("coef", Qt::CaseInsensitive)) {
        strengthField = field;
      }
    }
    QVERIFY(strengthField != nullptr);

    strengthField->setValue(0.5);

    const output::BlackWhiteOptions result = settings->getParams(page).colorParams().blackWhiteOptions();
    QCOMPARE(result.values(output::T_SAUVOLA).coef, method == output::T_WOLF ? 0.11 : 0.5);
    QCOMPARE(result.values(output::T_WOLF).coef, method == output::T_WOLF ? 0.5 : 0.22);
  }
}

void TestCoreQt::testOutputMethodKeepsItsValuesWhenAnotherIsChosen() {
  auto settings = std::make_shared<output::Settings>();
  const PageId page(ImageId("page.png"));
  output::ColorParams colorParams;
  colorParams.setColorMode(output::BLACK_AND_WHITE);
  output::BlackWhiteOptions blackWhiteOptions(colorParams.blackWhiteOptions());
  blackWhiteOptions.setBinarizationMethod(output::T_GATOS);
  blackWhiteOptions.setValues(output::T_GATOS, {3, 0.25, 120});
  blackWhiteOptions.setLowerBound(10);
  colorParams.setBlackWhiteOptions(blackWhiteOptions);
  settings->setColorParams(page, colorParams);

  output::OptionsWidget widget(settings, std::make_shared<ProcessingOptions>(), PageSelectionAccessor(nullptr),
                               std::make_shared<output::LastImageViewTab>());
  widget.preUpdateUI(page);

  auto* methodBox = widget.findChild<QComboBox*>("thresholdMethodBox");
  auto* methodPanels = widget.findChild<QStackedWidget*>("binarizationOptions");
  auto* lowerBound = widget.findChild<QSpinBox*>("lowerBoundSB");
  QVERIFY(methodBox != nullptr);
  QVERIFY(methodPanels != nullptr);
  QVERIFY(lowerBound != nullptr);

  methodBox->setCurrentIndex(static_cast<int>(output::T_WOLF));
  auto* wolfWindowSize = methodPanels->widget(static_cast<int>(output::T_WOLF))->findChild<QSpinBox*>("windowSize");
  QVERIFY(wolfWindowSize != nullptr);
  QCOMPARE(wolfWindowSize->value(), output::BlackWhiteOptions::defaultValues(output::T_WOLF).windowSize);
  wolfWindowSize->setValue(77);
  // The bounds are the same for all methods.
  QCOMPARE(lowerBound->value(), 10);

  methodBox->setCurrentIndex(static_cast<int>(output::T_GATOS));
  const output::BlackWhiteOptions result = settings->getParams(page).colorParams().blackWhiteOptions();
  QCOMPARE(result.getBinarizationMethod(), output::T_GATOS);
  QCOMPARE(result.values().coef, 0.25);
  QCOMPARE(result.values().windowSize, 120);
  QCOMPARE(result.values(output::T_WOLF).windowSize, 77);
  QCOMPARE(result.getLowerBound(), 10);
}

void TestCoreQt::testOutputStrengthToolTipNamesTheDefaultOfItsMethod() {
  auto settings = std::make_shared<output::Settings>();
  output::OptionsWidget widget(settings, std::make_shared<ProcessingOptions>(), PageSelectionAccessor(nullptr),
                               std::make_shared<output::LastImageViewTab>());
  auto* methodPanels = widget.findChild<QStackedWidget*>("binarizationOptions");
  QVERIFY(methodPanels != nullptr);

  const struct {
    output::BinarizationMethod method;
    double defaultValue;
  } methods[]
      = {{output::T_SAUVOLA, 0.34}, {output::T_WOLF, 0.3},      {output::T_FOX, 0.3},       {output::T_WINDOW, 0.3},
         {output::T_BRADLEY, 0.34}, {output::T_GRAD, 0.3},      {output::T_EDGEPLUS, 0.34}, {output::T_BLURDIV, 0.34},
         {output::T_EDGEDIV, 0.34}, {output::T_GATOS, 0.2},     {output::T_NICK, 0.1},      {output::T_SINGH, 0.3},
         {output::T_ROBUST, 0.2},   {output::T_MULTISCALE, 0.2}};
  for (const auto& entry : methods) {
    QWidget* const panel = methodPanels->widget(static_cast<int>(entry.method));
    QVERIFY(panel != nullptr);
    QDoubleSpinBox* strengthField = nullptr;
    for (QDoubleSpinBox* field : panel->findChildren<QDoubleSpinBox*>()) {
      if (field->objectName().endsWith("coef", Qt::CaseInsensitive)) {
        strengthField = field;
      }
    }
    QVERIFY(strengthField != nullptr);
    QCOMPARE(strengthField->toolTip(),
             QString("Strength of the method. Default value is %1.").arg(QLocale().toString(entry.defaultValue)));
  }
}

void TestCoreQt::testOutputDpiChangeUpdatesDewarpingMode() {
  // A new resolution turns automatic dewarping with curves into manual; a later dewarping change
  // on the same page must keep that.
  auto settings = std::make_shared<output::Settings>();
  const PageId page(ImageId("page.png"));
  dewarping::DistortionModel model;
  model.setTopCurve(dewarping::Curve(std::vector<QPointF>{QPointF(0, 0), QPointF(100, 0)}));
  model.setBottomCurve(dewarping::Curve(std::vector<QPointF>{QPointF(0, 100), QPointF(100, 100)}));
  QVERIFY(model.isValid());
  settings->setDistortionModel(page, model);
  settings->setDewarpingOptions(page, output::DewarpingOptions(output::AUTO));

  output::OptionsWidget widget(settings, std::make_shared<ProcessingOptions>(), PageSelectionAccessor(nullptr),
                               std::make_shared<output::LastImageViewTab>());
  widget.preUpdateUI(page);

  auto* dpiSelector = widget.findChild<QComboBox*>("dpiSelector");
  QVERIFY(dpiSelector != nullptr);
  dpiSelector->setEditText("300");
  emit dpiSelector->lineEdit()->editingFinished();
  QCOMPARE(settings->getParams(page).outputDpi(), Dpi(300, 300));
  QCOMPARE(settings->getParams(page).dewarpingOptions().dewarpingMode(), output::MANUAL);

  auto* evenOutCB = widget.findChild<QCheckBox*>("evenOutLetterWidthsCB");
  QVERIFY(evenOutCB != nullptr);
  evenOutCB->click();
  QCOMPARE(settings->getParams(page).dewarpingOptions().dewarpingMode(), output::MANUAL);
}

void TestCoreQt::testOutputDpiChangeKeepsTheMethodOfAPageWithoutAModel() {
  // A method that found nothing stores a flat stand-in model, which is valid but no curves found.
  for (const output::DewarpingMode mode : {output::AUTO, output::TRAPEZOID}) {
    auto settings = std::make_shared<output::Settings>();
    const PageId page(ImageId("page.png"));
    dewarping::DistortionModel flatStandIn;
    flatStandIn.setTopCurve(dewarping::Curve(std::vector<QPointF>{QPointF(0, 0), QPointF(100, 0)}));
    flatStandIn.setBottomCurve(dewarping::Curve(std::vector<QPointF>{QPointF(0, 100), QPointF(100, 100)}));
    QVERIFY(flatStandIn.isValid());
    settings->setDistortionModel(page, flatStandIn);
    output::DewarpingOptions options(mode);
    options.setNoModelFound(true);
    settings->setDewarpingOptions(page, options);

    output::OptionsWidget widget(settings, std::make_shared<ProcessingOptions>(), PageSelectionAccessor(nullptr),
                                 std::make_shared<output::LastImageViewTab>());
    widget.preUpdateUI(page);

    auto* dpiSelector = widget.findChild<QComboBox*>("dpiSelector");
    QVERIFY(dpiSelector != nullptr);
    dpiSelector->setEditText("300");
    emit dpiSelector->lineEdit()->editingFinished();
    QCOMPARE(settings->getParams(page).outputDpi(), Dpi(300, 300));
    QCOMPARE(settings->getParams(page).dewarpingOptions().dewarpingMode(), mode);
  }
}

void TestCoreQt::testOutputDewarpingCheckBoxAndMethodList() {
  auto settings = std::make_shared<output::Settings>();
  const PageId page(ImageId("page.png"));
  output::DewarpingOptions options(output::AUTO);
  options.setNoModelFound(true);
  settings->setDewarpingOptions(page, options);

  output::OptionsWidget widget(settings, std::make_shared<ProcessingOptions>(), PageSelectionAccessor(nullptr),
                               std::make_shared<output::LastImageViewTab>());
  widget.preUpdateUI(page);

  auto* dewarpingCB = widget.findChild<QCheckBox*>("dewarpingCB");
  auto* methodBox = widget.findChild<QComboBox*>("dewarpingMethodBox");
  auto* hint = widget.findChild<QWidget*>("dewarpingNotFoundLabel");
  auto* depthPanel = widget.findChild<QWidget*>("depthPerceptionPanel");
  QVERIFY(dewarpingCB && methodBox && hint && depthPanel);
  QVERIFY(dewarpingCB->isChecked());
  QVERIFY(!hint->isHidden());

  const auto trapezoidIndex = methodBox->findData(static_cast<int>(output::TRAPEZOID));
  QVERIFY(trapezoidIndex >= 0);
  methodBox->setCurrentIndex(trapezoidIndex);
  emit methodBox->activated(trapezoidIndex);
  QCOMPARE(settings->getParams(page).dewarpingOptions().dewarpingMode(), output::TRAPEZOID);
  QVERIFY(!depthPanel->isEnabled());

  dewarpingCB->click();
  QCOMPARE(settings->getParams(page).dewarpingOptions().dewarpingMode(), output::OFF);
  QVERIFY(!methodBox->isEnabled());
  // The hint is about the method that was used, and off there is none.
  QVERIFY(hint->isHidden());
  QCOMPARE(methodBox->currentIndex(), trapezoidIndex);

  dewarpingCB->click();
  QCOMPARE(settings->getParams(page).dewarpingOptions().dewarpingMode(), output::TRAPEZOID);
}

void TestCoreQt::testOutputPageSwitchDropsDelayedReload() {
  // A delayed reload of the previous page must not reload the next one; the previous page's
  // thumbnail is redone instead.
  auto settings = std::make_shared<output::Settings>();
  const PageId first(ImageId("first.png"));
  const PageId second(ImageId("second.png"));

  output::OptionsWidget widget(settings, std::make_shared<ProcessingOptions>(), PageSelectionAccessor(nullptr),
                               std::make_shared<output::LastImageViewTab>());
  widget.preUpdateUI(first);

  QSignalSpy reloadSpy(&widget, &FilterOptionsWidget::reloadRequested);
  QSignalSpy thumbnailSpy(&widget, qOverload<const PageId&>(&FilterOptionsWidget::invalidateThumbnail));

  auto* sensitivitySB = widget.findChild<QSpinBox*>("pictureShapeSensitivitySB");
  QVERIFY(sensitivitySB != nullptr);
  const auto changeSensitivity = [sensitivitySB] {
    sensitivitySB->setValue((sensitivitySB->value() > sensitivitySB->minimum()) ? sensitivitySB->value() - 1
                                                                                : sensitivitySB->value() + 1);
  };
  const int delay = output::OptionsWidget::RELOAD_DELAY_MS;

  // Without a page switch the change does lead to a delayed reload; otherwise the check below
  // would pass without testing anything.
  changeSensitivity();
  QTRY_COMPARE_WITH_TIMEOUT(reloadSpy.count(), 1, 4 * delay);

  const int thumbnailsBefore = static_cast<int>(thumbnailSpy.count());
  changeSensitivity();
  QVERIFY(widget.hasPendingReload());
  widget.preUpdateUI(second);

  QVERIFY(!widget.hasPendingReload());
  QCOMPARE(static_cast<int>(thumbnailSpy.count()), thumbnailsBefore + 1);
  QCOMPARE(thumbnailSpy.last().at(0).value<PageId>(), first);
  QCoreApplication::processEvents();
  QCOMPARE(reloadSpy.count(), 1);
}

void TestCoreQt::testOutputPageSwitchRedoesPreviousThumbnail() {
  // The processing of the previous page may have been cancelled by the switch, so its thumbnail
  // is redone. Loading the same page again doesn't do that.
  auto settings = std::make_shared<output::Settings>();
  const PageId first(ImageId("first.png"));
  const PageId second(ImageId("second.png"));

  output::OptionsWidget widget(settings, std::make_shared<ProcessingOptions>(), PageSelectionAccessor(nullptr),
                               std::make_shared<output::LastImageViewTab>());
  QSignalSpy thumbnailSpy(&widget, qOverload<const PageId&>(&FilterOptionsWidget::invalidateThumbnail));

  widget.preUpdateUI(first);
  widget.preUpdateUI(first);
  QCOMPARE(thumbnailSpy.count(), 0);

  widget.preUpdateUI(second);
  QCOMPARE(thumbnailSpy.count(), 1);
  QCOMPARE(thumbnailSpy.at(0).at(0).value<PageId>(), first);
}

namespace {
class InteractiveTask : public BackgroundTask {
 public:
  InteractiveTask() : BackgroundTask(INTERACTIVE) {}
  FilterResultPtr operator()() override { return {}; }
};

class ThrowingTask : public BackgroundTask {
 public:
  ThrowingTask() : BackgroundTask(BATCH) {}

  FilterResultPtr operator()() override { throw std::runtime_error("test failure"); }
};
}  // namespace

void TestCoreQt::testCancelledTaskReportsBack() {
  WorkspaceState workspace;
  ProcessingController controller(workspace);
  QSignalSpy spy(&controller, &ProcessingController::cancelledInteractiveTask);
  const PageInfo page(PageId(ImageId("first.png")), ImageMetadata(), 1, false, false);
  const PageInfo next(PageId(ImageId("second.png")), ImageMetadata(), 1, false, false);
  controller.submitInteractive(page, std::make_shared<InteractiveTask>());
  controller.submitInteractive(next, std::make_shared<InteractiveTask>());
  controller.shutdown();
  // Finishing the workers doesn't deliver results until the GUI processes events.
  QCOMPARE(spy.count(), 0);
  QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 2, 5000);
  const std::set<ImageId> cancelled{spy.at(0).at(0).value<ImageId>(), spy.at(1).at(0).value<ImageId>()};
  QVERIFY(cancelled.count(page.imageId()));
  QVERIFY(cancelled.count(next.imageId()));
}

void TestCoreQt::testFailedTaskReportsBack() {
  // A failed task has no result to display, but the batch must still finish.
  filter_ui_checks::OnePageProject one;
  QVERIFY(one.isValid());
  WorkspaceState workspace;
  workspace.replaceProject(one.project);
  ProcessingController controller(workspace);
  QSignalSpy finished(&controller, &ProcessingController::batchFinished);
  QSignalSpy results(&controller, &ProcessingController::resultReady);
  QVERIFY(controller.startBatch({{one.page(IMAGE_VIEW), std::make_shared<ThrowingTask>()}},
                                WorkspaceState::BatchPurpose::ProcessPages));
  QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
  QCOMPARE(results.count(), 0);
  controller.stopBatch();
}

void TestCoreQt::testImplausibleSettingsFallBackToDefaults() {
  struct ImplausibleSettingsGuard {
    ImplausibleSettingsGuard()
        : settings(ApplicationSettings::getInstance()),
          thumbnailQuality(settings.get(ApplicationSettings::ThumbnailQuality)),
          maxLogicalThumbnailSize(settings.get(ApplicationSettings::MaxLogicalThumbnailSize)),
          deskewDeviationCoef(settings.get(ApplicationSettings::DeskewDeviationCoef)),
          selectContentDeviationCoef(settings.get(ApplicationSettings::SelectContentDeviationCoef)),
          marginsDeviationCoef(settings.get(ApplicationSettings::MarginsDeviationCoef)),
          deskewDeviationThreshold(settings.get(ApplicationSettings::DeskewDeviationThreshold)),
          selectContentDeviationThreshold(settings.get(ApplicationSettings::SelectContentDeviationThreshold)),
          marginsDeviationThreshold(settings.get(ApplicationSettings::MarginsDeviationThreshold)) {}

    ~ImplausibleSettingsGuard() {
      settings.set(ApplicationSettings::ThumbnailQuality, thumbnailQuality);
      settings.set(ApplicationSettings::MaxLogicalThumbnailSize, maxLogicalThumbnailSize);
      settings.set(ApplicationSettings::DeskewDeviationCoef, deskewDeviationCoef);
      settings.set(ApplicationSettings::SelectContentDeviationCoef, selectContentDeviationCoef);
      settings.set(ApplicationSettings::MarginsDeviationCoef, marginsDeviationCoef);
      settings.set(ApplicationSettings::DeskewDeviationThreshold, deskewDeviationThreshold);
      settings.set(ApplicationSettings::SelectContentDeviationThreshold, selectContentDeviationThreshold);
      settings.set(ApplicationSettings::MarginsDeviationThreshold, marginsDeviationThreshold);
    }

    ImplausibleSettingsGuard(const ImplausibleSettingsGuard&) = delete;
    ImplausibleSettingsGuard& operator=(const ImplausibleSettingsGuard&) = delete;

    ApplicationSettings& settings;
    QSize thumbnailQuality;
    QSizeF maxLogicalThumbnailSize;
    double deskewDeviationCoef;
    double selectContentDeviationCoef;
    double marginsDeviationCoef;
    double deskewDeviationThreshold;
    double selectContentDeviationThreshold;
    double marginsDeviationThreshold;
  };
  const ImplausibleSettingsGuard guard;

  // A damaged or hand-edited settings file must not give empty thumbnails or mark every page as deviating.
  ApplicationSettings& settings = ApplicationSettings::getInstance();
  settings.set(ApplicationSettings::ThumbnailQuality, QSize());
  QCOMPARE(settings.get(ApplicationSettings::ThumbnailQuality), QSize(200, 200));
  settings.set(ApplicationSettings::ThumbnailQuality, QSize(300, 0));
  QCOMPARE(settings.get(ApplicationSettings::ThumbnailQuality), QSize(200, 200));
  settings.set(ApplicationSettings::MaxLogicalThumbnailSize, QSizeF(0, 0));
  QCOMPARE(settings.get(ApplicationSettings::MaxLogicalThumbnailSize), QSizeF(250, 160));

  settings.set(ApplicationSettings::DeskewDeviationCoef, 0.0);
  QCOMPARE(settings.get(ApplicationSettings::DeskewDeviationCoef), 1.5);
  settings.set(ApplicationSettings::SelectContentDeviationCoef, -1.0);
  QCOMPARE(settings.get(ApplicationSettings::SelectContentDeviationCoef), 0.35);
  settings.set(ApplicationSettings::MarginsDeviationCoef, 0.0);
  QCOMPARE(settings.get(ApplicationSettings::MarginsDeviationCoef), 0.35);
  settings.set(ApplicationSettings::DeskewDeviationThreshold, -2.0);
  QCOMPARE(settings.get(ApplicationSettings::DeskewDeviationThreshold), 1.0);
  settings.set(ApplicationSettings::SelectContentDeviationThreshold, -2.0);
  QCOMPARE(settings.get(ApplicationSettings::SelectContentDeviationThreshold), 1.0);
  settings.set(ApplicationSettings::MarginsDeviationThreshold, -2.0);
  QCOMPARE(settings.get(ApplicationSettings::MarginsDeviationThreshold), 1.0);

  // Plausible values are kept.
  settings.set(ApplicationSettings::ThumbnailQuality, QSize(400, 400));
  QCOMPARE(settings.get(ApplicationSettings::ThumbnailQuality), QSize(400, 400));
  settings.set(ApplicationSettings::DeskewDeviationCoef, 2.0);
  QCOMPARE(settings.get(ApplicationSettings::DeskewDeviationCoef), 2.0);
  settings.set(ApplicationSettings::DeskewDeviationThreshold, 0.0);
  QCOMPARE(settings.get(ApplicationSettings::DeskewDeviationThreshold), 0.0);
}

// A split line that misses the page has no inscribed part, a line from (0,0) to (0,0). The thumbnail
// must not draw it, QPainter would draw it as a dot at the top left of the image.
void TestCoreQt::testPageSplitThumbnailSkipsLineOutsideThePage() {
  const ImageTransformation xform(QRectF(0, 0, 100, 200), Dpi(300, 300));
  const page_split::PageLayout layout(QRectF(10, 10, 80, 180), QLineF(500, 0, 500, 200));
  QCOMPARE(layout.type(), page_split::PageLayout::TWO_PAGES);
  QVERIFY(layout.inscribedCutterLine(0).isNull());

  page_split::Thumbnail thumbnail(nullptr, QSizeF(100, 200), ImageId("page.png"), xform, layout, false, false);
  QImage image(40, 40, QImage::Format_ARGB32_Premultiplied);
  image.fill(Qt::white);
  {
    QPainter painter(&image);
    // The image origin lands at (5, 5), the page outline starts at (15, 15).
    thumbnail.prePaintOverImage(painter, QTransform::fromTranslate(5, 5), QTransform());
  }
  for (int y = 0; y < 12; ++y) {
    for (int x = 0; x < 12; ++x) {
      QVERIFY2(image.pixel(x, y) == qRgb(255, 255, 255), qPrintable(QString("pixel %1,%2 is drawn").arg(x).arg(y)));
    }
  }
}

void TestCoreQt::testMissingImageShowsError() {
  // A page whose image file is gone shows an error instead of a view; the result belongs to no step.
  filter_ui_checks::OnePageProject one;
  QVERIFY(one.isValid());
  const PageInfo page = one.page(IMAGE_VIEW);
  QVERIFY(QFile::remove(page.imageId().filePath()));
  filter_ui_checks::RecordingUi ui;
  const FilterResultPtr result
      = filter_ui_checks::showPage(one, page, one.project.stages->fixOrientationFilterIdx(), ui);
  QVERIFY(result);
  QVERIFY(result->filter() == nullptr);
  QVERIFY(dynamic_cast<ErrorWidget*>(ui.imageWidget.get()) != nullptr);
}

void TestCoreQt::testRepeatedOutOfMemoryDoesNotCrash() {
  QPointer<MainWindow> mw(new MainWindow());
  QMetaObject::invokeMethod(&OutOfMemoryHandler::instance(), "outOfMemory", Qt::QueuedConnection);
  QMetaObject::invokeMethod(&OutOfMemoryHandler::instance(), "outOfMemory", Qt::QueuedConnection);
  QCoreApplication::processEvents();
  for (QWidget* w : QApplication::topLevelWidgets()) {
    if (qobject_cast<OutOfMemoryDialog*>(w)) {
      w->close();
    }
  }
  if (mw) {
    mw->deleteLater();
  }
  QCoreApplication::processEvents();
}

void TestCoreQt::testThumbnailCacheEvictsFirstLoadedItem() {
  struct WaitHandler : ThumbnailPixmapCache::CompletionHandler {
    bool done = false;
    ThumbnailLoadResult::Status status = ThumbnailLoadResult::LOAD_FAILED;

    void operator()(const ThumbnailLoadResult& result) override {
      status = result.status();
      done = true;
    }
  };

  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString thumbDir = dir.filePath("thumbs");
  QVERIFY(QDir().mkpath(thumbDir));

  const auto savePage = [&](const QString& name, ImageId& outId) {
    const QString path = dir.filePath(name);
    QImage img(20, 20, QImage::Format_RGB32);
    img.fill(Qt::white);
    QVERIFY(img.save(path, "PNG"));
    outId = ImageId(path);
  };

  ImageId idA;
  ImageId idB;
  ImageId idC;
  savePage("a.png", idA);
  savePage("b.png", idB);
  savePage("c.png", idC);

  ThumbnailPixmapCache cache(thumbDir, QSize(100, 100), 2, 10);
  const auto loadSync = [&](const ImageId& id) {
    auto handler = std::make_shared<WaitHandler>();
    QPixmap pm;
    const auto initial = cache.loadRequest(id, pm, handler);
    QCOMPARE(initial, ThumbnailPixmapCache::QUEUED);
    QTRY_VERIFY_WITH_TIMEOUT(handler->done, 5000);
    QCOMPARE(handler->status, ThumbnailLoadResult::LOADED);
  };

  loadSync(idA);
  loadSync(idB);
  loadSync(idC);

  QPixmap pm;
  const std::weak_ptr<ThumbnailPixmapCache::CompletionHandler> noHandler;
  QCOMPARE(cache.loadRequest(idB, pm, noHandler), ThumbnailPixmapCache::LOADED);
  QCOMPARE(cache.loadRequest(idC, pm, noHandler), ThumbnailPixmapCache::LOADED);
  // Capacity is 2, so loading C must have evicted A rather than pinning A forever.
  QCOMPARE(cache.loadRequest(idA, pm, noHandler), ThumbnailPixmapCache::QUEUED);
}

void TestCoreQt::testThumbnailCacheClampsNonPositiveCapacity() {
  struct WaitHandler : ThumbnailPixmapCache::CompletionHandler {
    bool done = false;
    ThumbnailLoadResult::Status status = ThumbnailLoadResult::LOAD_FAILED;

    void operator()(const ThumbnailLoadResult& result) override {
      status = result.status();
      done = true;
    }
  };

  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString thumbDir = dir.filePath("thumbs");
  QVERIFY(QDir().mkpath(thumbDir));

  const auto savePage = [&](const QString& name, ImageId& outId) {
    const QString path = dir.filePath(name);
    QImage img(20, 20, QImage::Format_RGB32);
    img.fill(Qt::white);
    QVERIFY(img.save(path, "PNG"));
    outId = ImageId(path);
  };

  ImageId idA;
  ImageId idB;
  savePage("a.png", idA);
  savePage("b.png", idB);

  // maxCachedPixmaps = 0 must clamp to >= 1 and avoid assertion/UB on removeExcessLocked().
  ThumbnailPixmapCache cache(thumbDir, QSize(100, 100), 0, 5);
  const auto loadSync = [&](const ImageId& id) {
    auto handler = std::make_shared<WaitHandler>();
    QPixmap pm;
    QCOMPARE(cache.loadRequest(id, pm, handler), ThumbnailPixmapCache::QUEUED);
    QTRY_VERIFY_WITH_TIMEOUT(handler->done, 5000);
    QCOMPARE(handler->status, ThumbnailLoadResult::LOADED);
  };

  loadSync(idA);
  loadSync(idB);

  QPixmap pm;
  const std::weak_ptr<ThumbnailPixmapCache::CompletionHandler> noHandler;
  QCOMPARE(cache.loadRequest(idB, pm, noHandler), ThumbnailPixmapCache::LOADED);
  QCOMPARE(cache.loadRequest(idA, pm, noHandler), ThumbnailPixmapCache::QUEUED);
}

void TestCoreQt::testImageViewCoordMapperGeometry() {
  const ImagePresentation pres(QTransform(), QRectF(0.0, 0.0, 200.0, 100.0));
  ImageViewCoordMapper mapper(pres, Margins(10.0, 10.0, 10.0, 10.0));
  const QSize viewportSize(420, 220);

  mapper.initializeFocalPoints(viewportSize);
  mapper.updateWidgetTransformAndFixFocalPoint(viewportSize, ImageViewCoordMapper::FocalPointMode::CenterIfFits);

  // Max viewport after 10px margins is 400x200; 200x100 fits at exact scale 2.0.
  QCOMPARE(mapper.zoomLevel(), 1.0);
  QVERIFY(qAbs(mapper.virtualToWidget().m11() - 2.0) < 1e-6);
  const QRectF occupied = mapper.occupiedWidgetRect(QRectF(QPointF(0, 0), QSizeF(viewportSize)));
  QCOMPARE(occupied, QRectF(10.0, 10.0, 400.0, 200.0));

  // Zoom around a non-centered focal point preserves the mapped image location at that widget point.
  const QPointF anchorWidget(110.0, 60.0);
  const QPointF virtBefore = mapper.widgetToVirtual().map(anchorWidget);
  mapper.setWidgetFocalPointWithoutMoving(anchorWidget);
  QVERIFY(mapper.setZoomLevel(2.0, viewportSize));
  const QPointF virtAfter = mapper.widgetToVirtual().map(anchorWidget);
  QVERIFY(QLineF(virtBefore, virtAfter).length() < 1e-6);

  // Scrollbar state reflects zoom > 1.0 and can pan cleanly.
  const auto scrollState = mapper.computeScrollBarState(viewportSize, QRectF(QPointF(0, 0), QSizeF(viewportSize)));
  QVERIFY(scrollState.xMax >= scrollState.xMin);
  QVERIFY(scrollState.yMax >= scrollState.yMin);
  mapper.applyScrollBarPosition(QPointF(scrollState.xMax, scrollState.yMax), viewportSize);

  // Moving past viewport bounds creates wasted space; moveTowardsIdealPosition moves back towards ideal.
  QVERIFY(mapper.setWidgetFocalPoint(mapper.widgetFocalPoint() + QPointF(500.0, 300.0), viewportSize));
  QVERIFY(mapper.moveTowardsIdealPosition(10.0, viewportSize));
  QTransform rotated;
  rotated.scale(1.5, 1.5);
  const double scaleBefore
      = QLineF(mapper.imageToWidget().map(QPointF(0, 0)), mapper.imageToWidget().map(QPointF(1, 0))).length();
  mapper.updateTransformPreservingScale(ImagePresentation(rotated, QRectF(0.0, 0.0, 300.0, 150.0)), viewportSize);
  const double scaleAfter
      = QLineF(mapper.imageToWidget().map(QPointF(0, 0)), mapper.imageToWidget().map(QPointF(1, 0))).length();
  QVERIFY(qAbs(scaleBefore - scaleAfter) < 1e-6);

  // Empty viewport must preserve the previous finite widget transform instead of dividing by zero.
  const QTransform savedTransform = mapper.virtualToWidget();
  mapper.updateWidgetTransform(QSize(0, 0));
  QCOMPARE(mapper.virtualToWidget(), savedTransform);
}

void TestCoreQt::testImageViewInjectedExecutorAndInfoListener() {
  struct RecordingInfoListener : public ImageViewInfoListener {
    int stoppedCount = 0;
    Dpi lastDpi;
    QSizeF lastPhysSize;
    QPointF lastMousePos;

    void onMousePosChanged(const QPointF& mousePos) override { lastMousePos = mousePos; }
    void onPhysSizeChanged(const QSizeF& physSize) override { lastPhysSize = physSize; }
    void onDpiChanged(const Dpi& dpi) override { lastDpi = dpi; }
    void onImageViewInfoProviderStopped() override { ++stoppedCount; }
  };

  QImage img(64, 64, QImage::Format_RGB32);
  img.fill(Qt::red);
  img.setDotsPerMeterX(11811);
  img.setDotsPerMeterY(11811);

  BackgroundExecutor localExecutor;
  RecordingInfoListener listener;
  const ImagePresentation pres(QTransform(), QRectF(0.0, 0.0, 64.0, 64.0));
  ImageViewBase view(img, ImagePixmapUnion(), pres, Margins(), &localExecutor);
  view.setInfoListener(&listener);
  view.resize(128, 128);
  view.show();
  QCoreApplication::processEvents();

  QCOMPARE(listener.lastPhysSize, QSizeF(64.0, 64.0));
  QCOMPARE(listener.lastDpi, Dpi(Dpm(img)));

  const QImage sampled = view.sampleImageAtWidgetRect(QRect(0, 0, 128, 128));
  QVERIFY(!sampled.isNull());
  QCOMPARE(sampled.pixelColor(0, 0), QColor(Qt::red));

  HqImageCache hqCache(img, localExecutor,
                       [&]() { return HqImageCache::RenderRequest{view.imageToWidget(), 1.0, QSize(128, 128)}; });
  QSignalSpy readySpy(&hqCache, &HqImageCache::ready);
  hqCache.buildNow(HqImageCache::RenderRequest{view.imageToWidget(), 1.0, QSize(128, 128)});
  QTRY_VERIFY_WITH_TIMEOUT(readySpy.count() >= 1 && !hqCache.pixmap().isNull(), 5000);

  view.hide();
  QCoreApplication::processEvents();
  QVERIFY(listener.stoppedCount > 0);
}

void TestCoreQt::testColorSchemeManagerAndIconProviderIsolation() {
  struct StubColorScheme : public ColorScheme {
    ColorParams params;
    bool rounded;
    explicit StubColorScheme(QColor c, bool r) : rounded(r) { params.emplace("test_accent", c); }
    QStyle* getStyle() const override { return nullptr; }
    const QPalette* getPalette() const override { return nullptr; }
    const QString* getStyleSheet() const override { return nullptr; }
    const ColorParams* getColorParams() const override { return &params; }
    bool hasRoundedCorners() const override { return rounded; }
  };

  struct StubIconPack : public IconPack {
    QColor fillColor;
    explicit StubIconPack(QColor c) : fillColor(c) {}
    QIcon getIcon(const QString& key) const override {
      if (key != "stub") {
        return QIcon();
      }
      QPixmap pm(8, 8);
      pm.fill(fillColor);
      return QIcon(pm);
    }
    void mergeWith(std::unique_ptr<IconPack>) override {}
  };

  ColorSchemeManager* origCsm = &ColorSchemeManager::instance();
  {
    ColorSchemeManager outerCsm;
    outerCsm.applyColorSchemeParams(StubColorScheme(Qt::blue, true));
    const ColorSchemeManager::ScopedOverride outerGuard(outerCsm);
    QCOMPARE(&ColorSchemeManager::instance(), &outerCsm);
    QCOMPARE(ColorSchemeManager::instance().hasRoundedCorners(), true);
    QCOMPARE(ColorSchemeManager::instance().getColorParam("test_accent"), QColor(Qt::blue));

    {
      ColorSchemeManager innerCsm;
      innerCsm.applyColorSchemeParams(StubColorScheme(Qt::green, false));
      const ColorSchemeManager::ScopedOverride innerGuard(innerCsm);
      QCOMPARE(&ColorSchemeManager::instance(), &innerCsm);
      QCOMPARE(ColorSchemeManager::instance().hasRoundedCorners(), false);
      QCOMPARE(ColorSchemeManager::instance().getColorParam("test_accent"), QColor(Qt::green));
    }

    QCOMPARE(&ColorSchemeManager::instance(), &outerCsm);
    QCOMPARE(ColorSchemeManager::instance().hasRoundedCorners(), true);
    outerCsm.reset();
    QCOMPARE(outerCsm.hasRoundedCorners(), false);
  }
  QCOMPARE(&ColorSchemeManager::instance(), origCsm);

  IconProvider* origIp = &IconProvider::getInstance();
  {
    IconProvider outerIp;
    outerIp.setIconPack(std::make_unique<StubIconPack>(Qt::blue));
    const IconProvider::ScopedOverride outerGuard(outerIp);
    QCOMPARE(&IconProvider::getInstance(), &outerIp);
    QVERIFY(!IconProvider::getInstance().getIcon("stub").isNull());

    {
      IconProvider innerIp;
      const IconProvider::ScopedOverride innerGuard(innerIp);
      QCOMPARE(&IconProvider::getInstance(), &innerIp);
      QVERIFY(IconProvider::getInstance().getIcon("stub").isNull());
    }

    QCOMPARE(&IconProvider::getInstance(), &outerIp);
    outerIp.reset();
    QVERIFY(outerIp.getIcon("stub").isNull());
  }
  QCOMPARE(&IconProvider::getInstance(), origIp);
}
