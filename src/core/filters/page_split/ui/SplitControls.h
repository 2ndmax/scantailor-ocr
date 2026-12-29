// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_PAGE_SPLIT_SPLITCONTROLS_H_
#define SCANTAILOR_PAGE_SPLIT_SPLITCONTROLS_H_

#include <AutoManualMode.h>
#include <QButtonGroup>
#include <memory>
#include "../PageSplitParams.h"

class QHBoxLayout;

namespace page_split {
namespace Ui {
class SplitFields;
}

// The type shown after detection and the choice to detect it automatically are independent.
class SplitControls : public QObject {
  Q_OBJECT
 public:
  enum class Context { Profile, Page };
  SplitControls(Context context, QWidget* fields, QHBoxLayout* order);
  ~SplitControls() override;

  void load(const PageSplitParams& settings);
  PageSplitParams value() const;
  void showResult(LayoutType type, bool automatic, AutoManualMode lineMode);
  void setAutomatic(bool automatic);
  void setLineMode(AutoManualMode mode);

 signals:
  void layoutModeChanged(page_split::LayoutType type);
  void typeChosen(page_split::LayoutType type);
  void lineModeChanged(AutoManualMode mode);
  void methodChanged(page_split::SplitDetectionMethod method);
  void orderChanged(Qt::LayoutDirection direction);

 private:
  void showType(LayoutType type);
  const Context m_context;
  std::unique_ptr<Ui::SplitFields> m_ui;
  QButtonGroup m_types, m_layoutModes, m_lineModes, m_order;
};
}  // namespace page_split
#endif  // SCANTAILOR_PAGE_SPLIT_SPLITCONTROLS_H_
