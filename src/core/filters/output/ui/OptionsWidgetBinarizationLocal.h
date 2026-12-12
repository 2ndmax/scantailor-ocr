// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_LOCALBINARIZATIONOPTIONSWIDGET_H_
#define SCANTAILOR_OUTPUT_LOCALBINARIZATIONOPTIONSWIDGET_H_

#include <utility>

#include "OptionsWidgetBinarization.h"
#include "ui_OptionsWidgetBinarizationLocal.h"

namespace output {
// The settings of a method with a local window: all methods except Otsu.
class OptionsWidgetBinarizationLocal : public OptionsWidgetBinarization, private Ui::OptionsWidgetBinarizationLocal {
  Q_OBJECT
 public:
  OptionsWidgetBinarizationLocal(std::shared_ptr<Settings> settings, BinarizationMethod method)
      : OptionsWidgetBinarization(std::move(settings), method) {
    setupUi(this);
    bindFields(delta, windowSize, coef);
  }
};
}  // namespace output


#endif  // SCANTAILOR_OUTPUT_LOCALBINARIZATIONOPTIONSWIDGET_H_
