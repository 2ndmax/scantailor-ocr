// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_BINARIZATIONPANEL_H_
#define SCANTAILOR_OUTPUT_BINARIZATIONPANEL_H_

#include <QWidget>
#include <memory>
#include "../BlackWhiteOptions.h"

namespace output {
namespace Ui {
class BinarizationPanel;
}

class BinarizationPanel : public QWidget {
  Q_OBJECT
 public:
  explicit BinarizationPanel(QWidget* parent = nullptr);
  ~BinarizationPanel() override;

  void load(const BlackWhiteOptions& options);
  void save(BlackWhiteOptions& options) const;

  enum class Edit { Selection, MethodParameter, CommonParameter };

 signals:
  void edited(output::BinarizationPanel::Edit edit);

 private:
  void showMethod();

  std::unique_ptr<Ui::BinarizationPanel> m_ui;
  BlackWhiteOptions m_options;
  bool m_loading = false;
};
}  // namespace output
#endif  // SCANTAILOR_OUTPUT_BINARIZATIONPANEL_H_
