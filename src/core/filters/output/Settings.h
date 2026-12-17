// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_SETTINGS_H_
#define SCANTAILOR_OUTPUT_SETTINGS_H_

#include <DistortionModel.h>

#include <QMutex>
#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>

#include "ColorParams.h"
#include "DewarpingOptions.h"
#include "Dpi.h"
#include "NonCopyable.h"
#include "OutputParams.h"
#include "OutputProcessingParams.h"
#include "PageId.h"
#include "Params.h"
#include "PropertySet.h"
#include "ZoneSet.h"

class AbstractRelinker;
class ProjectIdReader;
class QDomElement;

namespace output {
class Params;

class Settings {
  DECLARE_NON_COPYABLE(Settings)

 public:
  Settings();

  virtual ~Settings();

  void clear();

  /**
   * Replaces the settings with those of the project file's element of this filter.
   */
  void load(const ProjectIdReader& reader, const QDomElement& filterEl);

  /**
   * Adds the settings of one page from its <page> element in the project file.
   */
  void loadPage(const PageId& pageId, const QDomElement& pageEl);

  void performRelinking(const AbstractRelinker& relinker);

  Params getParams(const PageId& pageId) const;

  void setParams(const PageId& pageId, const Params& params);

  void updateOptions(const PageId& pageId, const std::function<void(OutputOptions&)>& update);

  bool isParamsNull(const PageId& pageId) const;

  void setColorParams(const PageId& pageId, const ColorParams& prms);

  void setPictureShapeOptions(const PageId& pageId, PictureShapeOptions pictureShapeOptions);

  void setDpi(const PageId& pageId, const Dpi& dpi);

  void setDewarpingOptions(const PageId& pageId, const DewarpingOptions& opt);

  void setSplittingOptions(const PageId& pageId, const SplittingOptions& opt);

  void setDistortionModel(const PageId& pageId, const dewarping::DistortionModel& model);

  void setDepthPerception(const PageId& pageId, const DepthPerception& depthPerception);

  void setDespeckleLevel(const PageId& pageId, double level);

  std::unique_ptr<OutputParams> getOutputParams(const PageId& pageId) const;

  void removeOutputParams(const PageId& pageId);

  /** Makes the output of all pages be created again. */
  void removeAllOutputParams();

  void setOutputParams(const PageId& pageId, const OutputParams& params);

  ZoneSet pictureZonesForPage(const PageId& pageId) const;

  ZoneSet fillZonesForPage(const PageId& pageId) const;

  void setPictureZones(const PageId& pageId, const ZoneSet& zones);

  void setFillZones(const PageId& pageId, const ZoneSet& zones);

  /**
   * For now, default zone properties are not persistent.
   * They may become persistent later though.
   */
  PropertySet defaultPictureZoneProperties() const;

  PropertySet defaultFillZoneProperties() const;

  void setDefaultPictureZoneProperties(const PropertySet& props);

  void setDefaultFillZoneProperties(const PropertySet& props);

  OutputProcessingParams getOutputProcessingParams(const PageId& pageId) const;

  void setOutputProcessingParams(const PageId& pageId, const OutputProcessingParams& outputProcessingParams);

  void setBlackOnWhite(const PageId& pageId, bool blackOnWhite);

  void setManualBlackOnWhite(const PageId& pageId, bool blackOnWhite);

  bool applyDetectedBlackOnWhite(const PageId& pageId, bool detected);

  void setDewarpingResult(const PageId& pageId, double postDeskewAngle, bool noModelFound);

  ZoneSet replaceAutoPictureZones(const PageId& pageId,
                                  const ZoneSet& autoZones,
                                  std::optional<bool> found = std::nullopt);

  void setAutoZonesFound(const PageId& pageId, bool autoZonesFound);

 private:
  // A page may have zones or cached output before it inherits its initial parameters.
  struct PageState {
    std::optional<Params> params;
    std::optional<ZoneSet> pictureZones;
    std::optional<ZoneSet> fillZones;
    std::optional<OutputProcessingParams> processing;
    // Keep the large, immutable cache record out of unrendered pages.
    std::shared_ptr<const OutputParams> output;

    bool onlyCache() const { return !params && !pictureZones && !fillZones && !processing; }
    OutputProcessingParams& ensureProcessing() { return processing ? *processing : processing.emplace(); }
    Params& ensureParams() { return params ? *params : params.emplace(); }
  };

  // Caller holds m_mutex. Reading a missing page must never initialize its defaults.
  const PageState& pageOrEmpty(const PageId& id) const;

  template <typename Update>
  void updatePage(const PageId& id, Update update);

  static PropertySet initialPictureZoneProps();

  static PropertySet initialFillZoneProps();

  mutable QMutex m_mutex;
  std::unordered_map<PageId, PageState> m_pages;
  PropertySet m_defaultPictureZoneProps;
  PropertySet m_defaultFillZoneProps;
};
}  // namespace output
#endif  // ifndef SCANTAILOR_OUTPUT_SETTINGS_H_
