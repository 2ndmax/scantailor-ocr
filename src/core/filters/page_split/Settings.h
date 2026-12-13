// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_PAGE_SPLIT_SETTINGS_H_
#define SCANTAILOR_PAGE_SPLIT_SETTINGS_H_

#include <QMutex>
#include <memory>
#include <optional>
#include <unordered_map>

#include "ImageId.h"
#include "LayoutType.h"
#include "NonCopyable.h"
#include "PageId.h"
#include "PageLayout.h"
#include "Params.h"
#include "SplitDetectionMethod.h"

class AbstractRelinker;
class ProjectIdReader;
class QDomElement;

namespace page_split {
class Settings {
  DECLARE_NON_COPYABLE(Settings)

 private:
  struct BaseRecord {
    std::optional<Params> pageParams;
    std::optional<LayoutType> layout;

    bool hasLayoutTypeConflict(LayoutType type) const {
      return pageParams && type != AUTO_LAYOUT_TYPE && pageParams->pageLayout().toLayoutType() != type;
    }
  };

 public:
  class UpdateAction;

  class Record : private BaseRecord {
    friend class Settings;

   public:
    explicit Record(LayoutType defaultLayoutType) : m_defaultLayoutType(defaultLayoutType) {}
    Record(const BaseRecord& base, LayoutType defaultLayoutType)
        : BaseRecord(base), m_defaultLayoutType(defaultLayoutType) {}

    const LayoutType* layoutType() const { return layout ? &*layout : nullptr; }
    const Params* params() const { return pageParams ? &*pageParams : nullptr; }
    bool isNull() const { return !layout && !pageParams; }
    LayoutType combinedLayoutType() const { return layout.value_or(m_defaultLayoutType); }
    bool hasLayoutTypeConflict() const { return BaseRecord::hasLayoutTypeConflict(combinedLayoutType()); }
    void update(const UpdateAction& action);

   private:
    LayoutType m_defaultLayoutType;
  };

  class UpdateAction {
    friend class Settings::Record;

    // An untouched field keeps its old value. An explicit clear removes it.
    template <typename T>
    struct Change {
      bool changed = false;
      std::optional<T> value;

      void apply(std::optional<T>& target) const {
        if (changed) {
          target = value;
        }
      }
    };

   public:
    void setLayoutType(LayoutType type) { m_layout = {true, type}; }
    void clearLayoutType() { m_layout = {true, std::nullopt}; }
    void setParams(const Params& params) { m_params = {true, params}; }
    void clearParams() { m_params = {true, std::nullopt}; }

   private:
    Change<LayoutType> m_layout;
    Change<Params> m_params;
  };

  Settings();

  virtual ~Settings();

  /**
   * \brief Reset all settings to their initial state.
   */
  void clear();

  /**
   * Replaces the settings with those of the project file's element of this filter.
   */
  void load(const ProjectIdReader& reader, const QDomElement& filterEl);

  void performRelinking(const AbstractRelinker& relinker);

  LayoutType defaultLayoutType() const;

  /**
   * Sets layout type for all pages, removing other page
   * parameters where they conflict with the new layout type.
   */
  void setLayoutTypeForAllPages(LayoutType layoutType);

  /**
   * \brief Returns all data related to a page as a single object.
   */
  Record getPageRecord(const ImageId& imageId) const;

  /**
   * \brief Performs the requested update on the page.
   *
   * If the update would lead to a conflict between the layout
   * type and page parameters, the page parameters will be
   * cleared.
   */
  void updatePage(const ImageId& imageId, const UpdateAction& action);

  /**
   * \brief Performs a conditional update on the page.
   *
   * If the update would lead to a conflict between the layout
   * type and page parameters, the update won't take place.
   * Whether the update took place or not, the current page record
   * (updated or not) will be returned.
   */
  Record conditionalUpdate(const ImageId& imageId, const UpdateAction& action, bool* conflict = nullptr);

  /**
   * \brief How the split line of the page is detected.
   *
   * EDGES_DETECTION if none is set: pages of projects from before the detection methods
   * were detected that way. New pages get the method of the default parameters.
   */
  SplitDetectionMethod detectionMethod(const ImageId& imageId) const;

  bool isDetectionMethodSet(const ImageId& imageId) const;

  /**
   * \brief Sets how the split line of the page is detected.
   *
   * This doesn't touch the page parameters: a split line already detected stays until it's detected again.
   */
  void setDetectionMethod(const ImageId& imageId, SplitDetectionMethod method);

 private:
  using PerPageRecords = std::unordered_map<ImageId, BaseRecord>;
  using PerPageMethods = std::unordered_map<ImageId, SplitDetectionMethod>;

  enum class OnConflict { ClearParams, Reject };
  Record applyUpdate(const ImageId& imageId, const UpdateAction& action, OnConflict policy, bool* conflict);

  mutable QMutex m_mutex;
  PerPageRecords m_perPageRecords;
  PerPageMethods m_perPageMethods;
  LayoutType m_defaultLayoutType;
};
}  // namespace page_split
#endif  // ifndef SCANTAILOR_PAGE_SPLIT_SETTINGS_H_
