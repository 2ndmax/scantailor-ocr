// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_APPLYSCOPEDIALOG_H_
#define SCANTAILOR_CORE_APPLYSCOPEDIALOG_H_

#include <QDialog>
#include <QString>
#include <set>
#include <vector>

#include "PageId.h"

class PageScopeGroupBox;
class PageSelectionAccessor;
class QCheckBox;
class QDialogButtonBox;

class ApplyScopeDialog : public QDialog {
  Q_OBJECT
 public:
  struct Option {
    QString text;
    QString toolTip;
    bool checked = true;
    const char* objectName = nullptr;
  };

  struct Config {
    QString title;
    std::vector<Option> options;
    Qt::Orientation optionsOrientation = Qt::Vertical;
    bool includeThisPage = false;
  };

  ApplyScopeDialog(QWidget* parent,
                   const PageId& page,
                   const PageSelectionAccessor& selection,
                   const Config& config = {});

  bool isOptionChecked(size_t index) const;

 signals:
  void applied(const std::set<PageId>& pages);

 private:
  void updateOkButton();

  PageScopeGroupBox* m_scopeGroupBox = nullptr;
  QDialogButtonBox* m_buttonBox = nullptr;
  std::vector<QCheckBox*> m_options;
  bool m_includeThisPage = false;
};

#endif  // SCANTAILOR_CORE_APPLYSCOPEDIALOG_H_
