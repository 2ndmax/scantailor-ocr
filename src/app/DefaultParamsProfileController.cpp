// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "DefaultParamsProfileController.h"

#include <ApplicationSettings.h>
#include <ConnectionManager.h>

#include <QAbstractButton>
#include <QComboBox>
#include <QDomDocument>
#include <QEvent>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollArea>
#include <QTabWidget>
#include <QToolTip>
#include <QWheelEvent>
#include <QWidget>
#include <algorithm>
#include <iterator>
#include <list>
#include <utility>

#include "DefaultParamsProvider.h"
#include "PathNames.h"

namespace {
// Lies over the settings of a tab while a fixed profile is shown. The settings keep their look, so
// what the profile chose stays readable, but the mouse reaches this cover instead of them. The
// wheel still scrolls the tab, and tool tips still show.
class ReadOnlyCover : public QWidget {
 public:
  ReadOnlyCover(QWidget* covered, std::function<void()> onClick) : QWidget(covered), m_onClick(std::move(onClick)) {
    covered->installEventFilter(this);
    setGeometry(covered->rect());
    hide();
  }

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    if ((watched == parentWidget()) && (event->type() == QEvent::Resize)) {
      setGeometry(parentWidget()->rect());
    }
    return false;
  }

  bool event(QEvent* event) override {
    if (event->type() == QEvent::ToolTip) {
      showToolTipOfSettingBelow(static_cast<QHelpEvent*>(event));
      return true;
    }
    return QWidget::event(event);
  }

  // Double clicks arrive here too.
  void mousePressEvent(QMouseEvent* /*event*/) override { m_onClick(); }

  // Ignored, the wheel goes on to the scroll area below.
  void wheelEvent(QWheelEvent* event) override { event->ignore(); }

 private:
  void showToolTipOfSettingBelow(const QHelpEvent* event) {
    // childAt() passes over widgets transparent for the mouse, so the cover is made so for a moment.
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    QWidget* widget = parentWidget()->childAt(mapToParent(event->pos()));
    setAttribute(Qt::WA_TransparentForMouseEvents, false);
    for (; widget && (widget != parentWidget()); widget = widget->parentWidget()) {
      if (!widget->toolTip().isEmpty()) {
        QToolTip::showText(event->globalPos(), widget->toolTip(), widget);
        return;
      }
    }
    QToolTip::hideText();
  }

  std::function<void()> m_onClick;
};

QString readOnlyHintStyle(const bool accent) {
  if (accent) {
    return QStringLiteral(
        "QLabel { border: none; border-left: 3px solid palette(highlight);"
        " background-color: transparent; color: palette(highlight); padding: 2px 6px 2px 8px; }");
  }
  return QStringLiteral(
      "QLabel { border: none; border-left: 3px solid palette(highlight);"
      " background-color: transparent; padding: 2px 6px 2px 8px; }");
}
}  // namespace

DefaultParamsProfileController::DefaultParamsProfileController(Host host, QObject* parent)
    : QObject(parent), m_host(std::move(host)) {}

void DefaultParamsProfileController::initialize() {
  m_host.readOnlyProfileHint->setStyleSheet(readOnlyHintStyle(false));

  m_reservedProfileNames.insert("Default");
  m_reservedProfileNames.insert("Minimal");
  m_reservedProfileNames.insert("Custom");

  m_host.profileCB->addItem(tr("Default"), "Default");
  m_host.profileCB->addItem(tr("Minimal"), "Minimal");
  const std::list<QString> profileList = m_profileManager.getProfileList();
  for (const QString& profileName : profileList) {
    if (!isProfileNameReserved(profileName)) {
      m_host.profileCB->addItem(profileName, profileName);
    }
  }
  m_customProfileItemIdx = m_host.profileCB->count();
  m_host.profileCB->addItem(tr("Custom"), "Custom");
  // The name typed for Custom is saved with the Save button or Enter, never added as an item by the box.
  m_host.profileCB->setInsertPolicy(QComboBox::NoInsert);

  m_reservedProfileNames.insert(m_host.profileCB->itemText(m_host.profileCB->findData("Default")));
  m_reservedProfileNames.insert(m_host.profileCB->itemText(m_host.profileCB->findData("Minimal")));
  m_reservedProfileNames.insert(m_host.profileCB->itemText(m_host.profileCB->findData("Custom")));

  setupReadOnlyCovers();
  m_hintBlinkTimer.setSingleShot(true);
  connect(&m_hintBlinkTimer, &QTimer::timeout, this, &DefaultParamsProfileController::advanceHintBlink);

  const int index = m_host.profileCB->findData(DefaultParamsProvider::getInstance().getProfileName());
  if (index != -1) {
    m_host.profileCB->setCurrentIndex(index);
  }
  profileChanged(m_host.profileCB->currentIndex());
}

void DefaultParamsProfileController::bindConnections(ConnectionManager& links) {
  links.bind(m_host.profileCB, &QComboBox::currentIndexChanged, this, &DefaultParamsProfileController::profileChanged);
  links.bind(m_host.profileSaveButton, &QAbstractButton::clicked, this,
             &DefaultParamsProfileController::profileSavePressed);
  links.bind(m_host.profileDeleteButton, &QAbstractButton::clicked, this,
             &DefaultParamsProfileController::profileDeletePressed);
}

bool DefaultParamsProfileController::eventFilter(QObject* watched, QEvent* event) {
  // Enter in the name field of Custom saves the profile instead of closing the dialog. Caught
  // before the field itself sees it, which would select an item of the same name.
  if ((event->type() == QEvent::KeyPress) && m_host.profileCB->isEditable()
      && (watched == m_host.profileCB->lineEdit())) {
    const int key = static_cast<QKeyEvent*>(event)->key();
    if ((key == Qt::Key_Return) || (key == Qt::Key_Enter)) {
      profileSavePressed();
      return true;
    }
  }
  if (((event->type() == QEvent::Shortcut) || (event->type() == QEvent::ShortcutOverride))
      && (watched != m_host.profileCB->lineEdit())) {
    event->accept();
    return true;
  }
  return QObject::eventFilter(watched, event);
}

QString DefaultParamsProfileController::paramsAsXml(const DefaultParams& params) {
  QDomDocument doc;
  doc.appendChild(params.toXml(doc, "profile"));
  return doc.toString();
}

void DefaultParamsProfileController::profileChanged(const int index) {
  m_host.profileCB->setEditable(index == m_customProfileItemIdx);
  if (index == m_customProfileItemIdx) {
    m_host.profileCB->setEditText(m_host.profileCB->currentText());
    // The field is created anew each time the box becomes editable.
    m_host.profileCB->lineEdit()->installEventFilter(this);
    m_host.profileCB->lineEdit()->selectAll();
    m_host.profileCB->setFocus();
    m_host.profileSaveButton->setEnabled(true);
    m_host.profileDeleteButton->setEnabled(false);
    setProfileReadOnly(false);

    // Custom is kept in a profile file of its own; otherwise it starts from the values shown.
    if (DefaultParamsProvider::getInstance().getProfileName() == "Custom") {
      m_host.loadParams(DefaultParamsProvider::getInstance().getParams());
    } else if (std::unique_ptr<DefaultParams> custom = m_profileManager.readProfile("Custom")) {
      m_host.loadParams(*custom);
    } else {
      // The dialog is part of the application, which the tests don't reach; the conversion is tested
      // in TestUnits.
      m_host.loadParams(*m_host.currentParams());
    }
  } else if (m_host.profileCB->currentData().toString() == "Default") {
    setProfileReadOnly(true);

    std::unique_ptr<DefaultParams> defaultProfile = m_profileManager.createDefaultProfile();
    m_host.loadParams(*defaultProfile);
  } else if (m_host.profileCB->currentData().toString() == "Minimal") {
    setProfileReadOnly(true);

    std::unique_ptr<DefaultParams> minimalProfile = m_profileManager.createMinimalProfile();
    m_host.loadParams(*minimalProfile);
  } else {
    const QString profileName = m_host.profileCB->currentData().toString();
    DefaultParamsProfileManager::LoadStatus loadStatus;

    std::unique_ptr<DefaultParams> profile = m_profileManager.readProfile(profileName, &loadStatus);
    if (loadStatus == DefaultParamsProfileManager::SUCCESS) {
      m_host.profileSaveButton->setEnabled(true);
      m_host.profileDeleteButton->setEnabled(true);
      setProfileReadOnly(false);

      m_host.loadParams(*profile);
    } else {
      if (loadStatus == DefaultParamsProfileManager::INCOMPATIBLE_VERSION_ERROR) {
        const int result = QMessageBox::warning(
            m_host.parentDialog, tr("Error"),
            tr("The profile file is not compatible with the current application version. Remove?"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
        if (result == QMessageBox::Yes) {
          m_profileManager.deleteProfile(profileName);
        }
      } else {
        QMessageBox::critical(m_host.parentDialog, tr("Error"), tr("Error loading the profile."));
      }
      m_host.profileCB->setCurrentIndex(0);
      m_host.profileCB->removeItem(index);
      m_customProfileItemIdx--;

      setProfileReadOnly(true);

      std::unique_ptr<DefaultParams> defaultProfile = m_profileManager.createDefaultProfile();
      m_host.loadParams(*defaultProfile);
    }
  }
}

void DefaultParamsProfileController::profileSavePressed() {
  auto block = m_host.links->block();

  // Custom under its own name is a profile of its own, which is kept for the next start.
  // File names don't depend on case on Windows and macOS, so neither does the name.
  const QString name = m_host.profileCB->currentText().trimmed();
  const bool isCustomItem = (m_host.profileCB->currentIndex() == m_customProfileItemIdx);
  const bool customUnderItsName
      = isCustomItem
        && ((name.compare(m_host.profileCB->itemText(m_customProfileItemIdx), Qt::CaseInsensitive) == 0)
            || (name.compare(QLatin1String("Custom"), Qt::CaseInsensitive) == 0));
  if (customUnderItsName) {
    if (!m_profileManager.writeProfile(*m_host.currentParams(), "Custom")) {
      QMessageBox::critical(m_host.parentDialog, tr("Error"), tr("Error saving the profile."));
    }
    return;
  }

  const QString currentData = m_host.profileCB->currentData().toString();
  if ((!isCustomItem && DefaultParamsProfileManager::isBuiltinProfileName(currentData))
      || (name.compare(QLatin1String("Default"), Qt::CaseInsensitive) == 0)
      || (name.compare(QLatin1String("Minimal"), Qt::CaseInsensitive) == 0) || isProfileNameReserved(name)) {
    QMessageBox::information(m_host.parentDialog, tr("Error"),
                             tr("The name conflicts with a default profile name. Please enter a different name."));
    return;
  }

  int existingIdx = -1;
  if (isCustomItem) {
    // The name becomes a file name in the profile folder.
    const QString reason = path_names::invalidNameReason(name);
    if (!reason.isEmpty()) {
      QMessageBox::information(m_host.parentDialog, tr("Error"), reason);
      return;
    }
    if (name.startsWith(QLatin1Char('.'))) {
      QMessageBox::information(m_host.parentDialog, tr("Error"),
                               tr("Please enter a name that doesn't contain any of the characters \\ / : * ? \" < > | "
                                  "and doesn't start with a dot."));
      return;
    }
    // File names don't depend on case on Windows and macOS.
    for (int i = 0; i < m_customProfileItemIdx; ++i) {
      const QString entry = m_host.profileCB->itemData(i).toString();
      if ((entry != "Default") && (entry != "Minimal") && (entry.compare(name, Qt::CaseInsensitive) == 0)) {
        existingIdx = i;
        break;
      }
    }
    if ((existingIdx != -1)
        && (QMessageBox::question(m_host.parentDialog, tr("Save Profile"),
                                  tr("A profile named \"%1\" already exists. Replace it?").arg(name),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
            != QMessageBox::Yes)) {
      return;
    }
  }

  const QString fileName
      = (existingIdx != -1) ? m_host.profileCB->itemData(existingIdx).toString() : (isCustomItem ? name : currentData);
  if (m_profileManager.writeProfile(*m_host.currentParams(), fileName)) {
    if (existingIdx != -1) {
      // The existing entry shows the profile now, Custom keeps its name.
      m_host.profileCB->setCurrentIndex(existingIdx);
      m_host.profileCB->setEditable(false);
      m_host.profileDeleteButton->setEnabled(true);
    } else if (isCustomItem) {
      m_host.profileCB->setItemData(m_host.profileCB->currentIndex(), name);
      m_host.profileCB->setItemText(m_host.profileCB->currentIndex(), name);
      m_customProfileItemIdx = m_host.profileCB->count();
      m_host.profileCB->addItem(tr("Custom"), "Custom");

      m_host.profileCB->setEditable(false);
      m_host.profileDeleteButton->setEnabled(true);
    }
  } else {
    QMessageBox::critical(m_host.parentDialog, tr("Error"), tr("Error saving the profile."));
  }
}

void DefaultParamsProfileController::profileDeletePressed() {
  if (m_profileManager.deleteProfile(m_host.profileCB->currentText())) {
    {
      auto block = m_host.links->block();

      const int deletedProfileIndex = m_host.profileCB->currentIndex();
      m_host.profileCB->setCurrentIndex(m_customProfileItemIdx--);
      m_host.profileCB->removeItem(deletedProfileIndex);
    }
    profileChanged(m_customProfileItemIdx);
  } else {
    QMessageBox::critical(m_host.parentDialog, tr("Error"), tr("Error deleting the profile."));
  }
}

bool DefaultParamsProfileController::isProfileNameReserved(const QString& name) const {
  // File names don't depend on case on Windows and macOS.
  return std::any_of(m_reservedProfileNames.begin(), m_reservedProfileNames.end(),
                     [&name](const QString& reserved) { return reserved.compare(name, Qt::CaseInsensitive) == 0; });
}

bool DefaultParamsProfileController::commitChanges() {
  const QString profile = m_host.profileCB->currentData().toString();
  std::unique_ptr<DefaultParams> params;
  if (std::unique_ptr<DefaultParams> builtin = m_profileManager.createBuiltinProfile(profile)) {
    params = std::move(builtin);
  } else {
    params = m_host.currentParams();
    // OK alone applies the values only until the program is closed, for all editable profiles alike.
    if (!isSavedInProfile(*params, profile)) {
      const QString name = (profile == "Custom") ? m_host.profileCB->itemText(m_customProfileItemIdx) : profile;
      const QMessageBox::StandardButton answer = QMessageBox::question(
          m_host.parentDialog, tr("Save Profile"),
          tr("The changes to the profile \"%1\" haven't been saved. Without saving, they only apply until the "
             "program is closed. Save them in the profile?")
              .arg(name),
          QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel, QMessageBox::Yes);
      if (answer == QMessageBox::Cancel) {
        return false;
      }
      if ((answer == QMessageBox::Yes) && !m_profileManager.writeProfile(*params, profile)) {
        QMessageBox::critical(m_host.parentDialog, tr("Error"), tr("Error saving the profile."));
        return false;
      }
    }
  }
  DefaultParamsProvider::getInstance().setParams(std::move(params), profile);
  ApplicationSettings::getInstance().set(ApplicationSettings::CurrentProfile, profile);
  return true;
}

bool DefaultParamsProfileController::isSavedInProfile(const DefaultParams& params, const QString& profile) const {
  const std::unique_ptr<DefaultParams> saved = m_profileManager.readProfile(profile);
  if (!saved) {
    return false;
  }
  // Compared as they would be written.
  return paramsAsXml(params) == paramsAsXml(*saved);
}

void DefaultParamsProfileController::setProfileReadOnly(const bool readOnly) {
  m_host.profileSaveButton->setVisible(!readOnly);
  m_host.profileDeleteButton->setVisible(!readOnly);
  m_host.readOnlyProfileHint->setVisible(readOnly);
  if (!readOnly) {
    m_hintBlinkTimer.stop();
    m_host.readOnlyProfileHint->setStyleSheet(readOnlyHintStyle(false));
  }

  for (QWidget* cover : m_readOnlyCovers) {
    cover->setVisible(readOnly);
    cover->raise();
  }
  // The covers keep the mouse away; without focus and with Shortcut/ShortcutOverride filtered,
  // the keyboard cannot change or activate the settings either.
  if (readOnly) {
    for (QWidget* settings : m_settingsAreas) {
      settings->installEventFilter(this);
      for (QObject* obj : settings->findChildren<QObject*>()) {
        obj->installEventFilter(this);
      }
      for (QWidget* widget : settings->findChildren<QWidget*>()) {
        if (widget->focusPolicy() != Qt::NoFocus) {
          m_focusPoliciesBeforeReadOnly.emplace_back(widget, widget->focusPolicy());
          widget->setFocusPolicy(Qt::NoFocus);
        }
      }
    }
  } else {
    for (QWidget* settings : m_settingsAreas) {
      settings->removeEventFilter(this);
      for (QObject* obj : settings->findChildren<QObject*>()) {
        obj->removeEventFilter(this);
      }
    }
    for (const auto& [widget, policy] : m_focusPoliciesBeforeReadOnly) {
      if (widget) {
        widget->setFocusPolicy(policy);
      }
    }
    m_focusPoliciesBeforeReadOnly.clear();
  }
}

void DefaultParamsProfileController::setupReadOnlyCovers() {
  for (int i = 0; i < m_host.tabWidget->count(); i++) {
    QWidget* tabPage = m_host.tabWidget->widget(i);
    // On tabs with scroll areas the covers lie on their viewports and stay in place while the
    // settings scroll beneath them.
    const QList<QScrollArea*> areas = tabPage->findChildren<QScrollArea*>();
    if (areas.isEmpty()) {
      m_settingsAreas.push_back(tabPage);
      m_readOnlyCovers.push_back(new ReadOnlyCover(tabPage, [this]() { highlightReadOnlyHint(); }));
      continue;
    }
    for (QScrollArea* area : areas) {
      if (area->widget()) {
        m_settingsAreas.push_back(area->widget());
        m_readOnlyCovers.push_back(new ReadOnlyCover(area->viewport(), [this]() { highlightReadOnlyHint(); }));
      }
    }
  }
}

void DefaultParamsProfileController::highlightReadOnlyHint() {
  m_hintBlinkStep = 0;
  advanceHintBlink();
}

void DefaultParamsProfileController::advanceHintBlink() {
  // The hint blinks twice in the accent color: accent, plain, accent, plain (milliseconds).
  static constexpr int kPhaseDurations[] = {500, 250, 500};
  const int phases = static_cast<int>(std::size(kPhaseDurations));
  const bool accent = (m_hintBlinkStep < phases) && (m_hintBlinkStep % 2 == 0);
  m_host.readOnlyProfileHint->setStyleSheet(readOnlyHintStyle(accent));
  if (m_hintBlinkStep < phases) {
    m_hintBlinkTimer.start(kPhaseDurations[m_hintBlinkStep]);
    ++m_hintBlinkStep;
  }
}
