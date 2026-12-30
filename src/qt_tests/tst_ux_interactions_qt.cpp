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

#include <QAction>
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

void TestUxQt::testImageViewBaseEmptyAndZeroWidthGuards() {
  BasicImageView emptyView(QImage{});
  emptyView.resize(0, 0);
  emptyView.show();
  QCoreApplication::processEvents();
  emptyView.setZoomLevel(2.0);
  emptyView.setWidgetFocalPointWithoutMoving(QPointF(10.0, 10.0));
  QVERIFY(emptyView.virtualDisplayRect().isEmpty());

  QImage img(40, 40, QImage::Format_ARGB32_Premultiplied);
  img.fill(Qt::white);
  BasicImageView validView(img);
  validView.resize(200, 200);
  validView.setZoomLevel(2.0);
  QCOMPARE(validView.zoomLevel(), 2.0);
}

void TestUxQt::testBubbleAnimationDegenerateInputs() {
  BubbleAnimation zeroBubbles(0);
  QImage canvas(32, 32, QImage::Format_ARGB32_Premultiplied);
  canvas.fill(Qt::transparent);
  QVERIFY(!zeroBubbles.nextFrame(Qt::red, Qt::blue, static_cast<QPaintDevice*>(nullptr)));
  QVERIFY(!zeroBubbles.nextFrame(Qt::red, Qt::blue, static_cast<QPainter*>(nullptr), QRectF(0, 0, 10, 10)));
  // numBubbles == 0 clamps to 1 bubble; a 1-frame cycle returns false (cycle complete) safely without UB.
  QVERIFY(!zeroBubbles.nextFrame(Qt::red, Qt::blue, &canvas));

  BubbleAnimation anim(8);
  QImage hiDpi(64, 64, QImage::Format_ARGB32_Premultiplied);
  hiDpi.fill(Qt::transparent);
  hiDpi.setDevicePixelRatio(2.0);
  QVERIFY(anim.nextFrame(Qt::red, Qt::blue, &hiDpi));
}

void TestUxQt::testWheelPositionMapping() {
  QWidget panel;
  panel.resize(200, 200);
  auto* spin = new QSpinBox(&panel);
  spin->setGeometry(40, 50, 80, 30);

  QWidget other;
  other.resize(100, 100);

  const QPointF childLocal(5.0, 6.0);
  const QPointF childGlobal = spin->mapToGlobal(childLocal);
  QWheelEvent childWheel(childLocal, childGlobal, QPoint(), QPoint(0, 120), Qt::NoButton, Qt::NoModifier,
                         Qt::NoScrollPhase, false, Qt::MouseEventNotSynthesized,
                         QPointingDevice::primaryPointingDevice());
  QCOMPARE(Application::mapWheelPosition(spin, &panel, childWheel), spin->mapTo(&panel, childLocal));

  const QPointF otherGlobal(250.0, 260.0);
  QWheelEvent otherWheel(QPointF(10.0, 10.0), otherGlobal, QPoint(), QPoint(0, 120), Qt::NoButton, Qt::NoModifier,
                         Qt::NoScrollPhase, false, Qt::MouseEventNotSynthesized,
                         QPointingDevice::primaryPointingDevice());
  QCOMPARE(Application::mapWheelPosition(&other, &panel, otherWheel), QPointF(panel.mapFromGlobal(otherGlobal)));
}

void TestUxQt::testColorSchemeRoundedCornersAndTabbedView() {
  auto lightScheme = StyleSheetColorScheme::of<light_scheme_colors>();
  ColorSchemeManager::instance().setColorScheme(*lightScheme);
  QVERIFY(!ColorSchemeManager::instance().hasRoundedCorners());

  NativeColorScheme nativeScheme;
  ColorSchemeManager::instance().setColorScheme(nativeScheme);
  QCOMPARE(ColorSchemeManager::instance().hasRoundedCorners(), nativeScheme.hasRoundedCorners());

  output::TabbedImageView tabs;
  QCOMPARE(tabs.property("outputTabs").toBool(), true);

  if (QStyleFactory::keys().contains(QStringLiteral("windows11"), Qt::CaseInsensitive)) {
    const QString savedStyleSheet = qApp->styleSheet();
    QStyle* savedStyle = qApp->style();
    while (auto* proxy = qobject_cast<QProxyStyle*>(savedStyle)) {
      savedStyle = proxy->baseStyle();
    }
    const QString savedStyleName = savedStyle ? savedStyle->name() : QString();

    qApp->setStyleSheet(QString());
    qApp->setStyle(QStyleFactory::create(QStringLiteral("windows11")));

    NativeColorScheme win11Scheme;
    ColorSchemeManager::instance().setColorScheme(win11Scheme);
    QVERIFY(win11Scheme.hasRoundedCorners());
    QVERIFY(ColorSchemeManager::instance().hasRoundedCorners());

    const auto isAccent = [](const QRgb px) { return (qRed(px) > 180) && (qBlue(px) > 180) && (qGreen(px) < 100); };
    const auto isButtonText = [](const QRgb px) { return (qGreen(px) > 160) && (qRed(px) < 100) && (qBlue(px) < 100); };
    const auto hasColorInRect = [&](const QImage& img, const QRect& area, const auto& pred) {
      for (int y = area.top(); y <= area.bottom(); ++y) {
        for (int x = area.left(); x <= area.right(); ++x) {
          if (pred(img.pixel(x, y))) {
            return true;
          }
        }
      }
      return false;
    };

    const QColor accent(Qt::magenta);
    const QColor buttonText(0, 200, 0);
    const auto renderPushButton = [&](const QStyle::State extraState) {
      QImage img(80, 28, QImage::Format_ARGB32_Premultiplied);
      img.fill(Qt::white);
      QPainter painter(&img);
      QStyleOptionButton opt;
      opt.rect = img.rect();
      opt.state = QStyle::State_On | extraState;
      opt.palette.setColor(QPalette::Highlight, accent);
      opt.palette.setColor(QPalette::ButtonText, buttonText);
      qApp->style()->drawControl(QStyle::CE_PushButton, &opt, &painter);
      return img;
    };

    const QImage enabledCheckedBtn = renderPushButton(QStyle::State_Enabled);
    QVERIFY(hasColorInRect(enabledCheckedBtn, QRect(20, 0, 40, 4), isButtonText));
    QVERIFY(!hasColorInRect(enabledCheckedBtn, QRect(20, 0, 40, 4), isAccent));
    QVERIFY(!hasColorInRect(enabledCheckedBtn, QRect(35, 11, 10, 6), isButtonText));
    QVERIFY(!hasColorInRect(enabledCheckedBtn, QRect(35, 11, 10, 6), isAccent));

    const QImage disabledCheckedBtn = renderPushButton(QStyle::State_None);
    QVERIFY(!hasColorInRect(disabledCheckedBtn, QRect(0, 0, 80, 28), isButtonText));
    QVERIFY(!hasColorInRect(disabledCheckedBtn, QRect(0, 0, 80, 28), isAccent));

    QImage checkedToolImg(42, 42, QImage::Format_ARGB32_Premultiplied);
    checkedToolImg.fill(Qt::white);
    {
      QPainter painter(&checkedToolImg);
      QStyleOptionToolButton toolOpt;
      toolOpt.rect = checkedToolImg.rect();
      toolOpt.state = QStyle::State_Enabled | QStyle::State_On;
      toolOpt.palette.setColor(QPalette::Highlight, accent);
      toolOpt.palette.setColor(QPalette::ButtonText, buttonText);
      qApp->style()->drawComplexControl(QStyle::CC_ToolButton, &toolOpt, &painter);
    }
    QVERIFY(hasColorInRect(checkedToolImg, QRect(15, 0, 12, 4), isButtonText));
    QVERIFY(!hasColorInRect(checkedToolImg, QRect(15, 0, 12, 4), isAccent));
    QVERIFY(!hasColorInRect(checkedToolImg, QRect(17, 17, 8, 8), isButtonText));
    QVERIFY(!hasColorInRect(checkedToolImg, QRect(17, 17, 8, 8), isAccent));

    QImage checkedBoxImg(20, 20, QImage::Format_ARGB32_Premultiplied);
    checkedBoxImg.fill(Qt::white);
    {
      QPainter painter(&checkedBoxImg);
      QStyleOptionButton boxOpt;
      boxOpt.rect = checkedBoxImg.rect();
      boxOpt.state = QStyle::State_Enabled | QStyle::State_On;
      boxOpt.palette.setColor(QPalette::Highlight, accent);
      boxOpt.palette.setColor(QPalette::ButtonText, buttonText);
      qApp->style()->drawPrimitive(QStyle::PE_IndicatorCheckBox, &boxOpt, &painter);
    }
    QVERIFY(hasColorInRect(checkedBoxImg, QRect(0, 0, 20, 20), isButtonText));
    QVERIFY(!hasColorInRect(checkedBoxImg, QRect(0, 0, 20, 20), isAccent));

    QImage checkedRadioImg(20, 20, QImage::Format_ARGB32_Premultiplied);
    checkedRadioImg.fill(Qt::white);
    {
      QPainter painter(&checkedRadioImg);
      QStyleOptionButton radioOpt;
      radioOpt.rect = checkedRadioImg.rect();
      radioOpt.state = QStyle::State_Enabled | QStyle::State_On;
      radioOpt.palette.setColor(QPalette::Highlight, accent);
      radioOpt.palette.setColor(QPalette::ButtonText, buttonText);
      qApp->style()->drawPrimitive(QStyle::PE_IndicatorRadioButton, &radioOpt, &painter);
    }
    QVERIFY(hasColorInRect(checkedRadioImg, QRect(5, 5, 10, 10), isButtonText));
    QVERIFY(!hasColorInRect(checkedRadioImg, QRect(0, 0, 20, 20), isAccent));

    qApp->setStyleSheet(savedStyleSheet);
    if (!savedStyleName.isEmpty()) {
      if (QStyle* restored = QStyleFactory::create(savedStyleName)) {
        qApp->setStyle(restored);
      }
    }
    ColorSchemeManager::instance().reset();
  }
}

void TestUxQt::testDebugImageViewMissingFileShowsErrorWidget() {
  class DebugTranslator final : public QTranslator {
   public:
    bool isEmpty() const override { return false; }
    QString translate(const char* context, const char*, const char*, int) const override {
      return QByteArrayView(context) == "DebugImageView" ? QStringLiteral("Translated debug error") : QString();
    }
  } translator;
  QVERIFY(QCoreApplication::installTranslator(&translator));

  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DebugImageView view(AutoRemovingFile(dir.filePath("missing_debug_image.png")));
  view.setLive(true);
  QTRY_VERIFY_WITH_TIMEOUT(qobject_cast<ErrorWidget*>(view.currentWidget()) != nullptr, 5000);
  const auto* label = view.currentWidget()->findChild<QLabel*>(QStringLiteral("textLabel"));
  QVERIFY(label);
  QCOMPARE(label->text(), QStringLiteral("Translated debug error"));
  view.setLive(false);
}

void TestUxQt::testPageSelectionAccessorNullProvider() {
  PageSelectionAccessor accessor{std::shared_ptr<const PageSelectionProvider>()};
  QVERIFY(accessor.allPages().numPages() == 0);
  QVERIFY(accessor.selectedPages().empty());
}

void TestUxQt::testStyledIconPackDegenerateAndHiDpiPixmap() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());

  QFile emptySheet(dir.filePath("empty.xml"));
  QVERIFY(emptySheet.open(QIODevice::WriteOnly));
  emptySheet.write("");
  emptySheet.close();
  StyledIconPack emptyPack(emptySheet.fileName());
  QVERIFY(emptyPack.getIcon("missing").pixmap(QSize(0, 0)).isNull());

  QFile svg(dir.filePath("square.svg"));
  QVERIFY(svg.open(QIODevice::WriteOnly));
  svg.write("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 10 10\"><rect width=\"10\" height=\"10\"/></svg>");
  svg.close();

  QFile sheet(dir.filePath("icons.xml"));
  QVERIFY(sheet.open(QIODevice::WriteOnly));
  sheet.write(
      ("<icons><icon name=\"square\" styled=\"on\"><file>" + svg.fileName() + "</file></icon></icons>").toUtf8());
  sheet.close();

  const QPalette oldPalette = QGuiApplication::palette();
  QPalette palette(oldPalette);
  palette.setColor(QPalette::Normal, QPalette::WindowText, QColor(0x20, 0x80, 0x40));
  QGuiApplication::setPalette(palette);

  StyledIconPack pack(sheet.fileName());
  const QPixmap pm = pack.getIcon("square").pixmap(QSize(16, 16), 2.0);
  QGuiApplication::setPalette(oldPalette);

  QCOMPARE(pm.size(), QSize(32, 32));
  QCOMPARE(pm.devicePixelRatio(), 2.0);
  QCOMPARE(pm.toImage().pixelColor(24, 24), QColor(0x20, 0x80, 0x40));
}

void TestUxQt::testOverlayStyleHiDpiHandlePixmap() {
  const QPixmap p1 = OverlayStyle::handlePixmap(1.0);
  const QPixmap p2 = OverlayStyle::handlePixmap(2.0);
  QCOMPARE(p1.size(), QSize(16, 16));
  QCOMPARE(p2.size(), QSize(32, 32));
  QCOMPARE(p2.devicePixelRatio(), 2.0);
}

void TestUxQt::testProcessingIndicationPartialRepaintAndHideStopsTimer() {
  ProcessingIndicationWidget widget;
  widget.resize(200, 200);
  widget.show();
  widget.processingRestartedEffect();

  QImage partial(200, 200, QImage::Format_ARGB32_Premultiplied);
  partial.fill(Qt::transparent);
  widget.render(&partial, QPoint(0, 0), QRegion(0, 0, 20, 20));
  QVERIFY(partial.pixelColor(5, 5).alpha() > 0);

  struct PaintCounter : public QObject {
    int count = 0;
    bool eventFilter(QObject*, QEvent* event) override {
      if (event->type() == QEvent::Paint) {
        ++count;
      }
      return false;
    }
  } counter;
  widget.installEventFilter(&counter);
  widget.hide();
  QTest::qWait(80);
  QCOMPARE(counter.count, 0);
}
void TestUxQt::testStageListViewSafeWithoutStages() {
  StageListView view(nullptr);
  view.setBatchProcessingInProgress(true);
  view.setBatchProcessingPossible(true);
  view.resize(180, 180);
  view.setBatchProcessingInProgress(false);
  view.setPdfRowEnabled(false);
}

void TestUxQt::testZoomHandlerShortcutStack() {
  QImage img(100, 100, QImage::Format_ARGB32_Premultiplied);
  img.fill(Qt::white);
  BasicImageView view(img);

  const QList<QShortcut*> baseShortcuts = view.findChildren<QShortcut*>();
  QCOMPARE(baseShortcuts.size(), 2);
  QVERIFY(baseShortcuts[0]->isEnabled());
  QVERIFY(baseShortcuts[1]->isEnabled());

  {
    ZoomHandler topHandler(view);
    const QList<QShortcut*> allShortcuts = view.findChildren<QShortcut*>();
    QCOMPARE(allShortcuts.size(), 4);
    QVERIFY(!baseShortcuts[0]->isEnabled());
    QVERIFY(!baseShortcuts[1]->isEnabled());
  }

  QVERIFY(baseShortcuts[0]->isEnabled());
  QVERIFY(baseShortcuts[1]->isEnabled());
}

void TestUxQt::testInteractionHandlerSelfAndSiblingDeletionInDispatch() {
  struct ActionHandler : public InteractionHandler {
    std::function<void()> fn;
    int calls = 0;
    explicit ActionHandler(std::function<void()> callback) : fn(std::move(callback)) {}
    void onMousePressEvent(QMouseEvent*, InteractionState&) override {
      ++calls;
      if (fn) {
        fn();
      }
    }
  };

  InteractionHandler root;
  InteractionState state;
  std::unique_ptr<ActionHandler> victim(new ActionHandler({}));
  std::unique_ptr<ActionHandler> selfDel;
  ActionHandler afterVictim([&]() {});

  ActionHandler killer([&]() { victim.reset(); });
  selfDel = std::make_unique<ActionHandler>([&]() { selfDel.reset(); });

  root.makeLastFollower(killer);
  root.makeLastFollower(*victim);
  root.makeLastFollower(*selfDel);
  root.makeLastFollower(afterVictim);

  QMouseEvent press(QEvent::MouseButtonPress, QPointF(1, 1), QPointF(1, 1), Qt::LeftButton, Qt::LeftButton,
                    Qt::NoModifier);
  press.ignore();
  root.mousePressEvent(&press, state);

  QCOMPARE(killer.calls, 1);
  QVERIFY(!victim);
  QVERIFY(!selfDel);
  QCOMPARE(afterVictim.calls, 1);
}

void TestUxQt::testInteractiveXSplineDegenerateAndDraggableDefaults() {
  QImage img(100, 100, QImage::Format_ARGB32_Premultiplied);
  img.fill(Qt::white);
  BasicImageView view(img);
  InteractionState state;

  InteractiveXSpline splineHandler(view);
  splineHandler.proximityUpdate(QPointF(10, 10), state);
  splineHandler.removeControlPointUnderMouse();

  XSpline singlePointSpline;
  singlePointSpline.appendControlPoint(QPointF(20, 20), 0.0);
  splineHandler.setSpline(singlePointSpline);
  splineHandler.proximityUpdate(QPointF(20, 20), state);
  splineHandler.removeControlPointUnderMouse();

  DraggablePoint pt;
  pt.proximity(QPointF(0, 0));
  pt.dragInitiated(QPointF(0, 0));
  pt.dragContinuation(QPointF(10, 10), Qt::NoModifier);

  DraggableLineSegment seg;
  seg.proximity(QPointF(0, 0));
  seg.dragInitiated(QPointF(0, 0));
  seg.dragContinuation(QPointF(10, 10), Qt::NoModifier);

  DraggablePolygon poly;
  poly.proximity(QPointF(0, 0));
  poly.dragInitiated(QPointF(0, 0));
  poly.dragContinuation(QPointF(10, 10), Qt::NoModifier);

  ObjectDragHandler dragHandler(nullptr);
  dragHandler.forceEnterDragState(state, QPoint(5, 5));
}

void TestUxQt::testZoneInteractionsFixes() {
  QImage img(200, 200, QImage::Format_ARGB32_Premultiplied);
  img.fill(Qt::white);
  BasicImageView view(img);
  view.resize(400, 400);
  view.setZoomLevel(2.0);
  EditableZoneSet zones;
  ZoneInteractionContext ctx(view, zones);

  // P5-24: Empty spline in ZoneDragInteraction does not crash.
  {
    auto emptySpline = std::make_shared<EditableSpline>();
    InteractionState state;
    auto* emptyDrag = new ZoneDragInteraction(ctx, state, emptySpline, false);
    view.rootInteractionHandler().makeLastFollower(*emptyDrag);
    QMouseEvent move(QEvent::MouseMove, QPointF(20, 20), QPointF(20, 20), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    move.ignore();
    emptyDrag->mouseMoveEvent(&move, state);
    QMouseEvent rel(QEvent::MouseButtonRelease, QPointF(20, 20), QPointF(20, 20), Qt::LeftButton, Qt::NoButton,
                    Qt::NoModifier);
    rel.ignore();
    emptyDrag->mouseReleaseEvent(&rel, state);
    QVERIFY(rel.isAccepted());
  }

  // Build a valid quad spline in image coordinates.
  auto makeQuad = []() {
    auto s = std::make_shared<EditableSpline>();
    s->appendVertex(QPointF(20, 20));
    s->appendVertex(QPointF(120, 20));
    s->appendVertex(QPointF(120, 120));
    s->appendVertex(QPointF(20, 120));
    s->setBridged(true);
    return s;
  };

  // P5-19: Drift-free ZoneDragInteraction across multiple moves and event accept on release.
  {
    auto quad = makeQuad();
    zones.addZone(quad);
    InteractionState state;
    const QPointF startWidget = view.imageToWidget().map(QPointF(70, 70));
    auto* drag = new ZoneDragInteraction(ctx, state, quad, false);
    view.rootInteractionHandler().makeLastFollower(*drag);
    const QPointF step1 = startWidget + QPointF(10, 6);
    const QPointF step2 = startWidget + QPointF(24, -8);
    QMouseEvent move1(QEvent::MouseMove, step1, view.mapToGlobal(step1), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    move1.ignore();
    drag->mouseMoveEvent(&move1, state);
    QMouseEvent move2(QEvent::MouseMove, step2, view.mapToGlobal(step2), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    move2.ignore();
    drag->mouseMoveEvent(&move2, state);
    QMouseEvent rel(QEvent::MouseButtonRelease, step2, view.mapToGlobal(step2), Qt::LeftButton, Qt::NoButton,
                    Qt::NoModifier);
    rel.ignore();
    drag->mouseReleaseEvent(&rel, state);
    QVERIFY(rel.isAccepted());
    zones.removeZone(quad);
  }

  // An action can close the view before the detached handler's deferred deletion.
  {
    auto quad = makeQuad();
    zones.addZone(quad);
    InteractionState state;
    auto closingView = std::make_unique<BasicImageView>(img);
    ZoneInteractionContext closingContext(*closingView, zones);
    closingContext.setLastContextMenuScreenPos(
        closingView->mapToGlobal(closingView->imageToWidget().map(QPointF(70, 70)).toPoint()));
    auto* handler = ZoneContextMenuInteraction::create(closingContext, state, [](const auto&, const auto&) {
      return std::vector<ZoneContextMenuItem>{{QStringLiteral("Close"), [](InteractionState&) { return nullptr; }}};
    });
    QVERIFY(handler);
    closingView->rootInteractionHandler().makeLastFollower(*handler);
    QSignalSpy destroyed(handler, &QObject::destroyed);
    auto* popup = closingView->findChild<QMenu*>();
    QVERIFY(popup);
    const auto actions = popup->actions();
    QVERIFY(!actions.isEmpty());
    actions.first()->trigger();
    QVERIFY(!state.captured());
    closingView.reset();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(destroyed.count(), 1);
    zones.removeZone(quad);
  }

  // P5-20: ZoneContextMenuInteraction releases capture synchronously when menu hides.
  {
    auto quad = makeQuad();
    zones.addZone(quad);
    const QPointF centerWidget = view.imageToWidget().map(QPointF(70, 70));
    ctx.setLastContextMenuScreenPos(view.mapToGlobal(centerWidget.toPoint()));
    InteractionState state;
    ZoneContextMenuInteraction* menuInteraction = ZoneContextMenuInteraction::create(ctx, state);
    QVERIFY(menuInteraction != nullptr);
    QSignalSpy destroyedSpy(menuInteraction, &QObject::destroyed);
    view.rootInteractionHandler().makeLastFollower(*menuInteraction);
    QVERIFY(state.captured());
    QMenu* popup = qobject_cast<QMenu*>(QApplication::activePopupWidget());
    QVERIFY(popup != nullptr);
    popup->close();
    QTRY_VERIFY(!state.captured());
    QTRY_COMPARE(destroyedSpy.count(), 1);
    zones.removeZone(quad);
  }

  // P5-19 & P5-22: ZoneVertexDragInteraction Ctrl align avoids /0 on coinciding neighbor and rolls back degenerate
  // zone.
  {
    auto tri = std::make_shared<EditableSpline>();
    tri->appendVertex(QPointF(20, 20));
    tri->appendVertex(QPointF(120, 20));
    tri->appendVertex(QPointF(120, 120));
    tri->setBridged(true);
    zones.addZone(tri);
    SplineVertex::Ptr v0 = tri->firstVertex();
    SplineVertex::Ptr v1 = v0->next(SplineVertex::NO_LOOP);
    SplineVertex::Ptr v2 = v1->next(SplineVertex::NO_LOOP);
    const QPointF origV2Pos = v2->point();

    InteractionState state;
    auto* vertexDrag = new ZoneVertexDragInteraction(ctx, state, tri, v2);
    view.rootInteractionHandler().makeLastFollower(*vertexDrag);
    // Drag v2 onto line between v0 and v1 with Ctrl so all 3 points become collinear (invalid zone).
    const QPointF cursorWidget(view.mapFromGlobal(QCursor::pos()));
    const QPointF collinearWidget
        = cursorWidget + (view.imageToWidget().map(QPointF(70, 20)) - view.imageToWidget().map(origV2Pos));
    QMouseEvent moveCollinear(QEvent::MouseMove, collinearWidget, collinearWidget, Qt::NoButton, Qt::LeftButton,
                              Qt::ControlModifier);
    moveCollinear.ignore();
    vertexDrag->mouseMoveEvent(&moveCollinear, state);
    QMouseEvent rel(QEvent::MouseButtonRelease, collinearWidget, collinearWidget, Qt::LeftButton, Qt::NoButton,
                    Qt::NoModifier);
    rel.ignore();
    vertexDrag->mouseReleaseEvent(&rel, state);
    QVERIFY(rel.isAccepted());
    QCOMPARE(v2->point(), origV2Pos);
    QCOMPARE(v0->point(), QPointF(20, 20));
    QCOMPARE(v1->point(), QPointF(120, 20));
    QVERIFY(Zone(SerializableSpline(*tri)).isValid());
    zones.removeZone(tri);

    // Ctrl align when moving near neighbor at (120, 20) on quad without division by zero.
    auto quad = makeQuad();
    zones.addZone(quad);
    SplineVertex::Ptr quadV2 = quad->firstVertex()->next(SplineVertex::NO_LOOP)->next(SplineVertex::NO_LOOP);
    auto* ctrlDrag = new ZoneVertexDragInteraction(ctx, state, quad, quadV2);
    view.rootInteractionHandler().makeLastFollower(*ctrlDrag);
    const QPointF coincideWidget
        = cursorWidget + (view.imageToWidget().map(QPointF(120, 20)) - view.imageToWidget().map(quadV2->point()));
    QMouseEvent moveCtrl(QEvent::MouseMove, coincideWidget, coincideWidget, Qt::NoButton, Qt::LeftButton,
                         Qt::ControlModifier);
    moveCtrl.ignore();
    ctrlDrag->mouseMoveEvent(&moveCtrl, state);
    QVERIFY(std::isfinite(quadV2->point().x()) && std::isfinite(quadV2->point().y()));
    QMouseEvent relCtrl(QEvent::MouseButtonRelease, coincideWidget, coincideWidget, Qt::LeftButton, Qt::NoButton,
                        Qt::NoModifier);
    relCtrl.ignore();
    ctrlDrag->mouseReleaseEvent(&relCtrl, state);
    zones.removeZone(quad);
  }

  // P5-18: Painting during capture must ignore the previously hovered vertex.
  {
    auto quad = makeQuad();
    zones.addZone(quad);
    ZoneDefaultInteraction def(ctx);
    InteractionState state;
    const auto paintZones = [&] {
      QImage canvas(view.size(), QImage::Format_ARGB32_Premultiplied);
      canvas.fill(Qt::transparent);
      QPainter painter(&canvas);
      def.paint(painter, state);
      painter.end();
      return canvas;
    };
    def.proximityUpdate(view.imageToWidget().map(QPointF(120, 120)), state);
    const QImage hovered = paintZones();
    InteractionState::Captor cap;
    state.capture(cap);
    // ImageViewBase clears proximity before painting and skips the update during capture.
    state.resetProximity();
    const QImage captured = paintZones();
    QVERIFY(captured != hovered);
    QImage blank(captured.size(), captured.format());
    blank.fill(Qt::transparent);
    QVERIFY(captured != blank);
    QVERIFY(state.capturedBy(cap));
    QCOMPARE(std::distance(zones.begin(), zones.end()), std::ptrdiff_t(1));
  }
}

void TestUxQt::testZoomHandlerWheelDoubleClickAndPermitter() {
  QImage img(200, 200, QImage::Format_ARGB32_Premultiplied);
  img.fill(Qt::white);
  BasicImageView view(img);
  view.resize(400, 400);
  view.show();

  bool allowInteraction = true;
  ZoomHandler handler(view, [&allowInteraction](const InteractionState&) { return allowInteraction; });
  QCOMPARE(handler.focus(), ZoomHandler::CURSOR);
  handler.setFocus(ZoomHandler::CENTER);
  QCOMPARE(handler.focus(), ZoomHandler::CENTER);

  InteractionState state;
  // Wheel scroll up zooms in cleanly above 1.0.
  QWheelEvent wheelIn(QPointF(200, 200), view.mapToGlobal(QPoint(200, 200)), QPoint(), QPoint(0, 120), Qt::NoButton,
                      Qt::NoModifier, Qt::NoScrollPhase, false);
  wheelIn.ignore();
  static_cast<InteractionHandler&>(handler).wheelEvent(&wheelIn, state);
  QVERIFY(wheelIn.isAccepted());
  QVERIFY(view.zoomLevel() > 1.0);
  const double zoomedIn = view.zoomLevel();

  // Blocked by InteractionPermitter -> wheel does not zoom further.
  allowInteraction = false;
  QWheelEvent wheelBlocked(QPointF(200, 200), view.mapToGlobal(QPoint(200, 200)), QPoint(), QPoint(0, 120),
                           Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
  wheelBlocked.ignore();
  static_cast<InteractionHandler&>(handler).wheelEvent(&wheelBlocked, state);
  QCOMPARE(view.zoomLevel(), zoomedIn);
  allowInteraction = true;

  // Double-click disabled does not reset zoom; enabled resets back to 1.0.
  handler.setZoomAllOnDoubleClick(false);
  QMouseEvent dblClick(QEvent::MouseButtonDblClick, QPointF(200, 200), QPointF(200, 200), Qt::LeftButton,
                       Qt::LeftButton, Qt::NoModifier);
  dblClick.ignore();
  static_cast<InteractionHandler&>(handler).mouseDoubleClickEvent(&dblClick, state);
  QCOMPARE(view.zoomLevel(), zoomedIn);

  handler.setZoomAllOnDoubleClick(true);
  dblClick.ignore();
  static_cast<InteractionHandler&>(handler).mouseDoubleClickEvent(&dblClick, state);
  QCOMPARE(view.zoomLevel(), 1.0);
}

void TestUxQt::testPageScopeGroupBoxCountsOddEvenAndSelection() {
  struct StubProvider : public PageSelectionProvider {
    PageSequence pages;
    std::set<PageId> selected;
    explicit StubProvider(PageSequence seq) : pages(std::move(seq)) {}
    PageSequence allPages() const override { return pages; }
    std::set<PageId> selectedPages() const override { return selected; }
  };

  std::vector<ImageInfo> infos;
  for (int i = 0; i < 5; ++i) {
    infos.emplace_back(ImageId(QStringLiteral("scope_%1.png").arg(i)), ImageMetadata(QSize(200, 300), Dpi(300, 300)), 1,
                       false, false);
  }
  const auto projectPages = std::make_shared<ProjectPages>(infos, Qt::LeftToRight);
  const PageSequence seq = projectPages->toPageSequence(PAGE_VIEW);
  auto provider = std::make_shared<StubProvider>(seq);
  const PageSelectionAccessor accessor(provider);

  PageScopeGroupBox group;
  const auto radios = group.findChildren<QRadioButton*>();
  constexpr int kAllPages = 1;
  constexpr int kEveryOther = 4;
  constexpr int kSelected = 5;
  constexpr int kScopeCount = 7;
  QCOMPARE(radios.size(), kScopeCount);

  // Page 1 (0-based pageNo 0, odd 1-based page) shows "odd pages" for EVERY_OTHER.
  group.setPages(seq.pageAt(0).id(), accessor);
  QVERIFY(radios[kEveryOther]->text().contains(QStringLiteral("odd"), Qt::CaseInsensitive));
  radios[kAllPages]->setChecked(true);
  QVERIFY(group.isAllPages());
  QCOMPARE(group.pages().size(), size_t(5));

  // Page 2 (0-based pageNo 1, even 1-based page) switches EVERY_OTHER text to "even pages" (pages 2, 4).
  group.setPages(seq.pageAt(1).id(), accessor);
  QVERIFY(radios[kEveryOther]->text().contains(QStringLiteral("even"), Qt::CaseInsensitive));
  radios[kEveryOther]->setChecked(true);
  QCOMPARE(group.pages().size(), size_t(2));

  // Calling setPages() again on Page 1 must reset EVERY_OTHER text back to "odd pages" (pages 1, 3, 5).
  group.setPages(seq.pageAt(0).id(), accessor);
  QVERIFY(radios[kEveryOther]->text().contains(QStringLiteral("odd"), Qt::CaseInsensitive));
  radios[kEveryOther]->setChecked(true);
  QCOMPARE(group.pages().size(), size_t(3));

  // Multi-selection (> 1 page) enables and pre-selects SELECTED.
  provider->selected = {seq.pageAt(0).id(), seq.pageAt(2).id(), seq.pageAt(4).id()};
  group.setPages(seq.pageAt(0).id(), accessor);
  QVERIFY(radios[kSelected]->isEnabled());
  QVERIFY(radios[kSelected]->isChecked());
  QCOMPARE(group.pages().size(), size_t(3));
}

void TestUxQt::testStageListViewBatchAndPdfRowStates() {
  std::vector<ImageInfo> infos{ImageInfo(ImageId(QStringLiteral("stage_p1.png")),
                                         ImageMetadata(QSize(200, 300), Dpi(300, 300)), 1, false, false)};
  const auto projectPages = std::make_shared<ProjectPages>(infos, Qt::LeftToRight);
  const auto stages = std::make_shared<StageSequence>(projectPages);
  stages->startNewProject(ProjectProfile());

  StageListView view(nullptr);
  view.setStages(stages);
  view.resize(240, 320);
  view.show();

  const int pdfRow = view.pdfRow();
  QCOMPARE(pdfRow, stages->count());

  view.setBatchProcessingPossible(true);
  view.setBatchProcessingInProgress(true);
  QCoreApplication::processEvents();
  view.setBatchProcessingInProgress(false);
  view.setBatchProcessingPossible(false);

  // When PDF row is disabled, trying to select it is rejected / remains on a valid stage row.
  view.selectRow(0);
  view.setPdfRowEnabled(false);
  QVERIFY(!view.model()->flags(view.model()->index(pdfRow, 0)).testFlag(Qt::ItemIsEnabled));
  view.setPdfRowEnabled(true);
  QVERIFY(view.model()->flags(view.model()->index(pdfRow, 0)).testFlag(Qt::ItemIsEnabled));
}

void TestUxQt::testCollapsibleGroupBoxCheckable() {
  CollapsibleGroupBox group(QStringLiteral("Checkable"));
  group.setCheckable(true);
  auto* layout = new QVBoxLayout(&group);
  auto* child = new QWidget(&group);
  layout->addWidget(child);

  group.show();
  QCoreApplication::processEvents();
  QVERIFY(group.isChecked());

  group.setChecked(false);
  QCoreApplication::processEvents();
  QVERIFY(!group.isChecked());

  group.setChecked(true);
  QCoreApplication::processEvents();
  QVERIFY(group.isChecked());
}

void TestUxQt::testHiDpiImageViewBaseAndOverlay() {
  QImage img(100, 100, QImage::Format_ARGB32_Premultiplied);
  img.fill(Qt::white);
  img.setDevicePixelRatio(2.0);
  BasicImageView view(img);
  view.resize(120, 120);
  QPixmap canvas(240, 240);
  canvas.setDevicePixelRatio(2.0);
  view.render(&canvas);

  const QPixmap pm = OverlayStyle::handlePixmap(2.0);
  QCOMPARE(pm.devicePixelRatio(), 2.0);
  QCOMPARE(pm.deviceIndependentSize(), QSizeF(16.0, 16.0));
}

void TestUxQt::testApplyScopeDialogOptionsAndPages() {
  struct StubProvider : public PageSelectionProvider {
    PageSequence pages;
    std::set<PageId> selected;
    explicit StubProvider(PageSequence seq) : pages(std::move(seq)) {}
    PageSequence allPages() const override { return pages; }
    std::set<PageId> selectedPages() const override { return selected; }
  };

  std::vector<ImageInfo> infos;
  for (int i = 0; i < 3; ++i) {
    infos.emplace_back(ImageId(QStringLiteral("scope_dlg_%1.png").arg(i)),
                       ImageMetadata(QSize(200, 300), Dpi(300, 300)), 1, false, false);
  }
  const auto projectPages = std::make_shared<ProjectPages>(infos, Qt::LeftToRight);
  const PageSequence seq = projectPages->toPageSequence(PAGE_VIEW);
  const PageSelectionAccessor accessor(std::make_shared<StubProvider>(seq));

  // 0-option dialog: THIS_PAGE emits empty set by default; ALL_PAGES emits all 3 pages.
  {
    ApplyScopeDialog dialog(nullptr, seq.pageAt(0).id(), accessor, {QStringLiteral("Apply Test"), {}});
    QCOMPARE(dialog.windowTitle(), QStringLiteral("Apply Test"));
    QVERIFY(dialog.findChild<QGroupBox*>(QStringLiteral("optionsBox")) == nullptr);
    auto* box = dialog.findChild<QDialogButtonBox*>(QStringLiteral("buttonBox"));
    QVERIFY(box && box->button(QDialogButtonBox::Ok)->isEnabled());

    std::set<PageId> emitted{seq.pageAt(0).id()};
    QObject::connect(&dialog, &ApplyScopeDialog::applied, [&emitted](const std::set<PageId>& p) { emitted = p; });
    box->button(QDialogButtonBox::Ok)->click();
    QVERIFY(emitted.empty());

    const auto radios = dialog.findChildren<QRadioButton*>();
    QVERIFY(radios.size() >= 2);
    radios[1]->setChecked(true);  // ALL_PAGES
    box->button(QDialogButtonBox::Ok)->click();
    QCOMPARE(emitted.size(), size_t(3));
  }

  // includeThisPage = true emits {curPage} on THIS_PAGE.
  {
    ApplyScopeDialog dialog(nullptr, seq.pageAt(1).id(), accessor,
                            {QStringLiteral("Include Self"), {}, Qt::Vertical, true});
    std::set<PageId> emitted;
    QObject::connect(&dialog, &ApplyScopeDialog::applied, [&emitted](const std::set<PageId>& p) { emitted = p; });
    dialog.findChild<QDialogButtonBox*>(QStringLiteral("buttonBox"))->button(QDialogButtonBox::Ok)->click();
    QCOMPARE(emitted, std::set<PageId>{seq.pageAt(1).id()});
  }

  // Vertical 2-option dialog: OK disabled when all options unchecked; objectName/toolTip applied.
  {
    ApplyScopeDialog dialog(nullptr, seq.pageAt(0).id(), accessor,
                            {QStringLiteral("Two Options"),
                             {{QStringLiteral("First"), QStringLiteral("First tip"), true, "optFirst"},
                              {QStringLiteral("Second"), QStringLiteral("Second tip"), false, "optSecond"}}});
    auto* first = dialog.findChild<QCheckBox*>(QStringLiteral("optFirst"));
    auto* second = dialog.findChild<QCheckBox*>(QStringLiteral("optSecond"));
    auto* okButton = dialog.findChild<QDialogButtonBox*>(QStringLiteral("buttonBox"))->button(QDialogButtonBox::Ok);
    QVERIFY(first && second && okButton);
    QCOMPARE(first->toolTip(), QStringLiteral("First tip"));
    QVERIFY(dialog.isOptionChecked(0));
    QVERIFY(!dialog.isOptionChecked(1));
    QVERIFY(okButton->isEnabled());

    first->setChecked(false);
    QVERIFY(!okButton->isEnabled());
    second->setChecked(true);
    QVERIFY(okButton->isEnabled());
    QVERIFY(!dialog.isOptionChecked(0));
    QVERIFY(dialog.isOptionChecked(1));
  }

  // Horizontal 4-option dialog uses QHBoxLayout and disables OK when all 4 unchecked.
  {
    ApplyScopeDialog dialog(
        nullptr, seq.pageAt(0).id(), accessor,
        {QStringLiteral("Margins"),
         {{QStringLiteral("L"), {}}, {QStringLiteral("R"), {}}, {QStringLiteral("T"), {}}, {QStringLiteral("B"), {}}},
         Qt::Horizontal});
    auto* optionsBox = dialog.findChild<QGroupBox*>(QStringLiteral("optionsBox"));
    QVERIFY(optionsBox != nullptr);
    QVERIFY(qobject_cast<QHBoxLayout*>(optionsBox->layout()) != nullptr);
    auto* okButton = dialog.findChild<QDialogButtonBox*>(QStringLiteral("buttonBox"))->button(QDialogButtonBox::Ok);
    const auto checkBoxes = optionsBox->findChildren<QCheckBox*>();
    for (QCheckBox* cb : checkBoxes) {
      cb->setChecked(false);
    }
    QVERIFY(!okButton->isEnabled());
  }
}
