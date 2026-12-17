// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ThumbnailSequence.h"

#include <ApplicationSettings.h>
#include <core/gui/IconProvider.h>

#include <QApplication>
#include <QFileInfo>
#include <QGraphicsScene>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsView>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPointer>
#include <QRubberBand>
#include <QStyleOptionGraphicsItem>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QMessageBox>
#include <algorithm>
#include <functional>
#include <memory>
#include <unordered_map>
#include <utility>

#include "ColorSchemeManager.h"
#include "IncompleteThumbnail.h"
#include "PageSelectionModel.h"
#include "PageSequence.h"
#include "ThumbnailFactory.h"

class ThumbnailSequence::GraphicsScene : public QGraphicsScene {
 public:
  using ContextMenuEventCallback = std::function<void(QGraphicsSceneContextMenuEvent*)>;

  void setContextMenuEventCallback(ContextMenuEventCallback callback) {
    m_contextMenuEventCallback = std::move(callback);
  }

 protected:
  void contextMenuEvent(QGraphicsSceneContextMenuEvent* event) override {
    QGraphicsScene::contextMenuEvent(event);

    if (!event->isAccepted() && m_contextMenuEventCallback) {
      m_contextMenuEventCallback(event);
    }
  }

 private:
  ContextMenuEventCallback m_contextMenuEventCallback;
};


class ThumbnailSequence::Impl {
 public:
  Impl(ThumbnailSequence& owner, const QSizeF& maxLogicalThumbSize, ViewMode viewMode);

  ~Impl();

  void setThumbnailFactory(std::shared_ptr<ThumbnailFactory> factory);

  void attachView(QGraphicsView* view);

  void reset(const PageSequence& pages,
             SelectionAction selectionAction,
             std::shared_ptr<const PageOrderProvider> provider);

  void updateSceneItemsPos();

  void invalidateThumbnail(const PageId& pageId);

  void invalidateThumbnail(const PageInfo& pageInfo);

  void invalidateAllThumbnails();

  bool setSelection(const PageId& pageId, SelectionAction selectionAction);

  void selectPages(const std::set<PageId>& pages, const PageId& leader);

  void insert(const PageInfo& newPage, BeforeOrAfter beforeOrAfter, const ImageId& image);

  void removePages(const std::set<PageId>& pagesToRemove);

  QRectF selectionLeaderSceneRect() const;

  using Change = PageSelectionModel::Change;
  void applyChange(const Change& change, SelectionFlags flags, bool reportRedundant = true);
  void notifyLeader(SelectionFlags flags);
  void refreshAppearance(const PageId& id);

  void contextMenuRequested(const PageId& id, const QPoint& pos) {
    emit m_owner.pageContextMenuRequested(m_model.page(id), pos, m_model.isSelected(id));
  }
  void itemSelectedByUser(CompositeItem* compositeItem, Qt::KeyboardModifiers modifiers);

  const QSizeF& getMaxLogicalThumbSize() const;

  void setMaxLogicalThumbSize(const QSizeF& size);

  ViewMode getViewMode() const;

  void setViewMode(ViewMode mode);

  void setSelectionModeEnabled(bool enabled);

  void extendSelectionBySceneRect(const QRectF& sceneRect);

  static bool isDescendantOfCompositeItem(QGraphicsItem* item);

  class ViewportRubberBandFilter;

  using Iterator = std::vector<PageSelectionModel::Entry>::const_iterator;
  void sceneContextMenuEvent(QGraphicsSceneContextMenuEvent* evt);
  CompositeItem* recreate(const PageInfo& page);

  std::unique_ptr<QGraphicsItem> getThumbnail(const PageInfo& pageInfo);

  std::unique_ptr<LabelGroup> getLabelGroup(const PageInfo& pageInfo);

  void commitSceneRect();

  int getGraphicsViewWidth() const;

  struct RowMetrics {
    int itemCount = 0;
    double sumItemWidths = 0;
  };

  RowMetrics measureRow(Iterator rowBegin, Iterator rowEnd, int viewWidth) const;

  double layoutRow(Iterator& ordIt, int itemsInRow, double sumItemWidths, int viewWidth, double yOffset);

  void alignThumbnailMarks(bool severalInRow);

  bool cancelingSelectionAccepted();

  static const int SPACING = 3;
  ThumbnailSequence& m_owner;
  QSizeF m_maxLogicalThumbSize;
  ViewMode m_viewMode;
  PageSelectionModel m_model;
  std::shared_ptr<ThumbnailFactory> m_factory;
  // The scene owns the graphics items. They are never used as page identities.
  std::unordered_map<PageId, CompositeItem*> m_composites;
  GraphicsScene m_graphicsScene;
  QRectF m_sceneRect;
  bool m_selectionMode;
  bool m_selectionQuestionOpen = false;

  std::unique_ptr<ViewportRubberBandFilter> m_rubberBandFilter;
};


class ThumbnailSequence::Impl::ViewportRubberBandFilter : public QObject {
 public:
  explicit ViewportRubberBandFilter(Impl* impl, QGraphicsView* view);

  ~ViewportRubberBandFilter() override;

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  Impl* m_impl;
  QPointer<QGraphicsView> m_view;  // Null once the view is gone.
  // The viewport owns the rubber band (Qt parent); the filter only deletes it if it outlives the filter.
  QPointer<QRubberBand> m_rubberBand;
  QPoint m_origin;
  bool m_active = false;
};


class ThumbnailSequence::PlaceholderThumb : public QGraphicsItem {
 public:
  PlaceholderThumb(const QSizeF& maxSize);

  virtual QRectF boundingRect() const;

  virtual void paint(QPainter* painter, const QStyleOptionGraphicsItem* option, QWidget* widget);

 private:
  QSizeF m_maxSize;
};


class ThumbnailSequence::LabelGroup : public QGraphicsItemGroup {
 public:
  LabelGroup(std::unique_ptr<QGraphicsSimpleTextItem> normalLabel,
             std::unique_ptr<QGraphicsSimpleTextItem> boldLabel,
             std::unique_ptr<QGraphicsPixmapItem> pixmap = nullptr,
             std::unique_ptr<QGraphicsPixmapItem> pixmapSelected = nullptr);

  void updateAppearance(bool selected, bool selectionLeader);

 private:
  QGraphicsSimpleTextItem* m_normalLabel;
  QGraphicsSimpleTextItem* m_boldLabel;
  QGraphicsPixmapItem* m_pixmap;
  QGraphicsPixmapItem* m_pixmapSelected;
};


class ThumbnailSequence::CompositeItem : public QGraphicsItemGroup {
 public:
  CompositeItem(ThumbnailSequence::Impl& owner,
                const PageId& id,
                std::unique_ptr<QGraphicsItem> thumbnail,
                std::unique_ptr<LabelGroup> labelGroup);

  const PageId& pageId() const { return m_id; }

  bool incompleteThumbnail() const;

  QGraphicsItem* thumbnail() const { return m_thumb; }

  QGraphicsItem* labelGroup() const { return m_labelGroup; }

  void updateSceneRect(QRectF& sceneRect);

  void updateAppearance(bool selected, bool selectionLeader);

  QRectF boundingRect() const override;

  void paint(QPainter* painter, const QStyleOptionGraphicsItem* option, QWidget* widget) override;

 protected:
  void contextMenuEvent(QGraphicsSceneContextMenuEvent* event) override;

  void mousePressEvent(QGraphicsSceneMouseEvent* event) override;

 private:
  // We no longer use QGraphicsView's selection mechanism, so we
  // shadow isSelected() and setSelected() with unimplemented private
  // functions. Just to be safe.
  bool isSelected() const;

  void setSelected(bool selected);

  ThumbnailSequence::Impl& m_owner;
  PageId m_id;
  QGraphicsItem* m_thumb;
  LabelGroup* m_labelGroup;
};


/*============================= ThumbnailSequence ===========================*/

ThumbnailSequence::ThumbnailSequence(const QSizeF& maxLogicalThumbSize, const ViewMode viewMode)
    : m_impl(std::make_unique<Impl>(*this, maxLogicalThumbSize, viewMode)) {}

ThumbnailSequence::~ThumbnailSequence() {}

void ThumbnailSequence::setThumbnailFactory(std::shared_ptr<ThumbnailFactory> factory) {
  m_impl->setThumbnailFactory(std::move(factory));
}

void ThumbnailSequence::attachView(QGraphicsView* const view) {
  m_impl->attachView(view);
}

void ThumbnailSequence::reset(const PageSequence& pages,
                              const SelectionAction selectionAction,
                              std::shared_ptr<const PageOrderProvider> orderProvider) {
  m_impl->reset(pages, selectionAction, std::move(orderProvider));
}

std::shared_ptr<const PageOrderProvider> ThumbnailSequence::pageOrderProvider() const {
  return m_impl->m_model.orderProvider();
}

PageSequence ThumbnailSequence::toPageSequence() const {
  return m_impl->m_model.toPageSequence();
}

void ThumbnailSequence::invalidateThumbnail(const PageId& pageId) {
  m_impl->invalidateThumbnail(pageId);
}

void ThumbnailSequence::invalidateThumbnail(const PageInfo& pageInfo) {
  m_impl->invalidateThumbnail(pageInfo);
}

void ThumbnailSequence::invalidateAllThumbnails() {
  m_impl->invalidateAllThumbnails();
}

bool ThumbnailSequence::setSelection(const PageId& pageId, const SelectionAction selectionAction) {
  return m_impl->setSelection(pageId, selectionAction);
}

void ThumbnailSequence::selectPages(const std::set<PageId>& pages, const PageId& leader) {
  m_impl->selectPages(pages, leader);
}

PageInfo ThumbnailSequence::selectionLeader() const {
  return m_impl->m_model.page(m_impl->m_model.leader());
}

PageInfo ThumbnailSequence::prevPage(const PageId& referencePage) const {
  return m_impl->m_model.neighbour(referencePage, PageSelectionModel::Direction::Previous);
}

PageInfo ThumbnailSequence::nextPage(const PageId& referencePage) const {
  return m_impl->m_model.neighbour(referencePage, PageSelectionModel::Direction::Next);
}

PageInfo ThumbnailSequence::prevSelectedPage(const PageId& referencePage) const {
  return m_impl->m_model.neighbour(referencePage, PageSelectionModel::Direction::Previous, true);
}

PageInfo ThumbnailSequence::nextSelectedPage(const PageId& referencePage) const {
  return m_impl->m_model.neighbour(referencePage, PageSelectionModel::Direction::Next, true);
}

PageInfo ThumbnailSequence::firstPage() const {
  const auto& pages = m_impl->m_model.entries();
  return pages.empty() ? PageInfo() : pages.front().info;
}

PageInfo ThumbnailSequence::lastPage() const {
  const auto& pages = m_impl->m_model.entries();
  return pages.empty() ? PageInfo() : pages.back().info;
}

void ThumbnailSequence::insert(const PageInfo& newPage, BeforeOrAfter beforeOrAfter, const ImageId& image) {
  m_impl->insert(newPage, beforeOrAfter, image);
}

void ThumbnailSequence::removePages(const std::set<PageId>& pages) {
  m_impl->removePages(pages);
}

QRectF ThumbnailSequence::selectionLeaderSceneRect() const {
  return m_impl->selectionLeaderSceneRect();
}

std::set<PageId> ThumbnailSequence::selectedItems() const {
  return m_impl->m_model.selected();
}

void ThumbnailSequence::emitNewSelectionLeader(const PageInfo& pageInfo,
                                               const CompositeItem* composite,
                                               const SelectionFlags flags) {
  const QRectF thumbRect(composite->mapToScene(composite->boundingRect()).boundingRect());
  emit newSelectionLeader(pageInfo, thumbRect, flags);
}

const QSizeF& ThumbnailSequence::getMaxLogicalThumbSize() const {
  return m_impl->getMaxLogicalThumbSize();
}

void ThumbnailSequence::setMaxLogicalThumbSize(const QSizeF& size) {
  m_impl->setMaxLogicalThumbSize(size);
}

void ThumbnailSequence::updateSceneItemsPos() {
  m_impl->updateSceneItemsPos();
}

ThumbnailSequence::ViewMode ThumbnailSequence::getViewMode() const {
  return m_impl->getViewMode();
}

void ThumbnailSequence::setViewMode(ThumbnailSequence::ViewMode mode) {
  m_impl->setViewMode(mode);
}

bool ThumbnailSequence::isSelectionQuestionOpen() const {
  return m_impl->m_selectionQuestionOpen;
}

void ThumbnailSequence::setSelectionModeEnabled(bool enabled) {
  m_impl->setSelectionModeEnabled(enabled);
}

/*======================== ThumbnailSequence::Impl ==========================*/

ThumbnailSequence::Impl::Impl(ThumbnailSequence& owner, const QSizeF& maxLogicalThumbSize, const ViewMode viewMode)
    : m_owner(owner), m_maxLogicalThumbSize(maxLogicalThumbSize), m_viewMode(viewMode), m_selectionMode(false) {
  m_graphicsScene.setContextMenuEventCallback(
      [&](QGraphicsSceneContextMenuEvent* evt) { this->sceneContextMenuEvent(evt); });
}

ThumbnailSequence::Impl::~Impl() {
  m_rubberBandFilter.reset();
}

void ThumbnailSequence::Impl::setThumbnailFactory(std::shared_ptr<ThumbnailFactory> factory) {
  m_factory = std::move(factory);
}

void ThumbnailSequence::Impl::attachView(QGraphicsView* const view) {
  m_rubberBandFilter.reset();
  view->setScene(&m_graphicsScene);
  m_rubberBandFilter = std::make_unique<ViewportRubberBandFilter>(this, view);
}

void ThumbnailSequence::Impl::reset(const PageSequence& pages,
                                    const SelectionAction selectionAction,
                                    std::shared_ptr<const PageOrderProvider> orderProvider) {
  m_graphicsScene.clear();
  m_composites.clear();
  m_composites.reserve(pages.numPages());
  m_model.reset(pages, selectionAction == KEEP_SELECTION, std::move(orderProvider));
  invalidateAllThumbnails();
  notifyLeader(DEFAULT_SELECTION_FLAGS);
}

void ThumbnailSequence::Impl::invalidateThumbnail(const PageId& pageId) {
  invalidateThumbnail(m_model.page(pageId));
}

void ThumbnailSequence::Impl::invalidateThumbnail(const PageInfo& pageInfo) {
  const auto it = m_composites.find(pageInfo.id());
  if (it == m_composites.end()) {
    return;
  }
  const auto oldSize = it->second->boundingRect().size();
  const auto oldPos = it->second->pos();
  auto* item = recreate(pageInfo);
  m_model.update(pageInfo, item->incompleteThumbnail());
  updateSceneItemsPos();
  if (m_model.leader() == pageInfo.id() && (oldSize != item->boundingRect().size() || oldPos != item->pos())) {
    // Re-sorting should not pull the viewport away from the area being edited.
    notifyLeader(REDUNDANT_SELECTION | AVOID_SCROLLING_TO);
  }
}

int ThumbnailSequence::Impl::getGraphicsViewWidth() const {
  int viewWidth = 0;
  const QList<QGraphicsView*> views = m_graphicsScene.views();
  if (!views.isEmpty()) {
    QGraphicsView* gv = views.first();
    viewWidth = gv->width();
    viewWidth -= gv->style()->pixelMetric(QStyle::PM_ScrollBarExtent);
    if (gv->style()->styleHint(QStyle::SH_ScrollView_FrameOnlyAroundContents, 0, gv)) {
      viewWidth -= gv->frameWidth() * 2;
    }
  }
  return viewWidth;
}

ThumbnailSequence::Impl::RowMetrics ThumbnailSequence::Impl::measureRow(const Iterator rowBegin,
                                                                        const Iterator rowEnd,
                                                                        const int viewWidth) const {
  if (m_viewMode != MULTI_COLUMN) {
    return {1, m_composites.at(rowBegin->id())->boundingRect().width()};
  }

  // Determine how many items can fit into the current row.
  int itemsInRow = 0;
  double sumItemWidths = 0;
  double xOffset = SPACING;
  for (Iterator rowIt = rowBegin; rowIt != rowEnd; ++rowIt) {
    const double itemWidth = m_composites.at(rowIt->id())->boundingRect().width();
    xOffset += itemWidth + SPACING;
    if (xOffset > viewWidth) {
      if (itemsInRow == 0) {
        // At least one page must be in a row.
        return {1, itemWidth};
      }
      break;
    }
    ++itemsInRow;
    sumItemWidths += itemWidth;
  }
  return {itemsInRow, sumItemWidths};
}

double ThumbnailSequence::Impl::layoutRow(Iterator& ordIt,
                                          int itemsInRow,
                                          const double sumItemWidths,
                                          const int viewWidth,
                                          const double yOffset) {
  // Split free space between the items in the current row.
  const double adjSpacing = std::floor((viewWidth - sumItemWidths) / (itemsInRow + 1));
  double xOffset = adjSpacing;
  double nextYOffset = 0;
  for (; itemsInRow > 0; --itemsInRow, ++ordIt) {
    CompositeItem* composite = m_composites.at(ordIt->id());
    composite->setPos(xOffset, yOffset);
    composite->updateSceneRect(m_sceneRect);
    xOffset += composite->boundingRect().width() + adjSpacing;
    nextYOffset = std::max(composite->boundingRect().height() + SPACING, nextYOffset);
  }
  return nextYOffset;
}

void ThumbnailSequence::Impl::alignThumbnailMarks(const bool severalInRow) {
  // With one tile in each row, the marks of all thumbnails line up at the right edge of the tiles,
  // given by the thumbnails and the labels below them. The labels are the same in all steps, so the
  // marks stay in place when the step changes. With several tiles in a row, each mark stays at its
  // own thumbnail. Placeholders, as wide as the maximum, don't count.
  double marksRight = 0;
  if (!severalInRow) {
    for (const auto& entry : m_composites) {
      const auto* item = entry.second;
      if (dynamic_cast<const ThumbnailBase*>(item->thumbnail())) {
        marksRight = std::max({marksRight, item->thumbnail()->sceneBoundingRect().right(),
                               item->labelGroup()->sceneBoundingRect().right()});
      }
    }
  }
  for (const auto& entry : m_composites) {
    ThumbnailBase::alignMarks(entry.second->thumbnail(), marksRight);
  }
}

void ThumbnailSequence::Impl::updateSceneItemsPos() {
  m_sceneRect = QRectF(0.0, 0.0, 0.0, 0.0);

  const int viewWidth = getGraphicsViewWidth();
  if (viewWidth <= 0) {
    // No view attached yet, or it hasn't been laid out. Laying items out against a zero width
    // would produce negative spacing and make them overlap. We'll be called again from the
    // scene items position updater once the view has a size.
    commitSceneRect();
    return;
  }

  double yOffset = SPACING;

  Iterator ordIt = m_model.entries().begin();
  const Iterator ordEnd(m_model.entries().end());
  bool severalInRow = false;

  while (ordIt != ordEnd) {
    const RowMetrics row = measureRow(ordIt, ordEnd, viewWidth);
    severalInRow = severalInRow || (row.itemCount > 1);
    const double nextYOffset = layoutRow(ordIt, row.itemCount, row.sumItemWidths, viewWidth, yOffset);
    if (ordIt != ordEnd) {
      yOffset += nextYOffset;
    }
  }

  alignThumbnailMarks(severalInRow);
  commitSceneRect();
}

ThumbnailSequence::CompositeItem* ThumbnailSequence::Impl::recreate(const PageInfo& page) {
  auto item = std::make_unique<CompositeItem>(*this, page.id(), getThumbnail(page), getLabelGroup(page));
  auto& slot = m_composites[page.id()];
  delete slot;
  slot = item.release();
  refreshAppearance(page.id());
  m_graphicsScene.addItem(slot);
  return slot;
}

void ThumbnailSequence::Impl::invalidateAllThumbnails() {
  // Completeness affects the sort order, so build every thumbnail before sorting.
  for (const auto& entry : m_model.entries()) {
    const auto* item = recreate(entry.info);
    m_model.setIncomplete(entry.id(), item->incompleteThumbnail());
  }
  m_model.sort();
  updateSceneItemsPos();
}

bool ThumbnailSequence::Impl::cancelingSelectionAccepted() {
  auto& appSettings = ApplicationSettings::getInstance();
  if (appSettings.get(ApplicationSettings::CancelingSelectionQuestion)) {
    const auto& selectedPages = m_model.selected();
    // Any two pages are a multi-page selection, also both halves of a split scan.
    if (selectedPages.size() < 2) {
      return true;
    }

    QWidget* parent = nullptr;
    const QList<QGraphicsView*> views = m_graphicsScene.views();
    if (!views.isEmpty() && (views.first() != nullptr)) {
      parent = views.first()->window();
    }
    QMessageBox msgBox(parent);
    msgBox.setWindowTitle(QObject::tr("Canceling Multi-Page Selection"));
    msgBox.setText(QObject::tr("The selection of %1 pages will be canceled. Continue?").arg(selectedPages.size()));
    msgBox.setIcon(QMessageBox::Question);
    msgBox.setStandardButtons(QMessageBox::Ok | QMessageBox::Cancel);
    msgBox.setDefaultButton(QMessageBox::Ok);
    QCheckBox dontAskAgainCb(QObject::tr("Don't show this message again"));
    msgBox.setCheckBox(&dontAskAgainCb);
    QObject::connect(&msgBox, &QMessageBox::accepted, &msgBox, [&appSettings, &dontAskAgainCb]() {
      if (dontAskAgainCb.isChecked()) {
        appSettings.set(ApplicationSettings::CancelingSelectionQuestion, false);
      }
    });
    m_selectionQuestionOpen = true;
    const int answer = msgBox.exec();
    m_selectionQuestionOpen = false;
    emit m_owner.selectionQuestionClosed();
    if (answer != QMessageBox::Ok) {
      return false;
    }
  }
  return true;
}

void ThumbnailSequence::Impl::refreshAppearance(const PageId& id) {
  auto* item = m_composites.at(id);
  item->updateAppearance(m_model.isSelected(id), id == m_model.leader());
  item->update();
}

void ThumbnailSequence::Impl::notifyLeader(SelectionFlags flags) {
  const PageId& leader = m_model.leader();
  if (!leader.isNull()) {
    m_owner.emitNewSelectionLeader(m_model.page(leader), m_composites.at(leader), flags);
  }
}

void ThumbnailSequence::Impl::applyChange(const Change& change, SelectionFlags flags, bool reportRedundant) {
  for (const auto& id : change.changed) {
    refreshAppearance(id);
  }
  if (change.notify == Change::None) {
    return;
  }
  if (change.notify == Change::SameLeader && reportRedundant) {
    flags |= REDUNDANT_SELECTION;
  }
  if (change.notify == Change::Promoted) {
    flags |= AVOID_SCROLLING_TO;
  }
  notifyLeader(flags);
}

bool ThumbnailSequence::Impl::setSelection(const PageId& pageId, SelectionAction action) {
  // The confirmation dialog can run a nested event loop that removes the requested page.
  const PageId target = pageId;
  if (action == RESET_SELECTION && !cancelingSelectionAccepted()) {
    return false;
  }
  const auto change = m_model.select(target, action == KEEP_SELECTION);
  applyChange(change, action == KEEP_SELECTION ? DEFAULT_SELECTION_FLAGS : SELECTION_CLEARED);
  return change.notify != Change::None;
}

void ThumbnailSequence::Impl::selectPages(const std::set<PageId>& pages, const PageId& leader) {
  const auto change = m_model.selectPages(pages, leader);
  SelectionFlags flags = SELECTED_BY_USER;
  if (m_model.selected().size() < 2) {
    flags |= SELECTION_CLEARED;
  }
  applyChange(change, flags);
}

void ThumbnailSequence::Impl::insert(const PageInfo& newPage, BeforeOrAfter side, const ImageId& image) {
  if (m_model.insert(newPage, side, image)) {
    auto* item = recreate(newPage);
    m_model.setIncomplete(newPage.id(), item->incompleteThumbnail());
    updateSceneItemsPos();
  }
}

void ThumbnailSequence::Impl::removePages(const std::set<PageId>& pages) {
  for (const auto& id : pages) {
    const auto it = m_composites.find(id);
    if (it != m_composites.end()) {
      delete it->second;
      m_composites.erase(it);
    }
  }
  m_model.remove(pages);
  updateSceneItemsPos();
}

QRectF ThumbnailSequence::Impl::selectionLeaderSceneRect() const {
  if (m_model.leader().isNull()) {
    return {};
  }
  return m_composites.at(m_model.leader())->sceneBoundingRect();
}

void ThumbnailSequence::Impl::sceneContextMenuEvent(QGraphicsSceneContextMenuEvent* evt) {
  if (!m_model.entries().empty()) {
    CompositeItem* composite = m_composites.at(m_model.entries().back().id());
    const QRectF lastThumbRect(composite->mapToScene(composite->boundingRect()).boundingRect());
    if (evt->scenePos().y() <= lastThumbRect.bottom()) {
      return;
    }
  }

  emit m_owner.pastLastPageContextMenuRequested(evt->screenPos());
}

void ThumbnailSequence::Impl::itemSelectedByUser(CompositeItem* item, Qt::KeyboardModifiers modifiers) {
  const PageId target = item->pageId();
  if ((modifiers & Qt::ControlModifier) || m_selectionMode) {
    applyChange(m_model.toggle(target), SELECTED_BY_USER);
  } else if ((modifiers & Qt::ShiftModifier) && !m_model.leader().isNull()) {
    applyChange(m_model.extendTo(target), SELECTED_BY_USER);
  } else if (cancelingSelectionAccepted()) {
    applyChange(m_model.select(target, false), SELECTED_BY_USER | SELECTION_CLEARED);
  }
}

bool ThumbnailSequence::Impl::isDescendantOfCompositeItem(QGraphicsItem* item) {
  for (; item; item = item->parentItem()) {
    if (dynamic_cast<CompositeItem*>(item)) {
      return true;
    }
  }
  return false;
}

void ThumbnailSequence::Impl::extendSelectionBySceneRect(const QRectF& sceneRect) {
  if (!sceneRect.isValid()) {
    return;
  }
  std::vector<PageId> hits;
  for (const auto& entry : m_model.entries()) {
    if (m_composites.at(entry.id())->sceneBoundingRect().intersects(sceneRect)) {
      hits.push_back(entry.id());
    }
  }
  applyChange(m_model.extendBy(hits), SELECTED_BY_USER, false);
}

std::unique_ptr<QGraphicsItem> ThumbnailSequence::Impl::getThumbnail(const PageInfo& pageInfo) {
  std::unique_ptr<QGraphicsItem> thumb;

  if (m_factory) {
    thumb = m_factory->get(pageInfo);
  }

  if (!thumb) {
    thumb = std::make_unique<PlaceholderThumb>(m_maxLogicalThumbSize);
  }
  return thumb;
}

std::unique_ptr<ThumbnailSequence::LabelGroup> ThumbnailSequence::Impl::getLabelGroup(const PageInfo& pageInfo) {
  const PageId& pageId = pageInfo.id();
  const QFileInfo fileInfo(pageId.imageId().filePath());
  const QString fileName(fileInfo.completeBaseName());

  QString text;
  if (fileName.size() <= 15) {
    text = fileName;
  } else {
    text = "..." + fileName.right(15);
  }
  if (pageInfo.imageId().isMultiPageFile()) {
    text = ThumbnailSequence::tr("%1 (page %2)").arg(text).arg(pageId.imageId().page());
  }

  auto normalTextItem = std::make_unique<QGraphicsSimpleTextItem>();
  normalTextItem->setText(text);

  auto boldTextItem = std::make_unique<QGraphicsSimpleTextItem>();
  boldTextItem->setText(text);

  boldTextItem->setBrush(ColorSchemeManager::instance().getColorParam("ThumbnailSequenceSelectionLeaderText"));

  QRectF normalTextBox(normalTextItem->boundingRect());
  QRectF boldTextBox(boldTextItem->boundingRect());
  normalTextBox.moveCenter(boldTextBox.center());
  normalTextBox.moveRight(boldTextBox.right());
  normalTextItem->setPos(normalTextBox.topLeft());
  boldTextItem->setPos(boldTextBox.topLeft());

  QIcon pageThumb;
  switch (pageId.subPage()) {
    case PageId::LEFT_PAGE:
      pageThumb = IconProvider::getInstance().getIcon("left_page_thumb");
      break;
    case PageId::RIGHT_PAGE:
      pageThumb = IconProvider::getInstance().getIcon("right_page_thumb");
      break;
    default:
      return std::make_unique<LabelGroup>(std::move(normalTextItem), std::move(boldTextItem));
  }

  const QSize size = {23, 17};
  const QPixmap pixmap = pageThumb.pixmap(size);
  const QPixmap pixmapSelected = pageThumb.pixmap(size, QIcon::Selected);
  auto pixmapItem = std::make_unique<QGraphicsPixmapItem>();
  pixmapItem->setPixmap(pixmap);
  auto pixmapItemSelected = std::make_unique<QGraphicsPixmapItem>();
  pixmapItemSelected->setPixmap(pixmapSelected);

  const int labelPixmapSpacing = 5;

  QRectF pixmapBox(pixmapItem->boundingRect());
  pixmapBox.moveTop(boldTextBox.top());
  pixmapBox.moveLeft(boldTextBox.right() + labelPixmapSpacing);
  pixmapItem->setPos(pixmapBox.topLeft());
  pixmapItemSelected->setPos(pixmapBox.topLeft());
  return std::make_unique<LabelGroup>(std::move(normalTextItem), std::move(boldTextItem), std::move(pixmapItem),
                                      std::move(pixmapItemSelected));
}  // ThumbnailSequence::Impl::getLabelGroup

void ThumbnailSequence::Impl::commitSceneRect() {
  if (m_sceneRect.isNull()) {
    m_graphicsScene.setSceneRect(QRectF(0.0, 0.0, 1.0, 1.0));
  } else {
    m_graphicsScene.setSceneRect(m_sceneRect);
  }
}

const QSizeF& ThumbnailSequence::Impl::getMaxLogicalThumbSize() const {
  return m_maxLogicalThumbSize;
}

void ThumbnailSequence::Impl::setMaxLogicalThumbSize(const QSizeF& size) {
  m_maxLogicalThumbSize = size;
}

ThumbnailSequence::ViewMode ThumbnailSequence::Impl::getViewMode() const {
  return m_viewMode;
}

void ThumbnailSequence::Impl::setViewMode(ThumbnailSequence::ViewMode mode) {
  m_viewMode = mode;
}

void ThumbnailSequence::Impl::setSelectionModeEnabled(bool enabled) {
  m_selectionMode = enabled;
}

/*================== ThumbnailSequence::PlaceholderThumb ====================*/

ThumbnailSequence::PlaceholderThumb::PlaceholderThumb(const QSizeF& maxSize) : m_maxSize(maxSize) {
  ThumbnailBase::addMark(this, ThumbnailBase::INCOMPLETE_MARK);
}

QRectF ThumbnailSequence::PlaceholderThumb::boundingRect() const {
  return QRectF(QPointF(0.0, 0.0), m_maxSize);
}

void ThumbnailSequence::PlaceholderThumb::paint(QPainter* /*painter*/,
                                                const QStyleOptionGraphicsItem* /*option*/,
                                                QWidget* /*widget*/) {
  // Only the mark, which is a child item.
}

/*====================== ThumbnailSequence::LabelGroup ======================*/

ThumbnailSequence::LabelGroup::LabelGroup(std::unique_ptr<QGraphicsSimpleTextItem> normalLabel,
                                          std::unique_ptr<QGraphicsSimpleTextItem> boldLabel,
                                          std::unique_ptr<QGraphicsPixmapItem> pixmap,
                                          std::unique_ptr<QGraphicsPixmapItem> pixmapSelected)
    : m_normalLabel(normalLabel.get()),
      m_boldLabel(boldLabel.get()),
      m_pixmap(pixmap.get()),
      m_pixmapSelected(pixmapSelected.get()) {
  m_normalLabel->setVisible(true);
  m_boldLabel->setVisible(false);

  boldLabel->setPos(
      boldLabel->pos().x() + 0.5 * (boldLabel->boundingRect().width() - normalLabel->boundingRect().width()),
      boldLabel->pos().y());

  addToGroup(normalLabel.release());
  addToGroup(boldLabel.release());
  if (pixmap) {
    addToGroup(pixmap.release());
  }
  if (pixmapSelected) {
    addToGroup(pixmapSelected.release());
  }
}

void ThumbnailSequence::LabelGroup::updateAppearance([[maybe_unused]] bool selected, bool selectionLeader) {
  m_normalLabel->setVisible(!selectionLeader);
  m_boldLabel->setVisible(selectionLeader);

  const QColor itemTextColor = ColorSchemeManager::instance().getColorParam("ThumbnailSequenceItemText");

  // Only the selection leader is drawn on a filled background; other selected pages keep the
  // normal text color and icon.
  if (selectionLeader) {
    assert(selected);
  } else {
    m_normalLabel->setBrush(itemTextColor);
  }

  if (m_pixmap && m_pixmapSelected) {
    m_pixmap->setVisible(!selectionLeader);
    m_pixmapSelected->setVisible(selectionLeader);
  }
}

/*==================== ThumbnailSequence::CompositeItem =====================*/

ThumbnailSequence::CompositeItem::CompositeItem(ThumbnailSequence::Impl& owner,
                                                const PageId& id,
                                                std::unique_ptr<QGraphicsItem> thumbnail,
                                                std::unique_ptr<LabelGroup> labelGroup)
    : m_owner(owner), m_id(id), m_thumb(thumbnail.get()), m_labelGroup(labelGroup.get()) {
  const QSizeF thumbSize(thumbnail->boundingRect().size());
  const QSizeF labelSize(labelGroup->boundingRect().size());

  const int thumbLabelSpacing = 2;
  thumbnail->setPos(0.0, 0.0);
  labelGroup->setPos(thumbnail->pos().x() + 0.5 * (thumbSize.width() - labelSize.width()),
                     thumbSize.height() + thumbLabelSpacing);

  addToGroup(thumbnail.release());
  addToGroup(labelGroup.release());

  setCursor(Qt::PointingHandCursor);
  setZValue(-1);
}

bool ThumbnailSequence::CompositeItem::incompleteThumbnail() const {
  return dynamic_cast<IncompleteThumbnail*>(m_thumb) != 0;
}

void ThumbnailSequence::CompositeItem::updateSceneRect(QRectF& sceneRect) {
  QRectF rect(m_thumb->boundingRect());
  rect.translate(m_thumb->pos());
  rect.translate(pos());

  QRectF boundingRect(this->boundingRect());
  boundingRect.translate(pos());

  rect.setTop(boundingRect.top());
  rect.setBottom(boundingRect.bottom());

  sceneRect |= rect;
}

void ThumbnailSequence::CompositeItem::updateAppearance(bool selected, bool selectionLeader) {
  m_labelGroup->updateAppearance(selected, selectionLeader);
}

QRectF ThumbnailSequence::CompositeItem::boundingRect() const {
  QRectF rect(QGraphicsItemGroup::boundingRect());
  rect.adjust(-10, -5, 10, 3);
  return rect;
}

void ThumbnailSequence::CompositeItem::paint(QPainter* painter,
                                             const QStyleOptionGraphicsItem* /*option*/,
                                             QWidget* /*widget*/) {
  const QColor selectionLeaderBackgroundColor
      = ColorSchemeManager::instance().getColorParam("ThumbnailSequenceSelectionLeaderBackground");
  const QColor selectedItemBorderColor
      = ColorSchemeManager::instance().getColorParam("ThumbnailSequenceSelectedItemBorder");

  if (!m_owner.m_model.isSelected(m_id)) {
    return;
  }

  // Every selected page gets a border in the selection color; only the selection leader,
  // the page shown, is filled, so it stands out among the other selected pages.
  const QRectF rect = boundingRect();
  if (m_owner.m_model.leader() == m_id) {
    painter->fillRect(rect, selectionLeaderBackgroundColor);
  }

  const qreal borderWidth = 3.0;
  QPen pen(selectedItemBorderColor, borderWidth);
  pen.setJoinStyle(Qt::MiterJoin);
  painter->save();
  painter->setRenderHint(QPainter::Antialiasing, false);
  painter->setPen(pen);
  painter->setBrush(Qt::NoBrush);
  const qreal inset = 0.5 * borderWidth;
  painter->drawRect(rect.adjusted(inset, inset, -inset, -inset));
  painter->restore();
}

void ThumbnailSequence::CompositeItem::mousePressEvent(QGraphicsSceneMouseEvent* const event) {
  QGraphicsItemGroup::mousePressEvent(event);

  event->accept();

  if (event->button() == Qt::LeftButton) {
    m_owner.itemSelectedByUser(this, event->modifiers());
  }
}

void ThumbnailSequence::CompositeItem::contextMenuEvent(QGraphicsSceneContextMenuEvent* const event) {
  event->accept();  // Prevent it from propagating further.
  m_owner.contextMenuRequested(m_id, event->screenPos());
}

ThumbnailSequence::Impl::ViewportRubberBandFilter::ViewportRubberBandFilter(Impl* impl, QGraphicsView* view)
    : QObject(), m_impl(impl), m_view(view), m_rubberBand(new QRubberBand(QRubberBand::Rectangle, view->viewport())) {
  // No QObject parent: Impl owns the filter, and a second owner would delete it twice.
  view->viewport()->installEventFilter(this);
}

ThumbnailSequence::Impl::ViewportRubberBandFilter::~ViewportRubberBandFilter() {
  if (m_view) {
    m_view->viewport()->removeEventFilter(this);
  }
  delete m_rubberBand;  // Null if the viewport has deleted it already.
}

bool ThumbnailSequence::Impl::ViewportRubberBandFilter::eventFilter(QObject* watched, QEvent* event) {
  if (!m_view || !m_rubberBand || watched != m_view->viewport()) {
    return QObject::eventFilter(watched, event);
  }

  switch (event->type()) {
    case QEvent::MouseButtonPress: {
      auto* const me = static_cast<QMouseEvent*>(event);
      if (me->button() != Qt::LeftButton || !(me->modifiers() & Qt::ControlModifier)) {
        return false;
      }
      QGraphicsItem* const top = m_view->itemAt(me->pos());
      if (Impl::isDescendantOfCompositeItem(top)) {
        return false;
      }
      m_origin = me->pos();
      m_active = true;
      m_rubberBand->setGeometry(QRect(m_origin, QSize()));
      m_rubberBand->show();
      return true;
    }
    case QEvent::MouseMove: {
      if (!m_active) {
        return false;
      }
      auto* const me = static_cast<QMouseEvent*>(event);
      m_rubberBand->setGeometry(QRect(m_origin, me->pos()).normalized());
      return true;
    }
    case QEvent::MouseButtonRelease: {
      auto* const me = static_cast<QMouseEvent*>(event);
      if (!m_active || me->button() != Qt::LeftButton) {
        return false;
      }
      m_active = false;
      m_rubberBand->hide();
      const QRect r(m_rubberBand->geometry().normalized());
      if (r.width() > 3 && r.height() > 3) {
        const QRectF sceneRect(m_view->mapToScene(r).boundingRect());
        m_impl->extendSelectionBySceneRect(sceneRect);
      }
      return true;
    }
    default:
      break;
  }
  return false;
}
