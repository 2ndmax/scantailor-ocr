// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_STAGEUI_H_
#define SCANTAILOR_CORE_STAGEUI_H_

#include <QGraphicsItem>
#include <QPointer>
#include <memory>
#include <utility>

#include "AbstractFilterUi.h"
#include "FilterResult.h"
#include "FilterUiInterface.h"
#include "PageSelectionAccessor.h"
#include "ThumbnailDataBase.h"

// One panel per stage, created on demand on the GUI thread. Batch results and
// thumbnails of other stages must not create a panel or change the current view.
template <typename Filter, typename Widget, typename Result, typename Data>
class StageUi : public AbstractFilterUi {
 public:
  StageUi(std::shared_ptr<Filter> filter, const PageSelectionAccessor& selection)
      : m_filter(std::move(filter)), m_selection(selection) {}

  ~StageUi() override {
    if (m_options) {
      m_options->deleteLater();
    }
  }

  void preUpdateUI(FilterUiInterface* ui, const PageInfo& page) final {
    Widget* widget = optionsWidget();
    prepare(*widget, page);
    ui->setOptionsWidget(widget, ui->KEEP_OWNERSHIP);
  }

  void showResult(FilterResult& result, FilterUiInterface* ui) final {
    if (auto* page = dynamic_cast<Result*>(&result)) {
      showPage(page, optionsWidget(), ui);
    }
  }

  std::unique_ptr<QGraphicsItem> createThumbnail(const ThumbnailDataBase& data,
                                                 std::shared_ptr<ThumbnailPixmapCache> cache,
                                                 const QSizeF& size) const final {
    const auto* thumbnail = dynamic_cast<const Data*>(&data);
    return thumbnail ? drawThumbnail(thumbnail, std::move(cache), size) : nullptr;
  }

 protected:
  const std::shared_ptr<Filter> m_filter;
  const PageSelectionAccessor m_selection;

 private:
  virtual Widget* createOptions() = 0;
  virtual void prepare(Widget& widget, const PageInfo& page) = 0;
  virtual void showPage(Result* result, Widget* widget, FilterUiInterface* ui) = 0;
  virtual std::unique_ptr<QGraphicsItem> drawThumbnail(const Data* data,
                                                       std::shared_ptr<ThumbnailPixmapCache> cache,
                                                       const QSizeF& size) const = 0;

  Widget* optionsWidget() {
    if (!m_options) {
      m_options = createOptions();
    }
    return m_options.data();
  }

  // The host layout reparents the panel. Its window may close before the stage does.
  QPointer<Widget> m_options;
};

#endif  // SCANTAILOR_CORE_STAGEUI_H_
