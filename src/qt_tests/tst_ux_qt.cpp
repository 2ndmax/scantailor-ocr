// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "tst_ux_qt.h"

#include <Application.h>
#include <ApplicationSettings.h>
#include <ApplyScopeDialog.h>
#include <AutoRemovingFile.h>
#include <BasicImageView.h>
#include <BubbleAnimation.h>
#include <CollapsibleGroupBox.h>
#include <ColorSchemeManager.h>
#include <DebugImageView.h>
#include <Dpi.h>
#include <DraggableLineSegment.h>
#include <DraggablePoint.h>
#include <DraggablePolygon.h>
#include <EditableSpline.h>
#include <EditableZoneSet.h>
#include <ErrorWidget.h>
#include <FocusFrameStyle.h>
#include <ImageId.h>
#include <ImageTransformation.h>
#include <InteractionHandler.h>
#include <InteractionState.h>
#include <InteractiveXSpline.h>
#include <NativeColorScheme.h>
#include <ObjectDragHandler.h>
#include <OverlayStyle.h>
#include <PageScopeGroupBox.h>
#include <PageSelectionAccessor.h>
#include <PageSelectionProvider.h>
#include <PageSequence.h>
#include <ProcessingIndicationWidget.h>
#include <ProjectPages.h>
#include <ProjectProfile.h>
#include <SerializableSpline.h>
#include <StageListView.h>
#include <StageSequence.h>
#include <StyleSheetColorScheme.h>
#include <StyledIconPack.h>
#include <ThumbnailBase.h>
#include <ThumbnailPixmapCache.h>
#include <XSpline.h>
#include <Zone.h>
#include <ZoneContextMenuInteraction.h>
#include <ZoneDefaultInteraction.h>
#include <ZoneDragInteraction.h>
#include <ZoneInteractionContext.h>
#include <ZoneVertexDragInteraction.h>
#include <ZoomHandler.h>
#include <color_schemes/dark_scheme_colors.h>
#include <color_schemes/light_scheme_colors.h>
#include <core/filters/output/ui/TabbedImageView.h>

#include <QByteArrayView>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFocusEvent>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QList>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointingDevice>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QSignalSpy>
#include <QSlider>
#include <QSpinBox>
#include <QStringList>
#include <QStyleFactory>
#include <QStyleOptionButton>
#include <QStyleOptionFocusRect>
#include <QStyleOptionToolButton>
#include <QTemporaryDir>
#include <QTest>
#include <QTimerEvent>
#include <QTranslator>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <memory>

void TestUxQt::testCollapsibleGroupBoxStateAndSignal() {
  CollapsibleGroupBox group("Options");
  QSignalSpy spy(&group, &CollapsibleGroupBox::collapsedStateChanged);
  QVERIFY(spy.isValid());

  QVERIFY(!group.isCollapsed());

  group.setCollapsed(true);
  QVERIFY(group.isCollapsed());
  QCOMPARE(spy.count(), 1);
  QCOMPARE(spy.at(0).at(0).toBool(), true);

  group.setCollapsed(false);
  QVERIFY(!group.isCollapsed());
  QCOMPARE(spy.count(), 2);
  QCOMPARE(spy.at(1).at(0).toBool(), false);
}

void TestUxQt::testCollapsedStateIsLoadedForGroupDisabledAtStart() {
  // A group that is disabled when it is first shown (e.g. the picture options on a black and white page)
  // must still get the state the user left it in, or the next start overwrites that state.
  const QString key = "CollapsibleGroupBox/disabledAtStart";
  QSettings().setValue(key + "/collapsed", true);
  {
    CollapsibleGroupBox group("Options");
    group.setObjectName("disabledAtStart");
    group.setEnabled(false);
    group.show();
    QVERIFY(group.isCollapsed());
  }
  QSettings().remove(key);
}

void TestUxQt::testRemovedChildIsForgottenByCollapsedGroup() {
  // A child the group hid when collapsing and that is removed then must not be shown by a later
  // expanding: here it comes back hidden on purpose, as an object at the same address would.
  {
    CollapsibleGroupBox group("Options");
    group.setObjectName("removedChild");
    auto* label = new QLabel("text", &group);
    group.show();
    group.setCollapsed(true);
    QVERIFY(label->isHidden());

    label->setParent(nullptr);
    group.setCollapsed(false);
    label->setParent(&group);
    label->hide();
    group.setCollapsed(true);
    group.setCollapsed(false);
    QVERIFY(label->isHidden());
  }
  QSettings().remove("CollapsibleGroupBox/removedChild");
  QVERIFY(!QSettings().contains("CollapsibleGroupBox/removedChild/collapsed"));
}

void TestUxQt::testErrorWidgetShowsItsText() {
  // The text and its format reach the label of the widget.
  const QString text("<b>Test error</b>");
  ErrorWidget widget(text, Qt::RichText);
  const QList<QLabel*> labels = widget.findChildren<QLabel*>();
  const auto textLabel
      = std::find_if(labels.begin(), labels.end(), [&](const QLabel* label) { return label->text() == text; });
  QVERIFY(textLabel != labels.end());
  QCOMPARE((*textLabel)->textFormat(), Qt::RichText);
}

void TestUxQt::testStyledIconFollowsPaletteColor() {
  // Styled icons are colored with the palette's text color and kept for the next repaint; a new
  // color scheme must still recolor them.
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  QFile svg(dir.filePath("square.svg"));
  QVERIFY(svg.open(QIODevice::WriteOnly));
  svg.write("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 10 10\"><rect width=\"10\" height=\"10\"/></svg>");
  svg.close();
  QFile sheet(dir.filePath("icons.xml"));
  QVERIFY(sheet.open(QIODevice::WriteOnly));
  sheet.write(
      ("<icons><icon name=\"square\" styled=\"on\"><file>" + svg.fileName() + "</file></icon></icons>").toUtf8());
  sheet.close();

  StyledIconPack pack(sheet.fileName());
  const QIcon icon = pack.getIcon("square");
  const auto centerColor = [&]() { return icon.pixmap(QSize(16, 16)).toImage().pixelColor(8, 8); };

  const QPalette oldPalette = QGuiApplication::palette();
  QPalette palette(oldPalette);
  palette.setColor(QPalette::Normal, QPalette::WindowText, QColor(0x20, 0x80, 0x40));
  QGuiApplication::setPalette(palette);
  const QColor first = centerColor();
  palette.setColor(QPalette::Normal, QPalette::WindowText, QColor(0xa0, 0x10, 0x10));
  QGuiApplication::setPalette(palette);
  const QColor second = centerColor();
  QGuiApplication::setPalette(oldPalette);

  QCOMPARE(first, QColor(0x20, 0x80, 0x40));
  QCOMPARE(second, QColor(0xa0, 0x10, 0x10));
}

namespace {
/** An image that is a thumbnail in \p cache, once its background loading has finished. */
bool addLoadedThumbnail(ThumbnailPixmapCache& cache, const ImageId& id, const QImage& image) {
  if (!image.save(id.filePath())) {
    return false;
  }
  cache.ensureThumbnailExists(id, image);
  QPixmap loaded;
  const bool loadedInTime
      = QTest::qWaitFor([&] { return cache.loadRequest(id, loaded, {}) == ThumbnailPixmapCache::LOADED; }, 10000);
  return loadedInTime && !loaded.isNull();
}

QImage paintThumbnail(ThumbnailBase& thumb) {
  const QRectF bounds = thumb.boundingRect();
  QImage target(int(std::ceil(bounds.width())) + 4, int(std::ceil(bounds.height())) + 4,
                QImage::Format_ARGB32_Premultiplied);
  target.fill(Qt::white);
  QPainter painter(&target);
  thumb.paint(&painter, nullptr, nullptr);
  painter.end();
  return target;
}
}  // namespace

void TestUxQt::testThumbnailDoesNotKeepThePreviousOne() {
  // All thumbnails are drawn through one temporary pixmap; what one leaves there must not show
  // in the next, e.g. at the antialiased edges of a deskewed page.
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  auto cache = std::make_shared<ThumbnailPixmapCache>(dir.path(), QSize(250, 250), 100, 5);
  QImage dark(2000, 3000, QImage::Format_RGB32);
  dark.fill(qRgb(0x10, 0x20, 0x30));
  QImage light(2000, 3000, QImage::Format_RGB32);
  light.fill(qRgb(0xf0, 0xe0, 0xd0));
  const ImageId darkId(dir.filePath("dark.png"));
  const ImageId lightId(dir.filePath("light.png"));
  QVERIFY(addLoadedThumbnail(*cache, darkId, dark));
  QVERIFY(addLoadedThumbnail(*cache, lightId, light));

  ImageTransformation xform(QRectF(0, 0, 2000, 3000), Dpi(300, 300));
  xform.setPostRotation(3.0);
  ThumbnailBase darkThumb(cache, QSizeF(250, 250), darkId, xform);
  ThumbnailBase lightThumb(cache, QSizeF(250, 250), lightId, xform);

  paintThumbnail(lightThumb);
  const QImage lightAlone = paintThumbnail(lightThumb);
  paintThumbnail(darkThumb);
  QCOMPARE(paintThumbnail(lightThumb), lightAlone);
}

void TestUxQt::testThumbnailBorderIsTheAccentColor() {
  // The selected thumbnail and the marks take the accent color of the scheme, or the chosen one.
  const auto border
      = [](const ColorScheme& scheme) { return scheme.getColorParams()->at("ThumbnailSequenceSelectedItemBorder"); };
  ApplicationSettings& settings = ApplicationSettings::getInstance();
  settings.setAccentColor(QColor());
  QCOMPARE(border(*StyleSheetColorScheme::of<light_scheme_colors>()), QColor(light_scheme_colors::accent));
  QCOMPARE(border(*StyleSheetColorScheme::of<dark_scheme_colors>()), QColor(dark_scheme_colors::accent));

  const QColor chosen(0x12, 0x9a, 0x45);
  settings.setAccentColor(chosen);
  const QColor lightBorder = border(*StyleSheetColorScheme::of<light_scheme_colors>());
  const QColor darkBorder = border(*StyleSheetColorScheme::of<dark_scheme_colors>());
  settings.setAccentColor(QColor());
  QCOMPARE(lightBorder, chosen);
  QCOMPARE(darkBorder, chosen);
}

void TestUxQt::testColorSchemesSetTheSameParameters() {
  // The call sites have no fallback colors: every scheme sets every parameter.
  const auto names = [](const ColorScheme& scheme) {
    QStringList list;
    for (const auto& [name, color] : *scheme.getColorParams()) {
      list << name;
    }
    list.sort();
    return list;
  };
  const QStringList light = names(*StyleSheetColorScheme::of<light_scheme_colors>());
  QVERIFY(!light.isEmpty());
  QCOMPARE(names(*StyleSheetColorScheme::of<dark_scheme_colors>()), light);
  QCOMPARE(names(NativeColorScheme()), light);
}

void TestUxQt::testTextOnAccentHasTheHigherContrast() {
  const QColor light(Qt::white);
  const QColor dark(0x26, 0x26, 0x26);
  // The default accent colors of Light and Dark, and chosen ones of either lightness.
  QCOMPARE(StyleSheetColorScheme::textOnAccent(QColor(light_scheme_colors::accent), light, dark), light);
  QCOMPARE(StyleSheetColorScheme::textOnAccent(QColor(dark_scheme_colors::accent), light, dark), dark);
  QCOMPARE(StyleSheetColorScheme::textOnAccent(QColor(0, 0, 0x80), light, dark), light);
  QCOMPARE(StyleSheetColorScheme::textOnAccent(QColor(Qt::yellow), light, dark), dark);

  // A light accent color chosen in the Light scheme gets dark text, in the palette and on thumbnails.
  ApplicationSettings& settings = ApplicationSettings::getInstance();
  settings.setAccentColor(QColor(Qt::yellow));
  const auto scheme = StyleSheetColorScheme::of<light_scheme_colors>();
  settings.setAccentColor(QColor());
  const QColor expected(light_scheme_colors::darkTextOnAccent);
  QCOMPARE(scheme->getPalette()->color(QPalette::HighlightedText), expected);
  QCOMPARE(scheme->getColorParams()->at("ThumbnailSequenceSelectionLeaderText"), expected);
}

void TestUxQt::testNativeSchemeFollowsTheSameMeanings() {
  // The native scheme has the system's palette and takes its color parameters from it by the same
  // meanings as Light and Dark: the selection color as the accent, its text color as text on it.
  // The palette has no error color, so it is the one of Light or Dark, whichever matches the window.
  const QPalette palette;
  const NativeColorScheme scheme;
  const ColorScheme::ColorParams& params = *scheme.getColorParams();
  QCOMPARE(params.at("ThumbnailSequenceItemText"), palette.color(QPalette::Text));
  QCOMPARE(params.at("ThumbnailSequenceSelectedItemBorder"), palette.color(QPalette::Highlight));
  QCOMPARE(params.at("ThumbnailSequenceSelectionLeaderBackground"), palette.color(QPalette::Highlight));
  QCOMPARE(params.at("ThumbnailSequenceSelectionLeaderText"), palette.color(QPalette::HighlightedText));
  QCOMPARE(params.at("OpenNewProjectBorder"), params.at("ExportTileBorder"));
  QVERIFY(params.at("OpenNewProjectBorder").isValid());
  QVERIFY(params.at("OpenNewProjectBorder") != palette.color(QPalette::Window));
  const bool darkWindow = palette.color(QPalette::Window).lightnessF() < 0.5;
  QVERIFY(params.at("ExportTileBackground").isValid());
  if (darkWindow) {
    QVERIFY(params.at("ExportTileBackground").lightness() > palette.color(QPalette::Window).lightness());
  } else {
    QCOMPARE(params.at("ExportTileBackground"), palette.color(QPalette::Window));
  }
  QCOMPARE(params.at("ProcessingIndicationHead"), palette.color(QPalette::Text));
  QCOMPARE(params.at("ProcessingIndicationTail"), palette.color(QPalette::Highlight));
  QCOMPARE(params.at("StageListHead"), palette.color(QPalette::Text));
  QCOMPARE(params.at("StageListTail"), palette.color(QPalette::Highlight));
  QCOMPARE(params.at("ErrorText"), QColor(darkWindow ? dark_scheme_colors::error : light_scheme_colors::error));
}

void TestUxQt::testFocusFrameOnlyForKeyboardFocus() {
  // The focus frame of Light and Dark is dashed in the accent color, inside the border of a button and
  // around the content of other widgets; a focus from a mouse click shows none.
  const FocusFrameStyle style(QStyleFactory::create("Fusion"));
  QPalette palette;
  palette.setColor(QPalette::Highlight, Qt::red);
  palette.setColor(QPalette::Button, Qt::blue);
  QPushButton button;
  QCheckBox checkBox;
  button.resize(40, 20);
  checkBox.resize(40, 20);

  const auto drawFocusFrame = [&](const QWidget& widget, const QStyle::State state) {
    QStyleOptionFocusRect option;
    option.palette = palette;
    option.state = QStyle::State_Enabled | QStyle::State_HasFocus | state;
    option.rect = QRect(5, 5, 30, 10);  // the content, as the widgets give it
    QImage image(40, 20, QImage::Format_RGB32);
    image.fill(Qt::white);
    QPainter painter(&image);
    style.drawPrimitive(QStyle::PE_FrameFocusRect, &option, &painter, &widget);
    painter.end();
    return image;
  };
  const auto countInRow = [](const QImage& image, const int y, const QColor& color) {
    int count = 0;
    for (int x = 0; x < image.width(); ++x) {
      count += (image.pixelColor(x, y) == color) ? 1 : 0;
    }
    return count;
  };

  QImage blank(40, 20, QImage::Format_RGB32);
  blank.fill(Qt::white);
  QCOMPARE(drawFocusFrame(button, QStyle::State_None), blank);
  QCOMPARE(drawFocusFrame(checkBox, QStyle::State_None), blank);

  // Two pixels inside the button's border, which stays untouched for the button's own marks.
  const QImage buttonFrame = drawFocusFrame(button, QStyle::State_KeyboardFocusChange);
  QCOMPARE(countInRow(buttonFrame, 0, Qt::white), 40);
  QCOMPARE(countInRow(buttonFrame, 1, Qt::white), 40);
  QVERIFY(countInRow(buttonFrame, 2, Qt::red) > 0);

  // Around the content of the check box, with gaps that leave the background.
  const QImage checkBoxFrame = drawFocusFrame(checkBox, QStyle::State_KeyboardFocusChange);
  QCOMPARE(countInRow(checkBoxFrame, 0, Qt::white), 40);
  QVERIFY(countInRow(checkBoxFrame, 5, Qt::red) > 0);
  QCOMPARE(countInRow(checkBoxFrame, 5, Qt::blue), 0);
}

namespace {
struct PanelWithControls {
  QWidget panel;
  QComboBox* list = new QComboBox(&panel);
  QSpinBox* numberField = new QSpinBox(&panel);
  QDoubleSpinBox* decimalField = new QDoubleSpinBox(&panel);
  QSlider* slider = new QSlider(Qt::Horizontal, &panel);
  QScrollBar* scrollBar = new QScrollBar(Qt::Vertical, &panel);
  QPushButton* button = new QPushButton(&panel);
};

/** What the program's Application installs; qt_tests runs under a plain QApplication. */
class InstalledWheelFocusTracker {
 public:
  InstalledWheelFocusTracker() { qApp->installEventFilter(&m_tracker); }
  ~InstalledWheelFocusTracker() { qApp->removeEventFilter(&m_tracker); }

 private:
  WheelFocusTracker m_tracker;
};
}  // namespace

void TestUxQt::testWheelGoesPastControlsThatWereNotClicked() {
  PanelWithControls controls;
  QCOMPARE(Application::wheelReceiverInsteadOf(controls.list), &controls.panel);
  QCOMPARE(Application::wheelReceiverInsteadOf(controls.numberField), &controls.panel);
  QCOMPARE(Application::wheelReceiverInsteadOf(controls.decimalField), &controls.panel);
  QCOMPARE(Application::wheelReceiverInsteadOf(controls.slider), &controls.panel);

  // Inside a number field the line edit gets the wheel first.
  auto* lineEdit = controls.numberField->findChild<QLineEdit*>();
  QVERIFY(lineEdit != nullptr);
  QCOMPARE(Application::wheelReceiverInsteadOf(lineEdit), &controls.panel);

  // A scroll bar is for scrolling, and other widgets have nothing to change.
  QCOMPARE(Application::wheelReceiverInsteadOf(controls.scrollBar), static_cast<QWidget*>(nullptr));
  QCOMPARE(Application::wheelReceiverInsteadOf(controls.button), static_cast<QWidget*>(nullptr));
  QCOMPARE(Application::wheelReceiverInsteadOf(&controls.panel), static_cast<QWidget*>(nullptr));
}

namespace {
/** Clicks \p control like the user does; a list's popup that opens on the click is closed again. */
void clickControl(QWidget* control) {
  QTest::mouseClick(control, Qt::LeftButton);
  if (auto* list = qobject_cast<QComboBox*>(control)) {
    list->hidePopup();
  }
}
[[nodiscard]] bool activateWindowForTest(QWidget& window) {
  window.show();
  window.raise();
  window.activateWindow();
  return QTest::qWaitForWindowActive(&window, 2000);
}
}  // namespace

void TestUxQt::testWheelStaysWithAClickedControl() {
  const InstalledWheelFocusTracker tracker;
  PanelWithControls controls;
  QVERIFY(activateWindowForTest(controls.panel));

  for (QWidget* control : std::vector<QWidget*>{controls.list, controls.numberField, controls.slider}) {
    clickControl(control);
    QTRY_VERIFY(control->hasFocus());
    QCOMPARE(Application::wheelReceiverInsteadOf(control), static_cast<QWidget*>(nullptr));
  }
}

void TestUxQt::testWheelStaysWithAClickedControlAfterAnotherWindow() {
  const InstalledWheelFocusTracker tracker;
  PanelWithControls controls;
  QVERIFY(activateWindowForTest(controls.panel));
  // The list has the focus from the opening of the window already, so the click brings no new focus.
  QTRY_VERIFY(controls.list->hasFocus());
  clickControl(controls.list);
  QCOMPARE(Application::wheelReceiverInsteadOf(controls.list), static_cast<QWidget*>(nullptr));

  auto sendFocusCycle = [&](const Qt::FocusReason reason) {
    QFocusEvent outEvent(QEvent::FocusOut, reason);
    QCoreApplication::sendEvent(controls.list, &outEvent);
    QFocusEvent inEvent(QEvent::FocusIn, reason);
    QCoreApplication::sendEvent(controls.list, &inEvent);
  };

  sendFocusCycle(Qt::ActiveWindowFocusReason);
  QVERIFY(controls.list->hasFocus());
  QCOMPARE(Application::wheelReceiverInsteadOf(controls.list), static_cast<QWidget*>(nullptr));

  sendFocusCycle(Qt::PopupFocusReason);
  QVERIFY(controls.list->hasFocus());
  QCOMPARE(Application::wheelReceiverInsteadOf(controls.list), static_cast<QWidget*>(nullptr));

  sendFocusCycle(Qt::TabFocusReason);
  QCOMPARE(Application::wheelReceiverInsteadOf(controls.list), &controls.panel);
}

void TestUxQt::testWheelGoesPastAControlFocusedByOpeningAWindow() {
  const InstalledWheelFocusTracker tracker;
  // Like "Default Parameters": the dialog opens with the focus on its list of profiles.
  QDialog dialog;
  auto* list = new QComboBox(&dialog);
  new QSpinBox(&dialog);
  QVERIFY(activateWindowForTest(dialog));
  QTRY_VERIFY(list->hasFocus());
  QCOMPARE(Application::wheelReceiverInsteadOf(list), static_cast<QWidget*>(&dialog));
}

void TestUxQt::testWheelGoesPastAControlThatGotTheFocusOfAHiddenOne() {
  const InstalledWheelFocusTracker tracker;
  PanelWithControls controls;
  QVERIFY(activateWindowForTest(controls.panel));
  clickControl(controls.numberField);

  // Qt moves the focus on as if by the Tab key.
  controls.numberField->hide();
  QWidget* const next = QApplication::focusWidget();
  QCOMPARE(next, static_cast<QWidget*>(controls.decimalField));
  QCOMPARE(Application::wheelReceiverInsteadOf(next), &controls.panel);

  // A click counts only until the control loses the focus. A slider, because on macOS a list takes no focus
  // by a click (see the next test).
  clickControl(controls.slider);
  QTRY_VERIFY(controls.slider->hasFocus());
  controls.list->setFocus();
  controls.slider->setFocus();
  QCOMPARE(Application::wheelReceiverInsteadOf(controls.slider), &controls.panel);
}

void TestUxQt::testWheelGoesPastAControlClickedWithoutTakingTheFocus() {
  const InstalledWheelFocusTracker tracker;
  PanelWithControls controls;
  // On macOS a list takes no focus by a click, as the CI run there shows; sliders and number fields do.
  // Qt::TabFocus does the same on every system.
  controls.list->setFocusPolicy(Qt::TabFocus);
  QVERIFY(activateWindowForTest(controls.panel));
  controls.numberField->setFocus();

  clickControl(controls.list);
  QVERIFY(!controls.list->hasFocus());

  // Later the list gets the focus without a click, e.g. by the Tab key.
  controls.list->setFocus();
  QCOMPARE(Application::wheelReceiverInsteadOf(controls.list), &controls.panel);
}


void TestUxQt::testThumbnailEmptyAreaAndClipPreservation() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  auto cache = std::make_shared<ThumbnailPixmapCache>(dir.path(), QSize(250, 250), 100, 5);
  QImage img(100, 100, QImage::Format_RGB32);
  img.fill(Qt::blue);
  const ImageId id(dir.filePath("blue.png"));
  QVERIFY(addLoadedThumbnail(*cache, id, img));

  ImageTransformation xform(QRectF(0, 0, 100, 100), Dpi(300, 300));
  ThumbnailBase emptyThumb(cache, QSizeF(0, 0), id, xform);
  paintThumbnail(emptyThumb);

  ThumbnailBase thumb(cache, QSizeF(120, 120), id, xform);
  QImage canvas(160, 160, QImage::Format_ARGB32_Premultiplied);
  canvas.fill(Qt::white);
  QPainter painter(&canvas);
  const QRectF outerClip(10.0, 10.0, 40.0, 40.0);
  painter.setClipRect(outerClip);
  thumb.paint(&painter, nullptr, nullptr);
  QVERIFY(painter.hasClipping());
  QCOMPARE(painter.clipBoundingRect(), outerClip);
}
