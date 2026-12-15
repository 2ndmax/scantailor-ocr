// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_DEFAULTPARAMSPROFILECONTROLLER_H_
#define SCANTAILOR_APP_DEFAULTPARAMSPROFILECONTROLLER_H_

#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <functional>
#include <memory>
#include <set>
#include <utility>
#include <vector>

#include "DefaultParams.h"
#include "DefaultParamsProfileManager.h"
#include "NonCopyable.h"

class ConnectionManager;
class QComboBox;
class QEvent;
class QLabel;
class QPushButton;
class QTabWidget;
class QWidget;

/**
 * Manages default-parameter profile selection, saving, deleting, read-only locking covers,
 * and read-only hint blinking on behalf of DefaultParamsDialog.
 */
class DefaultParamsProfileController : public QObject {
  DECLARE_NON_COPYABLE(DefaultParamsProfileController)
  Q_OBJECT

 public:
  struct Host {
    QWidget* parentDialog = nullptr;
    QTabWidget* tabWidget = nullptr;
    QComboBox* profileCB = nullptr;
    QPushButton* profileSaveButton = nullptr;
    QPushButton* profileDeleteButton = nullptr;
    QLabel* readOnlyProfileHint = nullptr;
    ConnectionManager* links = nullptr;
    std::function<void(const DefaultParams&)> loadParams;
    std::function<std::unique_ptr<DefaultParams>()> currentParams;
  };

  explicit DefaultParamsProfileController(Host host, QObject* parent = nullptr);

  void initialize();

  void bindConnections(ConnectionManager& links);

  /** Applies the chosen profile; false if the user canceled. */
  bool commitChanges();

  static QString paramsAsXml(const DefaultParams& params);

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

 private slots:
  void profileChanged(int index);

  void profileSavePressed();

  void profileDeletePressed();

 private:
  bool isProfileNameReserved(const QString& name) const;

  /** Whether \p params are what the profile file of \p profile holds. */
  bool isSavedInProfile(const DefaultParams& params, const QString& profile) const;

  // Fixed profiles (Default, Minimal) show a hint in place of Save and Delete. Their settings keep
  // their look but can't be changed; a click on one makes the hint blink.
  void setProfileReadOnly(bool readOnly);

  void setupReadOnlyCovers();

  void highlightReadOnlyHint();

  void advanceHintBlink();

  Host m_host;
  DefaultParamsProfileManager m_profileManager;
  int m_customProfileItemIdx = -1;
  std::set<QString> m_reservedProfileNames;
  // The widgets holding the settings of the tabs, and the covers over them for fixed profiles.
  std::vector<QWidget*> m_settingsAreas;
  std::vector<QWidget*> m_readOnlyCovers;
  // The settings taken out of the keyboard focus chain while a fixed profile is shown.
  std::vector<std::pair<QPointer<QWidget>, Qt::FocusPolicy>> m_focusPoliciesBeforeReadOnly;
  QTimer m_hintBlinkTimer;
  int m_hintBlinkStep = 0;
};

#endif  // SCANTAILOR_APP_DEFAULTPARAMSPROFILECONTROLLER_H_
