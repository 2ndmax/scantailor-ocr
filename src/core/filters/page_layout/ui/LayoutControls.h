// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_PAGE_LAYOUT_LAYOUTCONTROLS_H_
#define SCANTAILOR_PAGE_LAYOUT_LAYOUTCONTROLS_H_

#include <ConnectionManager.h>
#include <UnitsConverter.h>
#include <memory>
#include "../PageLayoutParams.h"

namespace page_layout {
// The profile stores lengths in its display unit. A page always stores millimetres.
class LayoutControls : public QObject {
  Q_OBJECT
 public:
  enum class Context { Profile, Page };
  LayoutControls(Context context, QWidget* margins, QWidget* matchSize, QWidget* outputSize, QWidget* alignment);
  ~LayoutControls() override;

  void load(const PageLayoutParams& params, Units units, const Dpi& dpi = Dpi());
  const PageLayoutParams& value() const { return m_params; }
  void setUnits(Units units, const Dpi& dpi);
  void setMargins(const Margins& margins, bool automatic);
  void setOutputSize(const OutputSizeOptions& options, const QSizeF& commonSize);
  bool leftRightLinked() const;
  bool topBottomLinked() const;

 signals:
  void marginsEdited();
  void automaticChanged(bool automatic);
  void leftRightLinkToggled(bool linked);
  void topBottomLinkToggled(bool linked);
  void alignmentEdited();
  void outputSizeEdited();

 private:
  void bind();
  double storedLength(double value, Qt::Orientation axis) const;
  void showOutputSize();
  Units storedUnits() const;

  struct Fields;
  std::unique_ptr<Fields> m_ui;
  const Context m_context;
  ConnectionManager m_links;
  PageLayoutParams m_params;
  Units m_units = MILLIMETRES;
  UnitsConverter m_converter;
  QSizeF m_commonSize;
};
}  // namespace page_layout
#endif  // SCANTAILOR_PAGE_LAYOUT_LAYOUTCONTROLS_H_
