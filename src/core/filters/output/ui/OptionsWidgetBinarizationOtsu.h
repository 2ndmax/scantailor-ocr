// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_OTSUBINARIZATIONOPTIONSWIDGET_H_
#define SCANTAILOR_OUTPUT_OTSUBINARIZATIONOPTIONSWIDGET_H_

#include <utility>

#include "OptionsWidgetBinarization.h"
#include "ui_OptionsWidgetBinarizationOtsu.h"

namespace output {
class OptionsWidgetBinarizationOtsu : public OptionsWidgetBinarization, private Ui::OptionsWidgetBinarizationOtsu {
  Q_OBJECT
 public:
  explicit OptionsWidgetBinarizationOtsu(std::shared_ptr<Settings> settings)
      : OptionsWidgetBinarization(std::move(settings), T_OTSU) {
    setupUi(this);
    bindFields(otsuDelta);
  }
};
}  // namespace output


#endif  // SCANTAILOR_OUTPUT_OTSUBINARIZATIONOPTIONSWIDGET_H_
