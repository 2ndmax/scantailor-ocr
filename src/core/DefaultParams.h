// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_DEFAULTPARAMS_H_
#define SCANTAILOR_CORE_DEFAULTPARAMS_H_


#include <filters/deskew/SkewDetection.h>
#include <filters/output/ColorParams.h>
#include <filters/output/DepthPerception.h>
#include <filters/output/DewarpingOptions.h>
#include <filters/output/PictureShapeOptions.h>
#include <filters/page_layout/Alignment.h>
#include <filters/page_layout/OutputSizeOptions.h>
#include <filters/page_split/LayoutType.h>
#include <filters/page_split/SplitDetectionMethod.h>
#include <filters/select_content/DetectionOptions.h>
#include "filters/deskew/DeskewParams.h"
#include "filters/output/OutputOptions.h"
#include "filters/page_layout/PageLayoutParams.h"
#include "filters/page_split/PageSplitParams.h"
#include "filters/select_content/SelectContentParams.h"

#include <QtCore/QRectF>

#include "AutoManualMode.h"
#include "Dpi.h"
#include "Margins.h"
#include "OrthogonalRotation.h"
#include "ProcessingOptions.h"
#include "Units.h"
#include "filters/fix_orientation/FixOrientationParams.h"

class DefaultParams {
 public:
  using FixOrientationParams = ::fix_orientation::FixOrientationParams;

  using DeskewParams = ::deskew::DeskewParams;

  using PageSplitParams = ::page_split::PageSplitParams;

  using SelectContentParams = ::select_content::SelectContentParams;

  using PageLayoutParams = ::page_layout::PageLayoutParams;

  using OutputParams = ::output::OutputOptions;

 public:
  FixOrientationParams fixOrientation;
  DeskewParams deskew;
  PageSplitParams pageSplit;
  SelectContentParams selectContent;
  PageLayoutParams pageLayout;
  OutputParams outputOptions;
  Units units = MILLIMETRES;
  /** The settings that apply to a whole project; new projects start with them. */
  ProcessingOptions processingOptions;

  DefaultParams() = default;

  DefaultParams(const FixOrientationParams& fixOrientationParams,
                const DeskewParams& deskewParams,
                const PageSplitParams& pageSplitParams,
                const SelectContentParams& selectContentParams,
                const PageLayoutParams& pageLayoutParams,
                const OutputParams& output);

  explicit DefaultParams(const QDomElement& el);

  QDomElement toXml(QDomDocument& doc, const QString& name) const;

  /**
   * The unit in which a profile in \p profileUnits is shown when the program is set to
   * \p programUnits. Lengths in pixels depend on the resolution of a page, so a profile in pixels
   * stays in pixels, and with the program set to pixels a profile keeps its own unit.
   */
  static Units displayUnits(Units profileUnits, Units programUnits);

  /** This profile with its lengths in \p targetUnits. Neither its units nor \p targetUnits may be pixels, unless equal.
   */
  DefaultParams inUnits(Units targetUnits) const;
};


#endif  // SCANTAILOR_CORE_DEFAULTPARAMS_H_
