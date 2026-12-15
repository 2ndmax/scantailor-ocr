// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_FILTERUIFACTORY_H_
#define SCANTAILOR_CORE_FILTERUIFACTORY_H_

#include "AbstractFilterUi.h"

class PageSelectionAccessor;

namespace fix_orientation {
class Filter;
std::unique_ptr<AbstractFilterUi> createFilterUi(std::shared_ptr<Filter> filter,
                                                 const PageSelectionAccessor& selection);
}  // namespace fix_orientation

namespace page_split {
class Filter;
std::unique_ptr<AbstractFilterUi> createFilterUi(std::shared_ptr<Filter> filter,
                                                 const PageSelectionAccessor& selection);
}  // namespace page_split

namespace deskew {
class Filter;
std::unique_ptr<AbstractFilterUi> createFilterUi(std::shared_ptr<Filter> filter,
                                                 const PageSelectionAccessor& selection);
}  // namespace deskew

namespace select_content {
class Filter;
std::unique_ptr<AbstractFilterUi> createFilterUi(std::shared_ptr<Filter> filter,
                                                 const PageSelectionAccessor& selection);
}  // namespace select_content

namespace page_layout {
class Filter;
std::unique_ptr<AbstractFilterUi> createFilterUi(std::shared_ptr<Filter> filter,
                                                 const PageSelectionAccessor& selection);
}  // namespace page_layout

namespace output {
class Filter;
std::unique_ptr<AbstractFilterUi> createFilterUi(std::shared_ptr<Filter> filter,
                                                 const PageSelectionAccessor& selection);
}  // namespace output

#endif  // SCANTAILOR_CORE_FILTERUIFACTORY_H_
