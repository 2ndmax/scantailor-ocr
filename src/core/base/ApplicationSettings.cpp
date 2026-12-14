// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ApplicationSettings.h"

#include <QLatin1String>
#include <QLocale>
#include <QMutexLocker>

#include "ThreadBudget.h"

namespace {
constexpr const char* ACCENT_COLOR_KEY = "settings/accent_color";
constexpr const char* DEFAULT_ZONE_CREATION_MODE_KEY = "settings/default_zone_creation_mode";
constexpr int DEFAULT_ZONE_CREATION_MODE = 0;  // POLYGONAL
constexpr const char* DESKEW_HANDLE_DISTANCE_KEY = "settings/deskew_handle_distance";
constexpr int DEFAULT_DESKEW_HANDLE_DISTANCE = 90;
// The key of the former slider in the batch processing panel, so that its value is kept.
constexpr const char* PROCESSING_THREADS_KEY = "settings/batch_processing_threads";
}  // namespace

QString ApplicationSettings::defaultLanguage() {
  return QLocale::system().name();
}

ApplicationSettings::ApplicationSettings() = default;

ApplicationSettings& ApplicationSettings::getInstance() {
  static ApplicationSettings instance;
  return instance;
}

QVariant ApplicationSettings::readValue(const char* key, const QVariant& defaultValue) const {
  const QMutexLocker locker(&m_mutex);
  return m_settings.value(QLatin1String(key), defaultValue);
}

void ApplicationSettings::writeValue(const char* key, const QVariant& value) {
  const QMutexLocker locker(&m_mutex);
  m_settings.setValue(QLatin1String(key), value);
}

QColor ApplicationSettings::getAccentColor() const {
  const QString name = readValue(ACCENT_COLOR_KEY, QString()).toString();
  return name.isEmpty() ? QColor() : QColor(name);
}

void ApplicationSettings::setAccentColor(const QColor& color) {
  writeValue(ACCENT_COLOR_KEY, color.isValid() ? color.name() : QString());
}

int ApplicationSettings::getDefaultZoneCreationMode() const {
  const int v = readValue(DEFAULT_ZONE_CREATION_MODE_KEY, DEFAULT_ZONE_CREATION_MODE).toInt();
  return (v >= 0 && v <= 2) ? v : DEFAULT_ZONE_CREATION_MODE;
}

void ApplicationSettings::setDefaultZoneCreationMode(const int mode) {
  if (mode >= 0 && mode <= 2) {
    writeValue(DEFAULT_ZONE_CREATION_MODE_KEY, mode);
  }
}

int ApplicationSettings::getDeskewHandleDistance() const {
  bool ok = false;
  const int v = readValue(DESKEW_HANDLE_DISTANCE_KEY, DEFAULT_DESKEW_HANDLE_DISTANCE).toInt(&ok);
  if (!ok) {
    return DEFAULT_DESKEW_HANDLE_DISTANCE;
  }
  return qBound(MIN_DESKEW_HANDLE_DISTANCE, v, MAX_DESKEW_HANDLE_DISTANCE);
}

void ApplicationSettings::setDeskewHandleDistance(const int percent) {
  writeValue(DESKEW_HANDLE_DISTANCE_KEY, qBound(MIN_DESKEW_HANDLE_DISTANCE, percent, MAX_DESKEW_HANDLE_DISTANCE));
}

int ApplicationSettings::getProcessingThreads() const {
  bool ok = false;
  const int v = readValue(PROCESSING_THREADS_KEY, ThreadBudget::defaultThreads()).toInt(&ok);
  if (!ok) {
    return ThreadBudget::defaultThreads();
  }
  return qBound(1, v, ThreadBudget::availableThreads());
}

void ApplicationSettings::setProcessingThreads(const int threads) {
  const int value = qBound(1, threads, ThreadBudget::availableThreads());
  writeValue(PROCESSING_THREADS_KEY, value);
  ThreadBudget::setMaxThreads(value);
}

ColorModeDetector::Options ApplicationSettings::getColorDetectionOptions() const {
  ColorModeDetector::Options opts;
  opts.minColorShare = get(ColorDetectionMinColorShare);
  opts.usePictureZones = get(ColorDetectionUsePictureZones);
  opts.minPictureShare = get(ColorDetectionMinPictureShare);
  return opts;
}
