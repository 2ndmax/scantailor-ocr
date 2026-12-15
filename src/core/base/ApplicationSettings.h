// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_APPLICATIONSETTINGS_H_
#define SCANTAILOR_CORE_APPLICATIONSETTINGS_H_


#include <foundation/NonCopyable.h>

#include <QColor>
#include <QLatin1String>
#include <QMutex>
#include <QSettings>
#include <QSize>
#include <QSizeF>
#include <QString>
#include <QVariant>
#include <cmath>
#include <type_traits>
#include <utility>

#include "ColorModeDetector.h"

class ApplicationSettings;

namespace application_settings_detail {
template <typename T>
T convertVariant(const QVariant& raw) {
  if constexpr (std::is_same_v<T, bool>) {
    return raw.toBool();
  } else if constexpr (std::is_same_v<T, QString>) {
    return raw.toString();
  } else if constexpr (std::is_same_v<T, QSize>) {
    return raw.toSize();
  } else if constexpr (std::is_same_v<T, QSizeF>) {
    return raw.toSizeF();
  } else if constexpr (std::is_same_v<T, double>) {
    return raw.toDouble();
  } else {
    return raw.value<T>();
  }
}

// Settings files can be damaged or edited by hand; rules recover valid values on read.
struct DirectRule {
  template <typename T>
  T fromVariant(const QVariant& raw, const T& /*fallback*/) const {
    return convertVariant<T>(raw);
  }

  template <typename SettingT>
  QVariant toStored(const typename SettingT::ValueType& value, const SettingT& /*setting*/) const {
    return QVariant::fromValue(value);
  }
};

struct PositiveDoubleRule {
  double fromVariant(const QVariant& raw, const double fallback) const {
    const double v = raw.toDouble();
    return (std::isfinite(v) && v > 0.0) ? v : fallback;
  }

  template <typename SettingT>
  QVariant toStored(const double value, const SettingT& /*setting*/) const {
    return value;
  }
};

struct NonNegativeDoubleRule {
  double fromVariant(const QVariant& raw, const double fallback) const {
    const double v = raw.toDouble();
    return (std::isfinite(v) && v >= 0.0) ? v : fallback;
  }

  template <typename SettingT>
  QVariant toStored(const double value, const SettingT& /*setting*/) const {
    return value;
  }
};

struct PositiveSizeRule {
  template <typename SizeT>
  SizeT fromVariant(const QVariant& raw, const SizeT& fallback) const {
    const SizeT size = convertVariant<SizeT>(raw);
    return (size.width() > 0 && size.height() > 0) ? size : fallback;
  }

  template <typename SettingT>
  QVariant toStored(const typename SettingT::ValueType& value, const SettingT& /*setting*/) const {
    return QVariant::fromValue(value);
  }
};

struct BoundedDoubleRule {
  double minValue;
  double maxValue;

  double fromVariant(const QVariant& raw, const double fallback) const {
    bool ok = false;
    const double v = raw.toDouble(&ok);
    return (ok && std::isfinite(v)) ? qBound(minValue, v, maxValue) : fallback;
  }

  template <typename SettingT>
  QVariant toStored(const double value, const SettingT& setting) const {
    return std::isfinite(value) ? qBound(minValue, value, maxValue) : setting.defaultValue();
  }
};

/**
 * Typed, non-forging descriptor for an application setting. Only ApplicationSettings may
 * construct descriptors so keys, types, and validation rules stay centralized.
 */
template <typename T, typename Rule = DirectRule>
class Setting {
 public:
  using ValueType = T;

  Setting(const Setting&) = delete;
  Setting& operator=(const Setting&) = delete;

  T defaultValue() const { return m_defaultFn ? m_defaultFn() : m_defaultValue; }

 private:
  friend class ::ApplicationSettings;

  constexpr Setting(const char* key, T defaultValue, Rule rule = {})
      : m_key(key), m_defaultValue(std::move(defaultValue)), m_rule(rule) {}

  constexpr Setting(const char* key, T (*defaultFn)(), Rule rule = {})
      : m_key(key), m_defaultFn(defaultFn), m_rule(rule) {}

  const char* m_key;
  T m_defaultValue{};
  T (*m_defaultFn)() = nullptr;
  Rule m_rule{};
};
}  // namespace application_settings_detail

class ApplicationSettings {
  DECLARE_NON_COPYABLE(ApplicationSettings)
 private:
  static constexpr ColorModeDetector::Options kDefaultColorDetection{};

  static QString defaultLanguage();

  using DirectRule = application_settings_detail::DirectRule;
  using PositiveDoubleRule = application_settings_detail::PositiveDoubleRule;
  using NonNegativeDoubleRule = application_settings_detail::NonNegativeDoubleRule;
  using PositiveSizeRule = application_settings_detail::PositiveSizeRule;
  using BoundedDoubleRule = application_settings_detail::BoundedDoubleRule;

  ApplicationSettings();

 public:
  template <typename T, typename Rule = DirectRule>
  using Setting = application_settings_detail::Setting<T, Rule>;

  inline static constexpr Setting<bool> OpenGlEnabled{"settings/enable_opengl", false};
  // Also the fallback of ColorSchemeFactory for unknown names.
  inline static const Setting<QString> ColorScheme{"settings/color_scheme", QStringLiteral("dark")};
  inline static constexpr Setting<bool> AutoSaveProject{"settings/auto_save_project", false};
  inline static constexpr Setting<bool> HighlightDeviation{"settings/highlight_deviation", true};
  inline static constexpr Setting<double, PositiveDoubleRule> DeskewDeviationCoef{"settings/deskew_deviation_coef",
                                                                                  1.5};
  inline static constexpr Setting<double, NonNegativeDoubleRule> DeskewDeviationThreshold{
      "settings/deskew_deviation_threshold", 1.0};
  inline static constexpr Setting<double, PositiveDoubleRule> SelectContentDeviationCoef{
      "settings/select_content_deviation_coef", 0.35};
  inline static constexpr Setting<double, NonNegativeDoubleRule> SelectContentDeviationThreshold{
      "settings/select_content_deviation_threshold", 1.0};
  inline static constexpr Setting<double, PositiveDoubleRule> MarginsDeviationCoef{"settings/margins_deviation_coef",
                                                                                   0.35};
  inline static constexpr Setting<double, NonNegativeDoubleRule> MarginsDeviationThreshold{
      "settings/margins_deviation_threshold", 1.0};
  inline static constexpr Setting<QSize, PositiveSizeRule> ThumbnailQuality{"settings/thumbnail_quality",
                                                                            QSize(200, 200)};
  inline static constexpr Setting<QSizeF, PositiveSizeRule> MaxLogicalThumbnailSize{"settings/max_logical_thumb_size",
                                                                                    QSizeF(250, 160)};
  inline static constexpr Setting<bool> SingleColumnThumbnailDisplay{"settings/single_column_thumbnail_display", false};
  inline static const Setting<QString> Language{"settings/language", &defaultLanguage};
  inline static const Setting<QString> Units{"settings/units", QStringLiteral("mm")};
  inline static const Setting<QString> CurrentProfile{"settings/current_profile", QStringLiteral("Default")};
  inline static constexpr Setting<bool> CancelingSelectionQuestion{"settings/selection_canceling_question", true};
  /** Show center guides in Output view. Issue #82. */
  inline static constexpr Setting<bool> OutputShowGuides{"settings/output_show_guides", false};
  /** Show the rectangle of the margins in the Margins view; its corners then change the margins. */
  inline static constexpr Setting<bool> PageLayoutShowMiddleRect{"settings/page_layout_show_middle_rect", true};
  inline static constexpr Setting<double, BoundedDoubleRule> ColorDetectionMinColorShare{
      "settings/color_detection_min_color_share", kDefaultColorDetection.minColorShare, BoundedDoubleRule{0.0, 1.0}};
  inline static constexpr Setting<bool> ColorDetectionUsePictureZones{"settings/color_detection_use_picture_zones",
                                                                      kDefaultColorDetection.usePictureZones};
  inline static constexpr Setting<double, BoundedDoubleRule> ColorDetectionMinPictureShare{
      "settings/color_detection_min_picture_share", kDefaultColorDetection.minPictureShare,
      BoundedDoubleRule{0.01, 0.95}};

  static ApplicationSettings& getInstance();

  template <typename T, typename Rule>
  T get(const Setting<T, Rule>& setting) const {
    const T fallback = setting.defaultValue();
    return setting.m_rule.fromVariant(readValue(setting.m_key, QVariant::fromValue(fallback)), fallback);
  }

  template <typename T, typename Rule>
  void set(const Setting<T, Rule>& setting, const T& value) {
    writeValue(setting.m_key, setting.m_rule.toStored(value, setting));
  }

  /** The accent color chosen by the user, or an invalid color for the default of the color scheme. */
  QColor getAccentColor() const;

  void setAccentColor(const QColor& color);

  /** Default zone creation mode: 0=polygonal (Z), 1=lasso (X), 2=rectangular (C). Issue #15. */
  int getDefaultZoneCreationMode() const;

  void setDefaultZoneCreationMode(int mode);

  /**
   * Distance of the deskew and oblique drag handles from the image center, in percent of the
   * largest possible distance (handles at the edge of the view). Smaller values move the
   * handles away from the edge, at the cost of a coarser angle per pixel of mouse movement.
   */
  int getDeskewHandleDistance() const;

  void setDeskewHandleDistance(int percent);

  static constexpr int MIN_DESKEW_HANDLE_DISTANCE = 30;
  static constexpr int MAX_DESKEW_HANDLE_DISTANCE = 100;

  /**
   * The processor threads for all parallel work (see ThreadBudget), 1 to ThreadBudget::availableThreads().
   * Without an entry ThreadBudget::defaultThreads(). Setting it also sets the ThreadBudget.
   */
  int getProcessingThreads() const;

  void setProcessingThreads(int threads);

  ColorModeDetector::Options getColorDetectionOptions() const;

 private:
  QVariant readValue(const char* key, const QVariant& defaultValue) const;

  void writeValue(const char* key, const QVariant& value);

  // QSettings is only reentrant, not thread-safe. But the settings are read
  // from worker threads as well,
  // so all access to m_settings is serialized.
  mutable QMutex m_mutex;
  QSettings m_settings;
};


#endif  // SCANTAILOR_CORE_APPLICATIONSETTINGS_H_
