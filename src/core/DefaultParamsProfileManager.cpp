// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "DefaultParamsProfileManager.h"

#include <config.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTextStream>
#include <QtXml/QDomDocument>
#include <algorithm>

#include "PathNames.h"
#include "ProjectProfile.h"
#include "SettingsSetup.h"
#include "version.h"

using namespace page_split;
using namespace output;
using namespace page_layout;

namespace {
constexpr qint64 MAX_PROFILE_BYTES = 16LL * 1024 * 1024;

struct BuiltinProfileSpec {
  const char* name;
  const char* canonical;
  bool listed;
};

constexpr BuiltinProfileSpec BUILTIN_PROFILES[] = {
    {"Default", "Default", true},
    {"Minimal", "Minimal", true},
    {"Source", "Minimal", false},
};

bool isValidProfileName(const QString& name) {
  for (const QChar ch : name) {
    if (ch.isNull()) {
      return false;
    }
  }
  return path_names::invalidNameReason(name).isEmpty();
}
}  // namespace

DefaultParamsProfileManager::DefaultParamsProfileManager() {
  const QString portableConfigPath = settings_setup::portableConfigPath();
  if (!portableConfigPath.isNull()) {
    m_path = portableConfigPath + "/profiles";
  } else {
    const QString appDataLocation = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (!appDataLocation.isEmpty()) {
      m_path = appDataLocation + "/profiles";
    }
  }
}

DefaultParamsProfileManager::DefaultParamsProfileManager(const QString& path) : m_path(path) {}

bool DefaultParamsProfileManager::isBuiltinProfileName(const QString& name) {
  for (const BuiltinProfileSpec& spec : BUILTIN_PROFILES) {
    if (name == QLatin1String(spec.name)) {
      return true;
    }
  }
  return false;
}

QString DefaultParamsProfileManager::canonicalBuiltinProfileName(const QString& name) {
  for (const BuiltinProfileSpec& spec : BUILTIN_PROFILES) {
    if (name == QLatin1String(spec.name)) {
      return QLatin1String(spec.canonical);
    }
  }
  return QString();
}

std::vector<QString> DefaultParamsProfileManager::builtinProfileNames() {
  std::vector<QString> names;
  names.reserve(std::size(BUILTIN_PROFILES));
  for (const BuiltinProfileSpec& spec : BUILTIN_PROFILES) {
    names.emplace_back(QLatin1String(spec.name));
  }
  return names;
}

std::list<QString> DefaultParamsProfileManager::getProfileList() const {
  std::list<QString> profileList;
  if (m_path.isEmpty()) {
    return profileList;
  }

  QDir dir(m_path);
  if (dir.exists()) {
    const QList<QFileInfo> fileInfoList = dir.entryInfoList();
    for (const QFileInfo& fileInfo : fileInfoList) {
      if (fileInfo.isFile() && ((fileInfo.suffix() == "stp") || (fileInfo.suffix() == "xml"))) {
        // A profile can have both files.
        const QString name = fileInfo.completeBaseName();
        if (std::find(profileList.begin(), profileList.end(), name) == profileList.end()) {
          profileList.push_back(name);
        }
      }
    }
  }
  return profileList;
}

std::vector<DefaultParamsProfileManager::ProfileEntry> DefaultParamsProfileManager::listAvailableProfiles() const {
  std::vector<ProfileEntry> entries;
  for (const BuiltinProfileSpec& spec : BUILTIN_PROFILES) {
    if (spec.listed) {
      entries.push_back(ProfileEntry{QLatin1String(spec.name), true});
    }
  }

  const std::list<QString> fileNames = getProfileList();
  std::vector<QString> sorted(fileNames.begin(), fileNames.end());
  std::sort(sorted.begin(), sorted.end());
  for (const QString& name : sorted) {
    if (isBuiltinProfileName(name) || !readProfile(name)) {
      continue;
    }
    entries.push_back(ProfileEntry{name, false});
  }
  return entries;
}

QFileInfo DefaultParamsProfileManager::profileFile(const QString& name) const {
  if (m_path.isEmpty() || !isValidProfileName(name)) {
    return QFileInfo();
  }
  const QDir dir(m_path);
  // .xml is the format of older versions; once saved again, the profile is a .stp file.
  const QFileInfo stp(dir.absoluteFilePath(name + ".stp"));
  return stp.exists() ? stp : QFileInfo(dir.absoluteFilePath(name + ".xml"));
}

std::unique_ptr<ProjectProfile> DefaultParamsProfileManager::readProfile(const QString& name,
                                                                         LoadStatus* status) const {
  const QFileInfo profile = profileFile(name);
  if (profile.filePath().isEmpty() || !profile.exists()) {
    if (status) {
      *status = IO_ERROR;
    }
    return nullptr;
  }

  QFile profileFile(profile.filePath());
  if (!profileFile.open(QIODevice::ReadOnly)) {
    if (status) {
      *status = IO_ERROR;
    }
    return nullptr;
  }
  return readProfile(profileFile, status);
}

std::unique_ptr<ProjectProfile> DefaultParamsProfileManager::readProfile(QIODevice& device, LoadStatus* status) {
  if (!device.isSequential() && ((device.size() < 0) || (device.size() > MAX_PROFILE_BYTES))) {
    if (status) {
      *status = IO_ERROR;
    }
    return nullptr;
  }
  QDomDocument doc;
  if (!doc.setContent(&device)) {
    if (status) {
      *status = IO_ERROR;
    }
    return nullptr;
  }

  device.close();

  const QDomElement profileElement(doc.documentElement());
  if (profileElement.tagName() != QLatin1String("profile")) {
    if (status) {
      *status = IO_ERROR;
    }
    return nullptr;
  }
  // Older versions are fine, the defaults fill in what they lack. Profiles are saved as PROJECT_VERSION,
  // so accepting only that one would drop all of them with the next version.
  bool versionOk = false;
  const int version = profileElement.attribute("version").toInt(&versionOk);
  if (!versionOk || (version < PROJECT_VERSION_UPSTREAM_OLD) || (version > PROJECT_VERSION)) {
    if (status) {
      *status = INCOMPATIBLE_VERSION_ERROR;
    }
    return nullptr;
  }
  const QDomElement defaultParamsElement(profileElement.namedItem("default-params").toElement());
  if (defaultParamsElement.isNull()) {
    if (status) {
      *status = IO_ERROR;
    }
    return nullptr;
  }

  if (status) {
    *status = SUCCESS;
  }
  return std::make_unique<ProjectProfile>(defaultParamsElement);
}

bool DefaultParamsProfileManager::writeProfile(const ProjectProfile& params, const QString& name) const {
  if (m_path.isEmpty() || !isValidProfileName(name)) {
    return false;
  }
  QDomDocument doc;
  QDomElement rootElement(doc.createElement("profile"));
  doc.appendChild(rootElement);
  rootElement.setAttribute("version", PROJECT_VERSION);
  rootElement.appendChild(params.toXml(doc, "default-params"));

  QDir dir(m_path);
  if (!dir.exists() && !dir.mkpath(".")) {
    return false;
  }

  // Replaces an existing profile only once the new one has been written completely.
  QSaveFile file(dir.absoluteFilePath(name + ".stp"));
  if (!file.open(QIODevice::WriteOnly)) {
    return false;
  }
  QTextStream textStream(&file);
  doc.save(textStream, 2);
  textStream.flush();
  return file.commit();
}

std::unique_ptr<ProjectProfile> DefaultParamsProfileManager::createDefaultProfile() const {
  return std::make_unique<ProjectProfile>();
}

std::unique_ptr<ProjectProfile> DefaultParamsProfileManager::createMinimalProfile() const {
  auto profile = std::make_unique<ProjectProfile>();
  profile->defaults.deskew.mode = MODE_MANUAL;
  profile->defaults.pageSplit.layoutType = SINGLE_PAGE_UNCUT;
  profile->defaults.selectContent.contentDetectEnabled = false;
  profile->defaults.pageLayout.hardMargins = Margins(0, 0, 0, 0);
  profile->defaults.pageLayout.alignment.setNull(true);

  ColorParams colorParams;
  colorParams.setColorMode(COLOR_GRAYSCALE);

  ColorCommonOptions colorCommonOptions;
  colorCommonOptions.setFillMargins(false);
  colorParams.setColorCommonOptions(colorCommonOptions);

  profile->defaults.outputOptions.colorParams = colorParams;
  return profile;
}

std::unique_ptr<ProjectProfile> DefaultParamsProfileManager::createBuiltinProfile(const QString& name) const {
  const QString canonical = canonicalBuiltinProfileName(name);
  if (canonical == QLatin1String("Default")) {
    return createDefaultProfile();
  }
  if (canonical == QLatin1String("Minimal")) {
    return createMinimalProfile();
  }
  return nullptr;
}

DefaultParamsProfileManager::ResolvedProfile DefaultParamsProfileManager::resolveProfile(
    const QString& nameOrFile) const {
  ResolvedProfile resolved;
  if (nameOrFile.endsWith(QLatin1String(".stp"), Qt::CaseInsensitive)) {
    resolved.isFile = true;
    QFile file(nameOrFile);
    if (file.open(QIODevice::ReadOnly)) {
      resolved.params = readProfile(file);
    }
    if (resolved.params) {
      resolved.canonicalName = nameOrFile;
    }
    return resolved;
  }

  const QString canonical = canonicalBuiltinProfileName(nameOrFile);
  if (!canonical.isEmpty()) {
    resolved.params = createBuiltinProfile(canonical);
    if (resolved.params) {
      resolved.canonicalName = canonical;
    }
    return resolved;
  }

  resolved.params = readProfile(nameOrFile);
  if (resolved.params) {
    resolved.canonicalName = nameOrFile;
  }
  return resolved;
}

DefaultParamsProfileManager::StartProfile DefaultParamsProfileManager::startProfile(const QString& storedName) const {
  StartProfile start;
  const QString canonical = canonicalBuiltinProfileName(storedName);
  if (!canonical.isEmpty()) {
    start.params = createBuiltinProfile(canonical);
    start.name = canonical;
  } else {
    start.params = readProfile(storedName);
    if (start.params != nullptr) {
      start.name = storedName;
    } else {
      start.params = createDefaultProfile();
      start.name = "Default";
      if (profileFile(storedName).exists()) {
        // Locked for a moment (virus scanner, cloud sync), damaged or from a newer version:
        // the defaults are used for this session, the user's choice is kept for the next start.
        start.storedName = storedName;
        return start;
      }
    }
  }
  start.storedName = start.name;
  return start;
}

bool DefaultParamsProfileManager::deleteProfile(const QString& name) const {
  if (m_path.isEmpty() || !isValidProfileName(name)) {
    return false;
  }
  // Both files go, or the old .xml one would take the place of the deleted profile.
  const QDir dir(m_path);
  bool found = false;
  for (const QString& suffix : {QStringLiteral(".stp"), QStringLiteral(".xml")}) {
    QFile file(dir.absoluteFilePath(name + suffix));
    if (file.exists()) {
      found = true;
      if (!file.remove()) {
        return false;
      }
    }
  }
  return found;
}
