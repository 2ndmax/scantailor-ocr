// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ZoneInteractionContext.h"

#include "ZoneContextMenuInteraction.h"
#include "ZoneCreationInteraction.h"
#include "ZoneDefaultInteraction.h"
#include "ZoneDragInteraction.h"
#include "ZoneVertexDragInteraction.h"

ZoneInteractionContext::ZoneInteractionContext(ImageViewBase& imageView, EditableZoneSet& zones)
    : m_imageView(imageView),
      m_zones(zones),
      m_defaultInteractionCreator([this] { return createStdDefaultInteraction(); }),
      m_zoneCreationInteractionCreator([this](InteractionState& interaction, QPoint widgetPos) {
        return createStdZoneCreationInteraction(interaction, widgetPos);
      }),
      m_vertexDragInteractionCreator(
          [this](InteractionState& interaction, const EditableSpline::Ptr& spline, const SplineVertex::Ptr& vertex) {
            return createStdVertexDragInteraction(interaction, spline, vertex);
          }),
      m_zoneDragInteractionCreator(
          [this](InteractionState& interaction, const EditableSpline::Ptr& spline, const bool isNewCopy) {
            return createStdZoneDragInteraction(interaction, spline, isNewCopy);
          }),
      m_contextMenuInteractionCreator(
          [this](InteractionState& interaction) { return createStdContextMenuInteraction(interaction); }),
      m_showPropertiesCommand(&ZoneInteractionContext::showPropertiesStub),
      m_zoneCreationMode(ZoneCreationMode::POLYGONAL) {}

ZoneInteractionContext::~ZoneInteractionContext() = default;

InteractionHandler* ZoneInteractionContext::createStdDefaultInteraction() {
  return new ZoneDefaultInteraction(*this);
}

InteractionHandler* ZoneInteractionContext::createStdZoneCreationInteraction(InteractionState& interaction,
                                                                             QPoint widgetPos) {
  return new ZoneCreationInteraction(*this, interaction, widgetPos);
}

InteractionHandler* ZoneInteractionContext::createStdVertexDragInteraction(InteractionState& interaction,
                                                                           const EditableSpline::Ptr& spline,
                                                                           const SplineVertex::Ptr& vertex) {
  return new ZoneVertexDragInteraction(*this, interaction, spline, vertex);
}

InteractionHandler* ZoneInteractionContext::createStdZoneDragInteraction(InteractionState& interaction,
                                                                         const EditableSpline::Ptr& spline,
                                                                         const bool isNewCopy) {
  return new ZoneDragInteraction(*this, interaction, spline, isNewCopy);
}

InteractionHandler* ZoneInteractionContext::createStdContextMenuInteraction(InteractionState& interaction) {
  return ZoneContextMenuInteraction::create(*this, interaction);
}
