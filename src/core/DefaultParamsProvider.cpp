// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "DefaultParamsProvider.h"

#include <cassert>

#include "ApplicationSettings.h"
#include "DefaultParamsProfileManager.h"
#include "ProjectProfile.h"

DefaultParamsProvider::DefaultParamsProvider() {
  ApplicationSettings& settings = ApplicationSettings::getInstance();
  DefaultParamsProfileManager defaultParamsProfileManager;

  const QString storedName = settings.get(ApplicationSettings::CurrentProfile);
  DefaultParamsProfileManager::StartProfile start = defaultParamsProfileManager.startProfile(storedName);
  m_profile = std::move(start.params);
  m_profileName = start.name;
  if (start.storedName != storedName) {
    settings.set(ApplicationSettings::CurrentProfile, start.storedName);
  }
}

DefaultParamsProvider& DefaultParamsProvider::getInstance() {
  static DefaultParamsProvider instance;
  return instance;
}

QString DefaultParamsProvider::getProfileName() const {
  const QMutexLocker locker(&m_mutex);
  return m_profileName;
}

std::optional<QString> DefaultParamsProvider::readableProfileName() const {
  const QString activeName = getProfileName();
  if (ApplicationSettings::getInstance().get(ApplicationSettings::CurrentProfile) != activeName) {
    return std::nullopt;
  }
  return activeName;
}

ProjectProfile DefaultParamsProvider::getProfile() const {
  const QMutexLocker locker(&m_mutex);
  assert(m_profile != nullptr);
  return *m_profile;
}

void DefaultParamsProvider::setProfile(std::unique_ptr<ProjectProfile> params, const QString& name) {
  if (params == nullptr) {
    return;
  }

  const QMutexLocker locker(&m_mutex);
  m_profile = std::move(params);
  m_profileName = name;
}
