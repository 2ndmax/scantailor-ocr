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
#include <QStringList>
#include <QVariant>
#include <type_traits>
#include <utility>

#include "ColorModeDetector.h"

class ApplicationSettings {
  DECLARE_NON_COPYABLE(ApplicationSettings)
 private:
  static constexpr ColorModeDetector::Options kDefaultColorDetection{};

  static QString defaultLanguage();

  template <typename T>
  static T convertVariant(const QVariant& raw) {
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

  struct DirectRule {
    template <typename SettingT>
    typename SettingT::ValueType fromVariant(const QVariant& raw, const SettingT& /*setting*/) const {
      return convertVariant<typename SettingT::ValueType>(raw);
    }

    template <typename SettingT>
    QVariant toStored(const typename SettingT::ValueType& value, const SettingT& /*setting*/) const {
      return QVariant::fromValue(value);
    }
  };

  ApplicationSettings();

 public:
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
    friend class ApplicationSettings;

    constexpr Setting(const char* key, T defaultValue, Rule rule = {})
        : m_key(key), m_defaultValue(std::move(defaultValue)), m_rule(rule) {}

    constexpr Setting(const char* key, T (*defaultFn)(), Rule rule = {})
        : m_key(key), m_defaultFn(defaultFn), m_rule(rule) {}

    const char* m_key;
    T m_defaultValue{};
    T (*m_defaultFn)() = nullptr;
    Rule m_rule{};
  };

  inline static constexpr Setting<bool> OpenGlEnabled{"settings/enable_opengl", false};
  // Also the fallback of ColorSchemeFactory for unknown names.
  inline static const Setting<QString> ColorScheme{"settings/color_scheme", QStringLiteral("dark")};
  inline static constexpr Setting<bool> AutoSaveProject{"settings/auto_save_project", false};
  inline static constexpr Setting<bool> HighlightDeviation{"settings/highlight_deviation", true};
  inline static constexpr Setting<bool> SingleColumnThumbnailDisplay{"settings/single_column_thumbnail_display", false};
  inline static const Setting<QString> Language{"settings/language", &defaultLanguage};
  inline static const Setting<QString> Units{"settings/units", QStringLiteral("mm")};
  inline static const Setting<QString> CurrentProfile{"settings/current_profile", QStringLiteral("Default")};
  inline static constexpr Setting<bool> CancelingSelectionQuestion{"settings/selection_canceling_question", true};
  /** Show center guides in Output view. Issue #82. */
  inline static constexpr Setting<bool> OutputShowGuides{"settings/output_show_guides", false};
  /** Show the rectangle of the margins in the Margins view; its corners then change the margins. */
  inline static constexpr Setting<bool> PageLayoutShowMiddleRect{"settings/page_layout_show_middle_rect", true};
  inline static constexpr Setting<bool> ColorDetectionUsePictureZones{"settings/color_detection_use_picture_zones",
                                                                      kDefaultColorDetection.usePictureZones};

  static ApplicationSettings& getInstance();

  template <typename T, typename Rule>
  T get(const Setting<T, Rule>& setting) const {
    return setting.m_rule.fromVariant(readValue(setting.m_key, QVariant::fromValue(setting.defaultValue())), setting);
  }

  template <typename T, typename Rule>
  void set(const Setting<T, Rule>& setting, const T& value) {
    writeValue(setting.m_key, setting.m_rule.toStored(value, setting));
  }

  /** The accent color chosen by the user, or an invalid color for the default of the color scheme. */
  QColor getAccentColor() const;

  void setAccentColor(const QColor& color);

  double getDeskewDeviationCoef() const;

  void setDeskewDeviationCoef(double value);

  double getDeskewDeviationThreshold() const;

  void setDeskewDeviationThreshold(double value);

  double getSelectContentDeviationCoef() const;

  void setSelectContentDeviationCoef(double value);

  double getSelectContentDeviationThreshold() const;

  void setSelectContentDeviationThreshold(double value);

  double getMarginsDeviationCoef() const;

  void setMarginsDeviationCoef(double value);

  double getMarginsDeviationThreshold() const;

  void setMarginsDeviationThreshold(double value);

  QSize getThumbnailQuality() const;

  void setThumbnailQuality(const QSize& quality);

  QSizeF getMaxLogicalThumbnailSize() const;

  void setMaxLogicalThumbnailSize(const QSizeF& size);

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

  static const int MIN_DESKEW_HANDLE_DISTANCE;
  static const int MAX_DESKEW_HANDLE_DISTANCE;

  /**
   * The processor threads for all parallel work (see ThreadBudget), 1 to ThreadBudget::availableThreads().
   * Without an entry ThreadBudget::defaultThreads(). Setting it also sets the ThreadBudget.
   */
  int getProcessingThreads() const;

  void setProcessingThreads(int threads);

  double getColorDetectionMinColorShare() const;

  void setColorDetectionMinColorShare(double share);

  double getColorDetectionMinPictureShare() const;

  void setColorDetectionMinPictureShare(double share);

  ColorModeDetector::Options getColorDetectionOptions() const;

 private:
  static inline QString getKey(const QString& keyName);

  static const double DEFAULT_DESKEW_DEVIATION_COEF;
  static const double DEFAULT_DESKEW_DEVIATION_THRESHOLD;
  static const double DEFAULT_SELECT_CONTENT_DEVIATION_COEF;
  static const double DEFAULT_SELECT_CONTENT_DEVIATION_THRESHOLD;
  static const double DEFAULT_MARGINS_DEVIATION_COEF;
  static const double DEFAULT_MARGINS_DEVIATION_THRESHOLD;
  static const QSize DEFAULT_THUMBNAIL_QUALITY;
  static const QSizeF DEFAULT_MAX_LOGICAL_THUMBNAIL_SIZE;

  static const QString ROOT_KEY;
  static const QString ACCENT_COLOR_KEY;
  static const QString DESKEW_DEVIATION_COEF_KEY;
  static const QString DESKEW_DEVIATION_THRESHOLD_KEY;
  static const QString SELECT_CONTENT_DEVIATION_COEF_KEY;
  static const QString SELECT_CONTENT_DEVIATION_THRESHOLD_KEY;
  static const QString MARGINS_DEVIATION_COEF_KEY;
  static const QString MARGINS_DEVIATION_THRESHOLD_KEY;
  static const QString THUMBNAIL_QUALITY_KEY;
  static const QString MAX_LOGICAL_THUMBNAIL_SIZE_KEY;
  static const QString DEFAULT_ZONE_CREATION_MODE_KEY;
  static const QString DESKEW_HANDLE_DISTANCE_KEY;
  static const QString PROCESSING_THREADS_KEY;
  static const QString COLOR_DETECTION_MIN_COLOR_SHARE_KEY;
  static const QString COLOR_DETECTION_MIN_PICTURE_SHARE_KEY;

  static const int DEFAULT_ZONE_CREATION_MODE;  // 0 = polygonal
  static const int DEFAULT_DESKEW_HANDLE_DISTANCE;
  static const double DEFAULT_COLOR_DETECTION_MIN_COLOR_SHARE;
  static const double DEFAULT_COLOR_DETECTION_MIN_PICTURE_SHARE;

  QVariant readValue(const char* key, const QVariant& defaultValue) const;
  QVariant readValue(const QString& key, const QVariant& defaultValue) const;

  void writeValue(const char* key, const QVariant& value);
  void writeValue(const QString& key, const QVariant& value);

  // QSettings is only reentrant, not thread-safe. But the settings are read
  // from worker threads as well,
  // so all access to m_settings is serialized.
  mutable QMutex m_mutex;
  QSettings m_settings;
};


#endif  // SCANTAILOR_CORE_APPLICATIONSETTINGS_H_
