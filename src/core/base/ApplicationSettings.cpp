// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ApplicationSettings.h"

#include <QLocale>
#include <QtCore/QSettings>
#include <cmath>

#include "ThreadBudget.h"

const double ApplicationSettings::DEFAULT_DESKEW_DEVIATION_COEF = 1.5;
const double ApplicationSettings::DEFAULT_DESKEW_DEVIATION_THRESHOLD = 1.0;
const double ApplicationSettings::DEFAULT_SELECT_CONTENT_DEVIATION_COEF = 0.35;
const double ApplicationSettings::DEFAULT_SELECT_CONTENT_DEVIATION_THRESHOLD = 1.0;
const double ApplicationSettings::DEFAULT_MARGINS_DEVIATION_COEF = 0.35;
const double ApplicationSettings::DEFAULT_MARGINS_DEVIATION_THRESHOLD = 1.0;
const QSize ApplicationSettings::DEFAULT_THUMBNAIL_QUALITY = QSize(200, 200);
const QSizeF ApplicationSettings::DEFAULT_MAX_LOGICAL_THUMBNAIL_SIZE = QSizeF(250, 160);

const QString ApplicationSettings::ROOT_KEY = "settings";
const QString ApplicationSettings::ACCENT_COLOR_KEY = "accent_color";
const QString ApplicationSettings::DESKEW_DEVIATION_COEF_KEY = "deskew_deviation_coef";
const QString ApplicationSettings::DESKEW_DEVIATION_THRESHOLD_KEY = "deskew_deviation_threshold";
const QString ApplicationSettings::SELECT_CONTENT_DEVIATION_COEF_KEY = "select_content_deviation_coef";
const QString ApplicationSettings::SELECT_CONTENT_DEVIATION_THRESHOLD_KEY = "select_content_deviation_threshold";
const QString ApplicationSettings::MARGINS_DEVIATION_COEF_KEY = "margins_deviation_coef";
const QString ApplicationSettings::MARGINS_DEVIATION_THRESHOLD_KEY = "margins_deviation_threshold";
const QString ApplicationSettings::THUMBNAIL_QUALITY_KEY = "thumbnail_quality";
const QString ApplicationSettings::MAX_LOGICAL_THUMBNAIL_SIZE_KEY = "max_logical_thumb_size";
const QString ApplicationSettings::DEFAULT_ZONE_CREATION_MODE_KEY = "default_zone_creation_mode";
const int ApplicationSettings::DEFAULT_ZONE_CREATION_MODE = 0;  // POLYGONAL
const QString ApplicationSettings::DESKEW_HANDLE_DISTANCE_KEY = "deskew_handle_distance";
const int ApplicationSettings::DEFAULT_DESKEW_HANDLE_DISTANCE = 90;
const int ApplicationSettings::MIN_DESKEW_HANDLE_DISTANCE = 30;
const int ApplicationSettings::MAX_DESKEW_HANDLE_DISTANCE = 100;
// The key of the former slider in the batch processing panel, so that its value is kept.
const QString ApplicationSettings::PROCESSING_THREADS_KEY = "batch_processing_threads";
const QString ApplicationSettings::COLOR_DETECTION_MIN_COLOR_SHARE_KEY = "color_detection_min_color_share";
const QString ApplicationSettings::COLOR_DETECTION_MIN_PICTURE_SHARE_KEY = "color_detection_min_picture_share";
const double ApplicationSettings::DEFAULT_COLOR_DETECTION_MIN_COLOR_SHARE = 0.03;
const double ApplicationSettings::DEFAULT_COLOR_DETECTION_MIN_PICTURE_SHARE = 0.05;

QString ApplicationSettings::defaultLanguage() {
  return QLocale::system().name();
}

QString ApplicationSettings::getKey(const QString& keyName) {
  return ApplicationSettings::ROOT_KEY + '/' + keyName;
}

ApplicationSettings::ApplicationSettings() = default;

ApplicationSettings& ApplicationSettings::getInstance() {
  static ApplicationSettings instance;
  return instance;
}

// Settings files can be damaged or edited by hand. These return the stored value only if it can be used.
static double positiveOrDefault(const double value, const double defaultValue) {
  return (std::isfinite(value) && value > 0.0) ? value : defaultValue;
}

static double nonNegativeOrDefault(const double value, const double defaultValue) {
  return (std::isfinite(value) && value >= 0.0) ? value : defaultValue;
}

QVariant ApplicationSettings::readValue(const char* key, const QVariant& defaultValue) const {
  const QMutexLocker locker(&m_mutex);
  return m_settings.value(QLatin1String(key), defaultValue);
}

QVariant ApplicationSettings::readValue(const QString& key, const QVariant& defaultValue) const {
  const QMutexLocker locker(&m_mutex);
  return m_settings.value(key, defaultValue);
}

void ApplicationSettings::writeValue(const char* key, const QVariant& value) {
  const QMutexLocker locker(&m_mutex);
  m_settings.setValue(QLatin1String(key), value);
}

void ApplicationSettings::writeValue(const QString& key, const QVariant& value) {
  const QMutexLocker locker(&m_mutex);
  m_settings.setValue(key, value);
}

QColor ApplicationSettings::getAccentColor() const {
  const QString name = readValue(getKey(ACCENT_COLOR_KEY), QString()).toString();
  return name.isEmpty() ? QColor() : QColor(name);
}

void ApplicationSettings::setAccentColor(const QColor& color) {
  writeValue(getKey(ACCENT_COLOR_KEY), color.isValid() ? color.name() : QString());
}

double ApplicationSettings::getDeskewDeviationCoef() const {
  return positiveOrDefault(readValue(getKey(DESKEW_DEVIATION_COEF_KEY), DEFAULT_DESKEW_DEVIATION_COEF).toDouble(),
                           DEFAULT_DESKEW_DEVIATION_COEF);
}

void ApplicationSettings::setDeskewDeviationCoef(double value) {
  writeValue(getKey(DESKEW_DEVIATION_COEF_KEY), value);
}

double ApplicationSettings::getDeskewDeviationThreshold() const {
  return nonNegativeOrDefault(
      readValue(getKey(DESKEW_DEVIATION_THRESHOLD_KEY), DEFAULT_DESKEW_DEVIATION_THRESHOLD).toDouble(),
      DEFAULT_DESKEW_DEVIATION_THRESHOLD);
}

void ApplicationSettings::setDeskewDeviationThreshold(double value) {
  writeValue(getKey(DESKEW_DEVIATION_THRESHOLD_KEY), value);
}

double ApplicationSettings::getSelectContentDeviationCoef() const {
  return positiveOrDefault(
      readValue(getKey(SELECT_CONTENT_DEVIATION_COEF_KEY), DEFAULT_SELECT_CONTENT_DEVIATION_COEF).toDouble(),
      DEFAULT_SELECT_CONTENT_DEVIATION_COEF);
}

void ApplicationSettings::setSelectContentDeviationCoef(double value) {
  writeValue(getKey(SELECT_CONTENT_DEVIATION_COEF_KEY), value);
}

double ApplicationSettings::getSelectContentDeviationThreshold() const {
  return nonNegativeOrDefault(
      readValue(getKey(SELECT_CONTENT_DEVIATION_THRESHOLD_KEY), DEFAULT_SELECT_CONTENT_DEVIATION_THRESHOLD).toDouble(),
      DEFAULT_SELECT_CONTENT_DEVIATION_THRESHOLD);
}

void ApplicationSettings::setSelectContentDeviationThreshold(double value) {
  writeValue(getKey(SELECT_CONTENT_DEVIATION_THRESHOLD_KEY), value);
}

double ApplicationSettings::getMarginsDeviationCoef() const {
  return positiveOrDefault(readValue(getKey(MARGINS_DEVIATION_COEF_KEY), DEFAULT_MARGINS_DEVIATION_COEF).toDouble(),
                           DEFAULT_MARGINS_DEVIATION_COEF);
}

void ApplicationSettings::setMarginsDeviationCoef(double value) {
  writeValue(getKey(MARGINS_DEVIATION_COEF_KEY), value);
}

double ApplicationSettings::getMarginsDeviationThreshold() const {
  return nonNegativeOrDefault(
      readValue(getKey(MARGINS_DEVIATION_THRESHOLD_KEY), DEFAULT_MARGINS_DEVIATION_THRESHOLD).toDouble(),
      DEFAULT_MARGINS_DEVIATION_THRESHOLD);
}

void ApplicationSettings::setMarginsDeviationThreshold(double value) {
  writeValue(getKey(MARGINS_DEVIATION_THRESHOLD_KEY), value);
}

QSize ApplicationSettings::getThumbnailQuality() const {
  const QSize size = readValue(getKey(THUMBNAIL_QUALITY_KEY), DEFAULT_THUMBNAIL_QUALITY).toSize();
  return (size.width() > 0 && size.height() > 0) ? size : DEFAULT_THUMBNAIL_QUALITY;
}

void ApplicationSettings::setThumbnailQuality(const QSize& quality) {
  writeValue(getKey(THUMBNAIL_QUALITY_KEY), quality);
}

QSizeF ApplicationSettings::getMaxLogicalThumbnailSize() const {
  const QSizeF size = readValue(getKey(MAX_LOGICAL_THUMBNAIL_SIZE_KEY), DEFAULT_MAX_LOGICAL_THUMBNAIL_SIZE).toSizeF();
  return (size.width() > 0 && size.height() > 0) ? size : DEFAULT_MAX_LOGICAL_THUMBNAIL_SIZE;
}

void ApplicationSettings::setMaxLogicalThumbnailSize(const QSizeF& size) {
  writeValue(getKey(MAX_LOGICAL_THUMBNAIL_SIZE_KEY), size);
}

int ApplicationSettings::getDefaultZoneCreationMode() const {
  const int v = readValue(getKey(DEFAULT_ZONE_CREATION_MODE_KEY), DEFAULT_ZONE_CREATION_MODE).toInt();
  return (v >= 0 && v <= 2) ? v : DEFAULT_ZONE_CREATION_MODE;
}

void ApplicationSettings::setDefaultZoneCreationMode(const int mode) {
  if (mode >= 0 && mode <= 2) {
    writeValue(getKey(DEFAULT_ZONE_CREATION_MODE_KEY), mode);
  }
}

int ApplicationSettings::getDeskewHandleDistance() const {
  bool ok = false;
  const int v = readValue(getKey(DESKEW_HANDLE_DISTANCE_KEY), DEFAULT_DESKEW_HANDLE_DISTANCE).toInt(&ok);
  if (!ok) {
    return DEFAULT_DESKEW_HANDLE_DISTANCE;
  }
  return qBound(MIN_DESKEW_HANDLE_DISTANCE, v, MAX_DESKEW_HANDLE_DISTANCE);
}

void ApplicationSettings::setDeskewHandleDistance(const int percent) {
  writeValue(getKey(DESKEW_HANDLE_DISTANCE_KEY),
             qBound(MIN_DESKEW_HANDLE_DISTANCE, percent, MAX_DESKEW_HANDLE_DISTANCE));
}

int ApplicationSettings::getProcessingThreads() const {
  bool ok = false;
  const int v = readValue(getKey(PROCESSING_THREADS_KEY), ThreadBudget::defaultThreads()).toInt(&ok);
  if (!ok) {
    return ThreadBudget::defaultThreads();
  }
  return qBound(1, v, ThreadBudget::availableThreads());
}

void ApplicationSettings::setProcessingThreads(const int threads) {
  const int value = qBound(1, threads, ThreadBudget::availableThreads());
  writeValue(getKey(PROCESSING_THREADS_KEY), value);
  ThreadBudget::setMaxThreads(value);
}

static double boundedOrDefault(const QVariant& raw, const double minVal, const double maxVal, const double defaultVal) {
  bool ok = false;
  const double value = raw.toDouble(&ok);
  if (!ok || !std::isfinite(value)) {
    return defaultVal;
  }
  return qBound(minVal, value, maxVal);
}

double ApplicationSettings::getColorDetectionMinColorShare() const {
  return boundedOrDefault(
      readValue(getKey(COLOR_DETECTION_MIN_COLOR_SHARE_KEY), DEFAULT_COLOR_DETECTION_MIN_COLOR_SHARE), 0.0, 1.0,
      DEFAULT_COLOR_DETECTION_MIN_COLOR_SHARE);
}

void ApplicationSettings::setColorDetectionMinColorShare(const double share) {
  const double value = std::isfinite(share) ? qBound(0.0, share, 1.0) : DEFAULT_COLOR_DETECTION_MIN_COLOR_SHARE;
  writeValue(getKey(COLOR_DETECTION_MIN_COLOR_SHARE_KEY), value);
}

double ApplicationSettings::getColorDetectionMinPictureShare() const {
  return boundedOrDefault(
      readValue(getKey(COLOR_DETECTION_MIN_PICTURE_SHARE_KEY), DEFAULT_COLOR_DETECTION_MIN_PICTURE_SHARE), 0.01, 0.95,
      DEFAULT_COLOR_DETECTION_MIN_PICTURE_SHARE);
}

void ApplicationSettings::setColorDetectionMinPictureShare(const double share) {
  const double value = std::isfinite(share) ? qBound(0.01, share, 0.95) : DEFAULT_COLOR_DETECTION_MIN_PICTURE_SHARE;
  writeValue(getKey(COLOR_DETECTION_MIN_PICTURE_SHARE_KEY), value);
}

ColorModeDetector::Options ApplicationSettings::getColorDetectionOptions() const {
  ColorModeDetector::Options opts;
  opts.minColorShare = getColorDetectionMinColorShare();
  opts.usePictureZones = get(ColorDetectionUsePictureZones);
  opts.minPictureShare = getColorDetectionMinPictureShare();
  return opts;
}
