// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "PictureZoneEditor.h"

#include <Constants.h>
#include <GrayImage.h>
#include <OverlayStyle.h>
#include <Transform.h>

#include <QPainter>
#include <QPointer>
#include <functional>
#include <utility>

#include "../OutputMargins.h"
#include "../PictureLayerProperty.h"
#include "../Settings.h"
#include "BackgroundExecutor.h"
#include "ImagePresentation.h"
#include "ImageTransformation.h"
#include "PictureZonePropDialog.h"
#include "PixmapRenderer.h"
#include "TaskStatus.h"
#include "Zone.h"
#include "ZoneSet.h"

namespace output {
static const QRgb maskColor = OverlayStyle::primary().rgba();

using namespace imageproc;


PictureZoneEditor::PictureZoneEditor(const QImage& image,
                                     const ImagePixmapUnion& downscaledImage,
                                     const imageproc::BinaryImage& pictureMask,
                                     const QTransform& imageToVirt,
                                     const QPolygonF& virtDisplayArea,
                                     const PageId& pageId,
                                     std::shared_ptr<Settings> settings)
    : ZoneEditorBase(image, downscaledImage, ImagePresentation(imageToVirt, virtDisplayArea), OutputMargins()),
      m_dragHandler(*this),
      m_zoomHandler(*this),
      m_origPictureMask(pictureMask),
      m_pictureMaskAnimationPhase(270),
      m_pageId(pageId),
      m_settings(std::move(settings)) {
  zones().setDefaultProperties(m_settings->defaultPictureZoneProperties());

  setMouseTracking(true);

  context().setShowPropertiesCommand(std::bind(&PictureZoneEditor::showPropertiesDialog, this, std::placeholders::_1));

  connect(&zones(), &EditableZoneSet::committed, this, &PictureZoneEditor::commitZones);

  makeLastFollower(*context().createDefaultInteraction());

  rootInteractionHandler().makeLastFollower(*this);

  // We want these handlers after zone interaction handlers,
  // as some of those have their own drag and zoom handlers,
  // which need to get events before these standard ones.
  rootInteractionHandler().makeLastFollower(m_dragHandler);
  rootInteractionHandler().makeLastFollower(m_zoomHandler);

  connect(&m_pictureMaskAnimateTimer, &QTimer::timeout, this, &PictureZoneEditor::advancePictureMaskAnimation);
  m_pictureMaskAnimateTimer.setSingleShot(true);
  m_pictureMaskAnimateTimer.setInterval(120);

  connect(&m_pictureMaskRebuildTimer, &QTimer::timeout, this, &PictureZoneEditor::initiateBuildingScreenPictureMask);
  m_pictureMaskRebuildTimer.setSingleShot(true);
  m_pictureMaskRebuildTimer.setInterval(150);

  for (const Zone& zone : m_settings->pictureZonesForPage(pageId)) {
    auto spline = std::make_shared<EditableSpline>(zone.spline());
    zones().addZone(spline, zone.properties());
  }
}

PictureZoneEditor::~PictureZoneEditor() {
  m_pictureMaskRebuildTimer.stop();
  m_pictureMaskAnimateTimer.stop();
  if (m_maskTransformTask) {
    m_maskTransformTask->cancel();
    m_maskTransformTask.reset();
  }
  m_settings->setDefaultPictureZoneProperties(zones().defaultProperties());
}

void PictureZoneEditor::onPaint(QPainter& painter, const InteractionState& /*interaction*/) {
  painter.setWorldTransform(QTransform());
  painter.setRenderHint(QPainter::Antialiasing);

  if (!validateScreenPictureMask()) {
    m_pictureMaskAnimateTimer.stop();
    schedulePictureMaskRebuild();
  } else if (m_screenPictureMaskEmpty || m_screenPictureMask.isNull() || m_screenPictureMask.rect().isEmpty()) {
    m_pictureMaskAnimateTimer.stop();
  } else {
    const double sn = std::sin(constants::DEG2RAD * m_pictureMaskAnimationPhase);
    const double scale = 0.5 * (sn + 1.0);  // 0 .. 1
    const double opacity = 0.35 * scale + 0.15;

    QPixmap mask(m_screenPictureMask.rect().size());
    mask.fill(Qt::transparent);

    {
      QPainter maskPainter(&mask);
      maskPainter.drawPixmap(QPoint(0, 0), m_screenPictureMask);
      maskPainter.translate(-m_screenPictureMaskOrigin);
      paintOverPictureMask(maskPainter);
    }

    painter.setOpacity(opacity);
    painter.drawPixmap(m_screenPictureMaskOrigin, mask);
    painter.setOpacity(1.0);

    if (!m_pictureMaskAnimateTimer.isActive()) {
      m_pictureMaskAnimateTimer.start();
    }
  }
}

void PictureZoneEditor::advancePictureMaskAnimation() {
  m_pictureMaskAnimationPhase = (m_pictureMaskAnimationPhase + 40) % 360;
  updateViewport();
}

bool PictureZoneEditor::validateScreenPictureMask() const {
  return !m_screenPictureMask.isNull() && m_screenPictureMaskXform == virtualToWidget();
}

void PictureZoneEditor::schedulePictureMaskRebuild() {
  if (m_maskTransformTask && (m_screenPictureMaskXform == virtualToWidget())) {
    // Already being built for the current view.
    return;
  }
  if (!m_pictureMaskRebuildTimer.isActive() || (m_potentialPictureMaskXform != virtualToWidget())) {
    if (m_maskTransformTask) {
      m_maskTransformTask->cancel();
      m_maskTransformTask.reset();
    }
    m_potentialPictureMaskXform = virtualToWidget();
  }
  m_pictureMaskRebuildTimer.start();
}

void PictureZoneEditor::initiateBuildingScreenPictureMask() {
  if (validateScreenPictureMask()) {
    return;
  }

  m_screenPictureMask = QPixmap();
  m_screenPictureMaskEmpty = false;
  m_pictureMaskAnimateTimer.stop();

  if (m_maskTransformTask) {
    m_maskTransformTask->cancel();
    m_maskTransformTask.reset();
  }

  const QTransform xform(virtualToWidget());
  auto cancelHandle = std::make_shared<CancelToken>();
  m_maskTransformTask = cancelHandle;
  m_screenPictureMaskXform = xform;

  QPointer<PictureZoneEditor> editor(this);
  const BinaryImage origMask = m_origPictureMask;
  const QSize targetSize = viewport()->size();
  backgroundExecutor().enqueueTask(makeCommand<BackgroundExecutor::TaskResultPtr>(
      [editor, cancelHandle, origMask, xform, targetSize]() -> BackgroundExecutor::TaskResultPtr {
        if (cancelHandle->isCancelled()) {
          return nullptr;
        }
        // Limited to the target size, so the mask is never larger than the image shown.
        const QRect targetRect(xform.map(QRectF(origMask.rect()))
                                   .boundingRect()
                                   .toRect()
                                   .intersected(QRect(QPoint(0, 0), targetSize)));
        const QImage grayMask(transformToGray(origMask.toQImage(), xform, targetRect,
                                              OutsidePixels::assumeWeakColor(Qt::black), QSizeF(0.0, 0.0)));
        if (cancelHandle->isCancelled()) {
          return nullptr;
        }
        QImage mask(grayMask.size(), QImage::Format_ARGB32_Premultiplied);
        mask.fill(maskColor);
        mask.setAlphaChannel(grayMask);
        const QPoint origin = targetRect.topLeft();
        return makeCommand<void>([editor, cancelHandle, origin, mask]() {
          if (editor && !cancelHandle->isCancelled()) {
            editor->screenPictureMaskBuilt(origin, mask);
          }
        });
      }));
}

void PictureZoneEditor::screenPictureMaskBuilt(const QPoint& origin, const QImage& mask) {
  if (mask.isNull()) {
    // The image is out of view. A transparent pixel keeps it from being built again and again.
    QPixmap empty(1, 1);
    empty.fill(Qt::transparent);
    m_screenPictureMask = empty;
    m_screenPictureMaskEmpty = true;
    m_pictureMaskAnimateTimer.stop();
  } else {
    m_screenPictureMask = QPixmap::fromImage(mask);
    m_screenPictureMaskEmpty = false;
  }
  m_screenPictureMaskOrigin = origin;
  m_pictureMaskAnimationPhase = 270;

  m_maskTransformTask.reset();
  updateViewport();
}

void PictureZoneEditor::paintOverPictureMask(QPainter& painter) {
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setTransform(imageToVirtual() * virtualToWidget(), true);
  painter.setPen(Qt::NoPen);
  painter.setBrush(QColor(maskColor));

  using PLP = PictureLayerProperty;
  const auto drawZones = [&](const PLP::Layer layer, const QPainter::CompositionMode mode) {
    painter.setCompositionMode(mode);
    for (const EditableZoneSet::Zone& zone : zones()) {
      if (zone.properties()->locateOrDefault<PLP>()->layer() == layer) {
        painter.drawPolygon(zone.spline()->toPolygon(), Qt::WindingFill);
      }
    }
  };

  // In the order of OutputGenerator. The foreground and background zones look the same here,
  // as the preview has no content mask to tell them apart.
  drawZones(PLP::ZONEERASER1, QPainter::CompositionMode_Clear);
  drawZones(PLP::ZONEFG, QPainter::CompositionMode_SourceOver);
  drawZones(PLP::ZONEBG, QPainter::CompositionMode_SourceOver);
  drawZones(PLP::ZONEPAINTER2, QPainter::CompositionMode_SourceOver);
  drawZones(PLP::ZONEERASER3, QPainter::CompositionMode_Clear);
}

void PictureZoneEditor::showPropertiesDialog(const EditableZoneSet::Zone& zone) {
  // A deep copy, for restoring the properties if the dialog is cancelled.
  PropertySet savedProperties(*zone.properties());

  PictureZonePropDialog dialog(zone.properties(), this);
  // We can't connect to the update() slot directly, as since some time,
  // Qt ignores such update requests on inactive windows. Updating
  // it through a proxy slot does work though.
  connect(&dialog, &PictureZonePropDialog::updated, this, &PictureZoneEditor::updateRequested);

  if (dialog.exec() == QDialog::Accepted) {
    zones().setDefaultProperties(*zone.properties());
    zones().commit();
    m_settings->setDefaultPictureZoneProperties(zones().defaultProperties());
  } else {
    zone.properties()->swap(savedProperties);
    updateViewport();
  }
}

void PictureZoneEditor::commitZones() {
  ZoneSet zones;

  for (const EditableZoneSet::Zone& zone : this->zones()) {
    zones.add(Zone(*zone.spline(), *zone.properties()));
  }

  m_settings->setPictureZones(m_pageId, zones);

  emit invalidateThumbnail(m_pageId);
}

void PictureZoneEditor::updateRequested() {
  updateViewport();
}
}  // namespace output
