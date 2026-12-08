// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_AUTOIMPORTPANEL_H_
#define SCANTAILOR_APP_AUTOIMPORTPANEL_H_

#include <QString>
#include <QWidget>

class QButtonGroup;
class QCheckBox;
class QLabel;
class QPushButton;
class QRadioButton;
class CollapsibleGroupBox;
class ElidedPathLabel;

/**
 * \brief The "Automatic import" group above the options of the first step.
 *
 * Only shows and reports the state; MainWindow does the watching.
 */
class AutoImportPanel : public QWidget {
  Q_OBJECT
 public:
  /** Where new scans go. The values are the ids in the button group. */
  enum Mode { APPEND = 0, INSERT_AFTER = 1, REPLACE = 2 };

  explicit AutoImportPanel(QWidget* parent = nullptr);

  ~AutoImportPanel() override;

  /** Sets the check box without emitting importToggled(). */
  void setImporting(bool importing);

  bool isImporting() const;

  /** Importing needs a saved project; otherwise the check box is disabled. */
  void setImportPossible(bool possible);

  /**
   * Adapts wording and enabled state when a direct TWAIN scanner panel is shown.
   * When false (e.g. Linux/macOS), the panel retains its Watch-folder-only appearance.
   */
  void setScannerAvailable(bool available);

  bool isScannerAvailable() const { return m_scannerAvailable; }

  void setDirectory(const QString& dir);

  /** Shows a warning that \p count imported scans have no DPI. */
  void setScansWithoutDpi(int count);

  /** Sets the mode without emitting modeChanged(). */
  void setMode(Mode mode);

  Mode mode() const;

  /** Inserting after a page needs a page; otherwise that mode is disabled. */
  void setInsertingPossible(bool possible);

  /**
   * \p count pages are selected for being replaced. Only pages next to each other
   * (\p contiguous) can be replaced together; otherwise that mode is disabled.
   */
  void setReplaceSelection(int count, bool contiguous);

 signals:

  void importToggled(bool importing);

  /** The user chose another mode. */
  void modeChanged(AutoImportPanel::Mode mode);

  void changeDirectoryRequested();

 private:
  void updateEnabled();

  CollapsibleGroupBox* m_group = nullptr;
  QCheckBox* m_importCheck;
  ElidedPathLabel* m_dirLabel;
  QPushButton* m_changeDirBtn;
  QRadioButton* m_appendMode;
  QRadioButton* m_insertAfterMode;
  QRadioButton* m_replaceMode;
  QButtonGroup* m_modes = nullptr;
  QLabel* m_noDpiLabel;
  bool m_importPossible = true;
  bool m_scannerAvailable = false;
  bool m_insertingPossible = false;
  bool m_replaceContiguous = true;
  bool m_settingMode = false;
};

#endif  // SCANTAILOR_APP_AUTOIMPORTPANEL_H_
