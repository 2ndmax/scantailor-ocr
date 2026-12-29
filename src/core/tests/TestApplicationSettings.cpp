// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <ApplicationSettings.h>
#include <ColorModeDetector.h>
#include <NullTaskStatus.h>
#include <ThreadBudget.h>

#include <QColor>
#include <QFile>
#include <QImage>
#include <QLocale>
#include <QPainter>
#include <QSettings>
#include <QSize>
#include <QSizeF>
#include <QVariant>
#include <atomic>
#include <boost/test/unit_test.hpp>
#include <cmath>
#include <limits>
#include <map>
#include <thread>
#include <vector>

namespace Tests {
namespace {

/** Saves and restores all QSettings entries and ThreadBudget::maxThreads() around each test. */
class ScopedSettingsCleanup {
 public:
  ScopedSettingsCleanup() : m_savedMaxThreads(ThreadBudget::maxThreads()) {
    QSettings raw;
    const auto keys = raw.allKeys();
    for (const QString& key : keys) {
      m_saved.emplace(key, raw.value(key));
    }
  }

  ~ScopedSettingsCleanup() {
    QSettings raw;
    raw.clear();
    for (const auto& [key, value] : m_saved) {
      raw.setValue(key, value);
    }
    raw.sync();
    ThreadBudget::setMaxThreads(m_savedMaxThreads);
  }

  ScopedSettingsCleanup(const ScopedSettingsCleanup&) = delete;
  ScopedSettingsCleanup& operator=(const ScopedSettingsCleanup&) = delete;

 private:
  int m_savedMaxThreads;
  std::map<QString, QVariant> m_saved;
};

void drawColorTestBar(QImage& page, int top, int bottom, const QColor& color) {
  QPainter painter(&page);
  for (int y = top; y + 22 < bottom; y += 40) {
    for (int x = 120; x < page.width() - 140; x += 24) {
      painter.fillRect(x, y, 16, 20, color);
    }
  }
}

}  // namespace

BOOST_AUTO_TEST_SUITE(ApplicationSettingsTestSuite)

BOOST_AUTO_TEST_CASE(test_all_26_defaults_when_keys_missing) {
  const ScopedSettingsCleanup cleanup;
  {
    QSettings raw;
    raw.remove(QStringLiteral("settings"));
    raw.sync();
  }

  ApplicationSettings& s = ApplicationSettings::getInstance();
  BOOST_CHECK_EQUAL(s.get(ApplicationSettings::OpenGlEnabled), false);
  BOOST_CHECK_EQUAL(s.get(ApplicationSettings::ColorScheme).toStdString(), "dark");
  BOOST_CHECK(!s.getAccentColor().isValid());
  BOOST_CHECK_EQUAL(s.get(ApplicationSettings::AutoSaveProject), false);
  BOOST_CHECK_EQUAL(s.get(ApplicationSettings::HighlightDeviation), true);
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::DeskewDeviationCoef), 1.5, 1e-12);
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::DeskewDeviationThreshold), 1.0, 1e-12);
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::SelectContentDeviationCoef), 0.35, 1e-12);
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::SelectContentDeviationThreshold), 1.0, 1e-12);
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::MarginsDeviationCoef), 0.35, 1e-12);
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::MarginsDeviationThreshold), 1.0, 1e-12);
  BOOST_CHECK(s.get(ApplicationSettings::ThumbnailQuality) == QSize(200, 200));
  BOOST_CHECK(s.get(ApplicationSettings::MaxLogicalThumbnailSize) == QSizeF(250, 160));
  BOOST_CHECK_EQUAL(s.get(ApplicationSettings::SingleColumnThumbnailDisplay), false);
  BOOST_CHECK_EQUAL(s.get(ApplicationSettings::Language).toStdString(), QLocale::system().name().toStdString());
  BOOST_CHECK_EQUAL(s.get(ApplicationSettings::Units).toStdString(), "mm");
  BOOST_CHECK_EQUAL(s.get(ApplicationSettings::CurrentProfile).toStdString(), "Default");
  BOOST_CHECK_EQUAL(s.get(ApplicationSettings::CancelingSelectionQuestion), true);
  BOOST_CHECK_EQUAL(s.getDefaultZoneCreationMode(), 0);
  BOOST_CHECK_EQUAL(s.get(ApplicationSettings::OutputShowGuides), false);
  BOOST_CHECK_EQUAL(s.get(ApplicationSettings::PageLayoutShowMiddleRect), true);
  BOOST_CHECK_EQUAL(s.getDeskewHandleDistance(), 90);
  BOOST_CHECK_EQUAL(s.getProcessingThreads(), ThreadBudget::defaultThreads());
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::ColorDetectionMinColorShare), 0.03, 1e-12);
  BOOST_CHECK_EQUAL(s.get(ApplicationSettings::ColorDetectionUsePictureZones), false);
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::ColorDetectionMinPictureShare), 0.05, 1e-12);

  const ColorModeDetector::Options cdOpts = s.getColorDetectionOptions();
  BOOST_CHECK_CLOSE(cdOpts.minColorShare, 0.03, 1e-12);
  BOOST_CHECK_EQUAL(cdOpts.usePictureZones, false);
  BOOST_CHECK_CLOSE(cdOpts.minPictureShare, 0.05, 1e-12);
}

BOOST_AUTO_TEST_CASE(test_all_26_read_existing_ini_and_write_expected_keys) {
  const ScopedSettingsCleanup cleanup;

  // 1. Write non-default values via independent raw QSettings + unknown/neighboring keys.
  {
    QSettings raw;
    raw.clear();
    raw.setValue("settings/enable_opengl", true);
    raw.setValue("settings/color_scheme", QStringLiteral("light"));
    raw.setValue("settings/accent_color", QStringLiteral("#1188aa"));
    raw.setValue("settings/auto_save_project", true);
    raw.setValue("settings/highlight_deviation", false);
    raw.setValue("settings/deskew_deviation_coef", 2.25);
    raw.setValue("settings/deskew_deviation_threshold", 2.5);
    raw.setValue("settings/select_content_deviation_coef", 0.75);
    raw.setValue("settings/select_content_deviation_threshold", 3.5);
    raw.setValue("settings/margins_deviation_coef", 0.9);
    raw.setValue("settings/margins_deviation_threshold", 4.25);
    raw.setValue("settings/thumbnail_quality", QSize(320, 240));
    raw.setValue("settings/max_logical_thumb_size", QSizeF(312.5, 199.75));
    raw.setValue("settings/single_column_thumbnail_display", true);
    raw.setValue("settings/language", QStringLiteral("de"));
    raw.setValue("settings/units", QStringLiteral("cm"));
    raw.setValue("settings/current_profile", QStringLiteral("RefProfile"));
    raw.setValue("settings/selection_canceling_question", false);
    raw.setValue("settings/default_zone_creation_mode", 2);
    raw.setValue("settings/output_show_guides", true);
    raw.setValue("settings/page_layout_show_middle_rect", false);
    raw.setValue("settings/deskew_handle_distance", 45);
    raw.setValue("settings/batch_processing_threads", 1);
    raw.setValue("settings/color_detection_min_color_share", 0.22);
    raw.setValue("settings/color_detection_use_picture_zones", true);
    raw.setValue("settings/color_detection_min_picture_share", 0.35);
    raw.setValue("settings/unknown_neighbor_key", QStringLiteral("keep_me_in_settings"));
    raw.setValue("otherGroup/keep_key", 77);
    raw.sync();
  }

  ApplicationSettings& s = ApplicationSettings::getInstance();
  BOOST_CHECK_EQUAL(s.get(ApplicationSettings::OpenGlEnabled), true);
  BOOST_CHECK_EQUAL(s.get(ApplicationSettings::ColorScheme).toStdString(), "light");
  BOOST_CHECK(s.getAccentColor() == QColor(QStringLiteral("#1188aa")));
  BOOST_CHECK_EQUAL(s.get(ApplicationSettings::AutoSaveProject), true);
  BOOST_CHECK_EQUAL(s.get(ApplicationSettings::HighlightDeviation), false);
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::DeskewDeviationCoef), 2.25, 1e-12);
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::DeskewDeviationThreshold), 2.5, 1e-12);
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::SelectContentDeviationCoef), 0.75, 1e-12);
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::SelectContentDeviationThreshold), 3.5, 1e-12);
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::MarginsDeviationCoef), 0.9, 1e-12);
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::MarginsDeviationThreshold), 4.25, 1e-12);
  BOOST_CHECK(s.get(ApplicationSettings::ThumbnailQuality) == QSize(320, 240));
  BOOST_CHECK(s.get(ApplicationSettings::MaxLogicalThumbnailSize) == QSizeF(312.5, 199.75));
  BOOST_CHECK_EQUAL(s.get(ApplicationSettings::SingleColumnThumbnailDisplay), true);
  BOOST_CHECK_EQUAL(s.get(ApplicationSettings::Language).toStdString(), "de");
  BOOST_CHECK_EQUAL(s.get(ApplicationSettings::Units).toStdString(), "cm");
  BOOST_CHECK_EQUAL(s.get(ApplicationSettings::CurrentProfile).toStdString(), "RefProfile");
  BOOST_CHECK_EQUAL(s.get(ApplicationSettings::CancelingSelectionQuestion), false);
  BOOST_CHECK_EQUAL(s.getDefaultZoneCreationMode(), 2);
  BOOST_CHECK_EQUAL(s.get(ApplicationSettings::OutputShowGuides), true);
  BOOST_CHECK_EQUAL(s.get(ApplicationSettings::PageLayoutShowMiddleRect), false);
  BOOST_CHECK_EQUAL(s.getDeskewHandleDistance(), 45);
  BOOST_CHECK_EQUAL(s.getProcessingThreads(), 1);
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::ColorDetectionMinColorShare), 0.22, 1e-12);
  BOOST_CHECK_EQUAL(s.get(ApplicationSettings::ColorDetectionUsePictureZones), true);
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::ColorDetectionMinPictureShare), 0.35, 1e-12);

  // 2. Write distinct values via ApplicationSettings setters and verify raw INI keys & preserved keys.
  const int targetThreads = (ThreadBudget::availableThreads() >= 2) ? 2 : 1;
  s.set(ApplicationSettings::OpenGlEnabled, false);
  s.set(ApplicationSettings::ColorScheme, QStringLiteral("native"));
  s.setAccentColor(QColor(QStringLiteral("#44aa22")));
  s.set(ApplicationSettings::AutoSaveProject, false);
  s.set(ApplicationSettings::HighlightDeviation, true);
  s.set(ApplicationSettings::DeskewDeviationCoef, 3.1);
  s.set(ApplicationSettings::DeskewDeviationThreshold, 0.5);
  s.set(ApplicationSettings::SelectContentDeviationCoef, 1.1);
  s.set(ApplicationSettings::SelectContentDeviationThreshold, 0.25);
  s.set(ApplicationSettings::MarginsDeviationCoef, 1.4);
  s.set(ApplicationSettings::MarginsDeviationThreshold, 0.75);
  s.set(ApplicationSettings::ThumbnailQuality, QSize(400, 400));
  s.set(ApplicationSettings::MaxLogicalThumbnailSize, QSizeF(280.25, 179.5));
  s.set(ApplicationSettings::SingleColumnThumbnailDisplay, false);
  s.set(ApplicationSettings::Language, QStringLiteral("en"));
  s.set(ApplicationSettings::Units, QStringLiteral("px"));
  s.set(ApplicationSettings::CurrentProfile, QStringLiteral("SecondProfile"));
  s.set(ApplicationSettings::CancelingSelectionQuestion, true);
  s.setDefaultZoneCreationMode(1);
  s.set(ApplicationSettings::OutputShowGuides, false);
  s.set(ApplicationSettings::PageLayoutShowMiddleRect, true);
  s.setDeskewHandleDistance(65);
  s.setProcessingThreads(targetThreads);
  s.set(ApplicationSettings::ColorDetectionMinColorShare, 0.41);
  s.set(ApplicationSettings::ColorDetectionUsePictureZones, false);
  s.set(ApplicationSettings::ColorDetectionMinPictureShare, 0.52);

  QSettings checkRaw;
  checkRaw.sync();
  BOOST_CHECK_EQUAL(checkRaw.value("settings/enable_opengl").toBool(), false);
  BOOST_CHECK_EQUAL(checkRaw.value("settings/color_scheme").toString().toStdString(), "native");
  BOOST_CHECK_EQUAL(checkRaw.value("settings/accent_color").toString().toStdString(), "#44aa22");
  BOOST_CHECK_EQUAL(checkRaw.value("settings/auto_save_project").toBool(), false);
  BOOST_CHECK_EQUAL(checkRaw.value("settings/highlight_deviation").toBool(), true);
  BOOST_CHECK_CLOSE(checkRaw.value("settings/deskew_deviation_coef").toDouble(), 3.1, 1e-12);
  BOOST_CHECK_CLOSE(checkRaw.value("settings/deskew_deviation_threshold").toDouble(), 0.5, 1e-12);
  BOOST_CHECK_CLOSE(checkRaw.value("settings/select_content_deviation_coef").toDouble(), 1.1, 1e-12);
  BOOST_CHECK_CLOSE(checkRaw.value("settings/select_content_deviation_threshold").toDouble(), 0.25, 1e-12);
  BOOST_CHECK_CLOSE(checkRaw.value("settings/margins_deviation_coef").toDouble(), 1.4, 1e-12);
  BOOST_CHECK_CLOSE(checkRaw.value("settings/margins_deviation_threshold").toDouble(), 0.75, 1e-12);
  BOOST_CHECK(checkRaw.value("settings/thumbnail_quality").toSize() == QSize(400, 400));
  BOOST_CHECK(checkRaw.value("settings/max_logical_thumb_size").toSizeF() == QSizeF(280.25, 179.5));
  BOOST_CHECK_EQUAL(checkRaw.value("settings/single_column_thumbnail_display").toBool(), false);
  BOOST_CHECK_EQUAL(checkRaw.value("settings/language").toString().toStdString(), "en");
  BOOST_CHECK_EQUAL(checkRaw.value("settings/units").toString().toStdString(), "px");
  BOOST_CHECK_EQUAL(checkRaw.value("settings/current_profile").toString().toStdString(), "SecondProfile");
  BOOST_CHECK_EQUAL(checkRaw.value("settings/selection_canceling_question").toBool(), true);
  BOOST_CHECK_EQUAL(checkRaw.value("settings/default_zone_creation_mode").toInt(), 1);
  BOOST_CHECK_EQUAL(checkRaw.value("settings/output_show_guides").toBool(), false);
  BOOST_CHECK_EQUAL(checkRaw.value("settings/page_layout_show_middle_rect").toBool(), true);
  BOOST_CHECK_EQUAL(checkRaw.value("settings/deskew_handle_distance").toInt(), 65);
  BOOST_CHECK_EQUAL(checkRaw.value("settings/batch_processing_threads").toInt(), targetThreads);
  BOOST_CHECK_CLOSE(checkRaw.value("settings/color_detection_min_color_share").toDouble(), 0.41, 1e-12);
  BOOST_CHECK_EQUAL(checkRaw.value("settings/color_detection_use_picture_zones").toBool(), false);
  BOOST_CHECK_CLOSE(checkRaw.value("settings/color_detection_min_picture_share").toDouble(), 0.52, 1e-12);
  BOOST_CHECK_EQUAL(checkRaw.value("settings/unknown_neighbor_key").toString().toStdString(), "keep_me_in_settings");
  BOOST_CHECK_EQUAL(checkRaw.value("otherGroup/keep_key").toInt(), 77);

  QFile iniFile(checkRaw.fileName());
  BOOST_REQUIRE(iniFile.open(QIODevice::ReadOnly));
  const QByteArray iniContent = iniFile.readAll();
  BOOST_CHECK(iniContent.contains("batch_processing_threads="));
  BOOST_CHECK(iniContent.contains("unknown_neighbor_key=keep_me_in_settings"));
}

BOOST_AUTO_TEST_CASE(test_validation_and_edge_cases) {
  const ScopedSettingsCleanup cleanup;
  ApplicationSettings& s = ApplicationSettings::getInstance();

  const double qnan = std::numeric_limits<double>::quiet_NaN();
  const double pinf = std::numeric_limits<double>::infinity();
  const double ninf = -std::numeric_limits<double>::infinity();

  // Deviation coefs: read validates (finite && > 0), setter stores value unchanged.
  for (const double bad : {0.0, -1.5, qnan, pinf, ninf}) {
    s.set(ApplicationSettings::DeskewDeviationCoef, bad);
    BOOST_CHECK_CLOSE(s.get(ApplicationSettings::DeskewDeviationCoef), 1.5, 1e-12);
    s.set(ApplicationSettings::SelectContentDeviationCoef, bad);
    BOOST_CHECK_CLOSE(s.get(ApplicationSettings::SelectContentDeviationCoef), 0.35, 1e-12);
    s.set(ApplicationSettings::MarginsDeviationCoef, bad);
    BOOST_CHECK_CLOSE(s.get(ApplicationSettings::MarginsDeviationCoef), 0.35, 1e-12);
  }
  s.set(ApplicationSettings::DeskewDeviationCoef, -3.0);
  BOOST_CHECK_CLOSE(QSettings().value("settings/deskew_deviation_coef").toDouble(), -3.0, 1e-12);

  // Deviation thresholds: read validates (finite && >= 0), 0.0 is valid, setter stores unchanged.
  s.set(ApplicationSettings::DeskewDeviationThreshold, 0.0);
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::DeskewDeviationThreshold), 0.0, 1e-12);
  s.set(ApplicationSettings::SelectContentDeviationThreshold, 0.0);
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::SelectContentDeviationThreshold), 0.0, 1e-12);
  s.set(ApplicationSettings::MarginsDeviationThreshold, 0.0);
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::MarginsDeviationThreshold), 0.0, 1e-12);
  for (const double bad : {-0.1, -2.0, qnan, pinf, ninf}) {
    s.set(ApplicationSettings::DeskewDeviationThreshold, bad);
    BOOST_CHECK_CLOSE(s.get(ApplicationSettings::DeskewDeviationThreshold), 1.0, 1e-12);
    s.set(ApplicationSettings::SelectContentDeviationThreshold, bad);
    BOOST_CHECK_CLOSE(s.get(ApplicationSettings::SelectContentDeviationThreshold), 1.0, 1e-12);
    s.set(ApplicationSettings::MarginsDeviationThreshold, bad);
    BOOST_CHECK_CLOSE(s.get(ApplicationSettings::MarginsDeviationThreshold), 1.0, 1e-12);
  }
  {
    QSettings raw;
    raw.setValue("settings/deskew_deviation_coef", QStringLiteral("abc"));
    raw.setValue("settings/deskew_deviation_threshold", QStringLiteral("abc"));
    raw.sync();
  }
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::DeskewDeviationCoef), 1.5, 1e-12);
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::DeskewDeviationThreshold), 0.0,
                    1e-12);  // Preserves Qt QVariant::toDouble() == 0.0

  // Thumbnail quality & max logical size: both dimensions must be > 0; decimals preserved on QSizeF.
  for (const QSize& badSize : {QSize(), QSize(0, 100), QSize(100, 0), QSize(-10, 50)}) {
    s.set(ApplicationSettings::ThumbnailQuality, badSize);
    BOOST_CHECK(s.get(ApplicationSettings::ThumbnailQuality) == QSize(200, 200));
  }
  s.set(ApplicationSettings::ThumbnailQuality, QSize(256, 128));
  BOOST_CHECK(s.get(ApplicationSettings::ThumbnailQuality) == QSize(256, 128));

  for (const QSizeF& badSizeF : {QSizeF(), QSizeF(0.0, 100.0), QSizeF(100.0, -1.0), QSizeF(qnan, 100.0)}) {
    s.set(ApplicationSettings::MaxLogicalThumbnailSize, badSizeF);
    BOOST_CHECK(s.get(ApplicationSettings::MaxLogicalThumbnailSize) == QSizeF(250, 160));
  }
  s.set(ApplicationSettings::MaxLogicalThumbnailSize, QSizeF(312.5, 199.75));
  BOOST_CHECK(s.get(ApplicationSettings::MaxLogicalThumbnailSize) == QSizeF(312.5, 199.75));

  // Color detection shares: non-finite / non-numeric -> default; out-of-range -> clamped on both read and write.
  s.set(ApplicationSettings::ColorDetectionMinColorShare, -0.2);
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::ColorDetectionMinColorShare), 0.0, 1e-12);
  BOOST_CHECK_CLOSE(QSettings().value("settings/color_detection_min_color_share").toDouble(), 0.0, 1e-12);
  s.set(ApplicationSettings::ColorDetectionMinColorShare, 1.5);
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::ColorDetectionMinColorShare), 1.0, 1e-12);
  s.set(ApplicationSettings::ColorDetectionMinColorShare, qnan);
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::ColorDetectionMinColorShare), 0.03, 1e-12);

  s.set(ApplicationSettings::ColorDetectionMinPictureShare, 0.005);
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::ColorDetectionMinPictureShare), 0.01, 1e-12);
  s.set(ApplicationSettings::ColorDetectionMinPictureShare, 1.2);
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::ColorDetectionMinPictureShare), 0.95, 1e-12);
  s.set(ApplicationSettings::ColorDetectionMinPictureShare, pinf);
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::ColorDetectionMinPictureShare), 0.05, 1e-12);
  {
    QSettings raw;
    raw.setValue("settings/color_detection_min_color_share", QStringLiteral("abc"));
    raw.setValue("settings/color_detection_min_picture_share", -2.0);
    raw.sync();
  }
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::ColorDetectionMinColorShare), 0.03, 1e-12);
  BOOST_CHECK_CLOSE(s.get(ApplicationSettings::ColorDetectionMinPictureShare), 0.01, 1e-12);

  // Special case 1: accent_color
  s.setAccentColor(QColor());
  BOOST_CHECK(!s.getAccentColor().isValid());
  BOOST_CHECK(QSettings().value("settings/accent_color").toString().isEmpty());
  {
    QSettings raw;
    raw.setValue("settings/accent_color", QStringLiteral("not-a-color"));
    raw.sync();
  }
  BOOST_CHECK(!s.getAccentColor().isValid());

  // Special case 2: default_zone_creation_mode (0..2, invalid write ignored)
  s.setDefaultZoneCreationMode(2);
  BOOST_CHECK_EQUAL(s.getDefaultZoneCreationMode(), 2);
  s.setDefaultZoneCreationMode(-1);
  s.setDefaultZoneCreationMode(3);
  BOOST_CHECK_EQUAL(s.getDefaultZoneCreationMode(), 2);
  {
    QSettings raw;
    raw.setValue("settings/default_zone_creation_mode", 99);
    raw.sync();
  }
  BOOST_CHECK_EQUAL(s.getDefaultZoneCreationMode(), 0);

  // Special case 3: deskew_handle_distance (30..100, non-numeric -> default 90)
  s.setDeskewHandleDistance(5);
  BOOST_CHECK_EQUAL(s.getDeskewHandleDistance(), 30);
  s.setDeskewHandleDistance(200);
  BOOST_CHECK_EQUAL(s.getDeskewHandleDistance(), 100);
  {
    QSettings raw;
    raw.setValue("settings/deskew_handle_distance", QStringLiteral("abc"));
    raw.sync();
  }
  BOOST_CHECK_EQUAL(s.getDeskewHandleDistance(), 90);

  // Special case 4: batch_processing_threads (bounds + ThreadBudget update)
  s.setProcessingThreads(0);
  BOOST_CHECK_EQUAL(s.getProcessingThreads(), 1);
  BOOST_CHECK_EQUAL(ThreadBudget::maxThreads(), 1);
  s.setProcessingThreads(ThreadBudget::availableThreads() + 20);
  BOOST_CHECK_EQUAL(s.getProcessingThreads(), ThreadBudget::availableThreads());
  BOOST_CHECK_EQUAL(ThreadBudget::maxThreads(), ThreadBudget::availableThreads());
  {
    QSettings raw;
    raw.setValue("settings/batch_processing_threads", QStringLiteral("abc"));
    raw.sync();
  }
  BOOST_CHECK_EQUAL(s.getProcessingThreads(), ThreadBudget::defaultThreads());
}

BOOST_AUTO_TEST_CASE(test_color_detection_options_from_settings_affect_detector) {
  const ScopedSettingsCleanup cleanup;
  QImage page(1240, 1750, QImage::Format_RGB32);
  page.fill(QColor(250, 250, 248));
  const int dpm = qRound(300.0 / 0.0254);
  page.setDotsPerMeterX(dpm);
  page.setDotsPerMeterY(dpm);
  drawColorTestBar(page, 120, 480, QColor(190, 30, 30));
  drawColorTestBar(page, 520, 1620, QColor(20, 20, 20));

  ApplicationSettings& s = ApplicationSettings::getInstance();
  s.set(ApplicationSettings::ColorDetectionMinColorShare, 0.03);
  s.set(ApplicationSettings::ColorDetectionUsePictureZones, false);
  s.set(ApplicationSettings::ColorDetectionMinPictureShare, 0.05);
  BOOST_CHECK(ColorModeDetector::detect(page, s.getColorDetectionOptions(), NullTaskStatus())
              == ColorModeDetector::Mode::Color);

  s.set(ApplicationSettings::ColorDetectionMinColorShare, 0.40);
  s.set(ApplicationSettings::ColorDetectionUsePictureZones, true);
  s.set(ApplicationSettings::ColorDetectionMinPictureShare, 0.50);
  const ColorModeDetector::Options modified = s.getColorDetectionOptions();
  BOOST_CHECK_CLOSE(modified.minColorShare, 0.40, 1e-12);
  BOOST_CHECK_EQUAL(modified.usePictureZones, true);
  BOOST_CHECK_CLOSE(modified.minPictureShare, 0.50, 1e-12);
  BOOST_CHECK(ColorModeDetector::detect(page, modified, NullTaskStatus()) != ColorModeDetector::Mode::Color);
}

BOOST_AUTO_TEST_CASE(test_concurrent_background_thread_access) {
  const ScopedSettingsCleanup cleanup;
  ApplicationSettings& s = ApplicationSettings::getInstance();
  s.set(ApplicationSettings::DeskewDeviationCoef, 1.75);
  s.set(ApplicationSettings::DeskewDeviationThreshold, 2.0);
  s.set(ApplicationSettings::HighlightDeviation, true);

  std::atomic<bool> failed{false};
  std::vector<std::thread> threads;
  for (int t = 0; t < 4; ++t) {
    threads.emplace_back([&s, &failed, t]() {
      for (int i = 0; i < 300; ++i) {
        if (t % 2 == 0) {
          s.set(ApplicationSettings::DeskewDeviationCoef, 1.5 + (i % 5) * 0.25);
          s.set(ApplicationSettings::HighlightDeviation, (i % 2) == 0);
        }
        const double coef = s.get(ApplicationSettings::DeskewDeviationCoef);
        const double thresh = s.get(ApplicationSettings::DeskewDeviationThreshold);
        if (!std::isfinite(coef) || (coef <= 0.0) || !std::isfinite(thresh) || (thresh < 0.0)) {
          failed.store(true);
        }
        (void) s.get(ApplicationSettings::HighlightDeviation);
      }
    });
  }
  for (auto& th : threads) {
    th.join();
  }
  BOOST_CHECK(!failed.load());
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace Tests
