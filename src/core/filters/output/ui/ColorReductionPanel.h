// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_COLORREDUCTIONPANEL_H_
#define SCANTAILOR_OUTPUT_COLORREDUCTIONPANEL_H_

#include <QWidget>
#include <memory>
#include "../ColorParams.h"

namespace output {
namespace Ui {
class ColorReductionPanel;
}

class ColorReductionPanel : public QWidget {
  Q_OBJECT
 public:
  explicit ColorReductionPanel(QWidget* parent = nullptr);
  ~ColorReductionPanel() override;

  void load(const ColorParams& params);
  void setColorMode(ColorMode mode);
  void save(ColorParams& params) const;

 signals:
  void edited(bool delay);

 private:
  void refresh();
  std::unique_ptr<Ui::ColorReductionPanel> m_ui;
  BlackWhiteOptions::ColorSegmenterOptions m_segmenter;
  ColorCommonOptions::PosterizationOptions m_poster;
  bool m_text = true;
};
}  // namespace output
#endif  // SCANTAILOR_OUTPUT_COLORREDUCTIONPANEL_H_
