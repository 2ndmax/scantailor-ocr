// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_ENHANCEMENTPANEL_H_
#define SCANTAILOR_OUTPUT_ENHANCEMENTPANEL_H_

#include <QWidget>
#include <memory>

namespace output {
namespace Ui {
class EnhancementPanel;
}
class ColorCommonOptions;

class EnhancementPanel : public QWidget {
  Q_OBJECT
 public:
  explicit EnhancementPanel(QWidget* parent = nullptr);
  ~EnhancementPanel() override;

  enum class Inactive { Hide, Disable };
  void load(const ColorCommonOptions& options, Inactive inactive);
  void save(ColorCommonOptions& options) const;
  int fieldIndent() const;

 signals:
  void edited(bool delay);

 private:
  std::unique_ptr<Ui::EnhancementPanel> m_ui;
  // Preserve exact strengths across rounding in the fields and switching filters off and on.
  double m_subtractBg = 1.0;
  double m_knn = 0.3;
  double m_sharpen = 1.0;
  double m_wiener = 0.1;
  Inactive m_inactive = Inactive::Hide;
  void display(QWidget* panel, bool enabled) const;
};
}  // namespace output
#endif  // SCANTAILOR_OUTPUT_ENHANCEMENTPANEL_H_
