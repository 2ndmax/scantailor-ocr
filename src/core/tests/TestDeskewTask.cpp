// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <BinaryImage.h>
#include <Dpm.h>
#include <FilterData.h>
#include <ImageSettings.h>
#include <ImageTransformation.h>
#include <NullTaskStatus.h>
#include <PageId.h>
#include <SkewFinder.h>
#include <TaskStatus.h>
#include <filters/deskew/Dependencies.h>
#include <filters/deskew/Params.h>
#include <filters/deskew/Settings.h>
#include <filters/deskew/Task.h>
#include <filters/deskew/TaskResult.h>

#include <QImage>
#include <QPainter>
#include <QPolygonF>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <array>
#include <boost/test/unit_test.hpp>
#include <functional>
#include <memory>

namespace Tests {
using namespace deskew;

namespace {
const PageId PAGE(ImageId(QStringLiteral("page.png")));

// Lines of dark bars on white, like text.
QImage textPage(const int dotsPerMeterX, const int dotsPerMeterY) {
  QImage image(600, 800, QImage::Format_RGB32);
  image.fill(Qt::white);
  QPainter painter(&image);
  for (int y = 60; y < 740; y += 30) {
    for (int x = 60; x < 540; x += 26) {
      painter.fillRect(x, y, 18, 14, Qt::black);
    }
  }
  painter.end();
  image.setDotsPerMeterX(dotsPerMeterX);
  image.setDotsPerMeterY(dotsPerMeterY);
  return image;
}

const int DPM_300 = Dpm(Dpi(300, 300)).horizontal();

// Runs the deskew task of PAGE on the image as if it came from "Split Pages".
std::unique_ptr<Params> runTask(const std::shared_ptr<Settings>& settings,
                                const FilterData& data,
                                const bool autoObliqueByDefault,
                                const SkewDetection detection = DETECT_CONTENT) {
  FilterData mutableData(data);
  const Options opts{false, autoObliqueByDefault, detection};
  process(NullTaskStatus(), mutableData, PAGE, settings, std::make_shared<ImageSettings>(), opts, nullptr,
          StepMode::BATCH_END, false);
  return settings->getPageParams(PAGE);
}

// Parameters measured under other dependencies, so that the task measures the page again.
Params outdatedParams(const AutoManualMode obliqueMode) {
  QPolygonF otherOutline;
  otherOutline << QPointF(0, 0) << QPointF(10, 0) << QPointF(10, 10) << QPointF(0, 10);
  return Params(0.0, 1.5, Dependencies(otherOutline, OrthogonalRotation()), MODE_AUTO, obliqueMode);
}
}  // namespace

BOOST_AUTO_TEST_SUITE(DeskewTaskTestSuite)

BOOST_AUTO_TEST_CASE(page_keeps_its_auto_oblique_when_measured_again) {
  // The start value of the project is "manual" (as after clicking Manual on another page before):
  // a page that has automatic oblique keeps it.
  auto settings = std::make_shared<Settings>();
  settings->setPageParams(PAGE, outdatedParams(MODE_AUTO));
  const std::unique_ptr<Params> params(runTask(settings, FilterData(textPage(DPM_300, DPM_300)), false));
  BOOST_REQUIRE(params);
  BOOST_CHECK(params->obliqueMode() == MODE_AUTO);
}

BOOST_AUTO_TEST_CASE(page_keeps_its_manual_oblique_when_measured_again) {
  auto settings = std::make_shared<Settings>();
  settings->setPageParams(PAGE, outdatedParams(MODE_MANUAL));
  const std::unique_ptr<Params> params(runTask(settings, FilterData(textPage(DPM_300, DPM_300)), true));
  BOOST_REQUIRE(params);
  BOOST_CHECK(params->obliqueMode() == MODE_MANUAL);
  BOOST_CHECK_CLOSE(params->obliqueAngle(), 1.5, 1e-9);
}

BOOST_AUTO_TEST_CASE(empty_image_area_still_stores_params) {
  // A crop area outside the image leaves nothing to measure; the page still needs a fixed state.
  auto settings = std::make_shared<Settings>();
  const FilterData original(textPage(DPM_300, DPM_300));
  ImageTransformation xform(original.xform());
  xform.setPreCropArea(QPolygonF(QRectF(2000, 2000, 100, 100)));
  const std::unique_ptr<Params> params(runTask(settings, FilterData(original, xform), true));
  BOOST_REQUIRE(params);
  BOOST_CHECK_EQUAL(params->deskewAngle(), 0.0);
  BOOST_CHECK_EQUAL(params->obliqueAngle(), 0.0);
}

BOOST_AUTO_TEST_CASE(empty_image_area_preserves_manual_deskew_angle) {
  auto settings = std::make_shared<Settings>();
  QPolygonF otherOutline;
  otherOutline << QPointF(0, 0) << QPointF(10, 0) << QPointF(10, 10) << QPointF(0, 10);
  settings->setPageParams(PAGE,
                          Params(3.5, 0.0, Dependencies(otherOutline, OrthogonalRotation()), MODE_MANUAL, MODE_AUTO));

  const FilterData original(textPage(DPM_300, DPM_300));
  ImageTransformation xform(original.xform());
  xform.setPreCropArea(QPolygonF(QRectF(2000, 2000, 100, 100)));
  const std::unique_ptr<Params> params(runTask(settings, FilterData(original, xform), true));
  BOOST_REQUIRE(params);
  BOOST_CHECK(params->mode() == MODE_MANUAL);
  BOOST_CHECK_CLOSE(params->deskewAngle(), 3.5, 1e-9);
  BOOST_CHECK(params->obliqueMode() == MODE_AUTO);
}

BOOST_AUTO_TEST_CASE(detect_top_edge_measures_slanted_top_border) {
  QImage page(600, 800, QImage::Format_RGB32);
  page.fill(Qt::white);
  QPainter painter(&page);
  QPolygonF topBorder;
  // Leave narrow white margins at x = 0..3, x = 596..599, and a 4 px notch at (296, 0, 4, 4) so
  // Task::cleanup's openBrick(200, 14, BLACK) doesn't match y = 0 against the black surroundings.
  topBorder << QPointF(4, 0) << QPointF(596, 0) << QPointF(596, 24) << QPointF(4, 4);
  painter.setPen(Qt::NoPen);
  painter.setBrush(Qt::black);
  painter.drawPolygon(topBorder);
  painter.fillRect(QRect(296, 0, 4, 4), Qt::white);
  painter.end();
  page.setDotsPerMeterX(DPM_300);
  page.setDotsPerMeterY(DPM_300);

  auto settings = std::make_shared<Settings>();
  const std::unique_ptr<Params> params(runTask(settings, FilterData(page), false, DETECT_TOP_EDGE));
  BOOST_REQUIRE(params);
  BOOST_CHECK(params->detection() == DETECT_TOP_EDGE);
  BOOST_CHECK(params->mode() == MODE_AUTO);
  // Top edge drops 20 px across 592 px (atan(20 / 592) ~ 1.93 deg).
  BOOST_CHECK_CLOSE(params->deskewAngle(), std::atan(20.0 / 592.0) * (180.0 / 3.14159265358979323846), 10.0);
}

BOOST_AUTO_TEST_CASE(valid_image_area_preserves_manual_deskew_when_measured_again) {
  auto settings = std::make_shared<Settings>();
  QPolygonF otherOutline;
  otherOutline << QPointF(0, 0) << QPointF(10, 0) << QPointF(10, 10) << QPointF(0, 10);
  settings->setPageParams(PAGE,
                          Params(2.75, 0.0, Dependencies(otherOutline, OrthogonalRotation()), MODE_MANUAL, MODE_AUTO));

  const std::unique_ptr<Params> params(runTask(settings, FilterData(textPage(DPM_300, DPM_300)), true));
  BOOST_REQUIRE(params);
  BOOST_CHECK(params->mode() == MODE_MANUAL);
  BOOST_CHECK_CLOSE(params->deskewAngle(), 2.75, 1e-9);
  BOOST_CHECK(params->obliqueMode() == MODE_AUTO);
}

BOOST_AUTO_TEST_CASE(rotated_measurement_uses_effective_resolution_and_preserves_debug_images) {
  const QTemporaryDir tempDir;
  BOOST_REQUIRE(tempDir.isValid());
  constexpr std::array tempVariables{"TMP", "TEMP", "TMPDIR"};
  const std::array previousValues{qgetenv("TMP"), qgetenv("TEMP"), qgetenv("TMPDIR")};
  const auto restoreTemp = qScopeGuard([&] {
    for (size_t i = 0; i < tempVariables.size(); ++i) {
      if (previousValues[i].isNull()) {
        qunsetenv(tempVariables[i]);
      } else {
        qputenv(tempVariables[i], previousValues[i]);
      }
    }
  });
  for (const char* name : tempVariables) {
    qputenv(name, tempDir.path().toLocal8Bit());
  }

  QImage upright(600, 800, QImage::Format_RGB32);
  upright.fill(Qt::white);
  QPainter painter(&upright);
  painter.fillRect(40, 15, 520, 32, Qt::black);
  painter.setCompositionMode(QPainter::CompositionMode_Darken);
  painter.shear(0.045, 0.035);
  painter.drawImage(0, 0, textPage(DPM_300, DPM_300));
  painter.end();
  const imageproc::BinaryImage expectedRotated(upright);

  const Dpi nonSquare(300, 225);
  struct ResolutionCase {
    Dpi imageDpi;
    Dpi transformDpi;
    Dpi expectedRotatedDpi;
  };
  const std::array cases{ResolutionCase{nonSquare, Dpi(200, 200), Dpi(225, 300)},
                         ResolutionCase{Dpi(), nonSquare, Dpi(225, 300)}, ResolutionCase{Dpi(), Dpi(), Dpi(300, 300)}};
  for (const auto& [imageDpi, transformDpi, expectedRotatedDpi] : cases) {
    BOOST_TEST_CONTEXT("Image DPI " << imageDpi.horizontal() << ", transform DPI " << transformDpi.horizontal()) {
      QImage source = upright.transformed(QTransform().rotate(-90));
      const Dpm imageDpm(imageDpi);
      // Positive values below one DPI avoid Qt's default resolution for unset image metadata.
      source.setDotsPerMeterX(imageDpi.isNull() ? 1 : imageDpm.horizontal());
      source.setDotsPerMeterY(imageDpi.isNull() ? 1 : imageDpm.vertical());
      ImageTransformation originalXform(source.rect(), transformDpi);
      originalXform.setPreRotation(OrthogonalRotation(90));
      FilterData data(FilterData(source), originalXform);

      const NullTaskStatus status;
      const auto settings = std::make_shared<Settings>();
      const auto result = std::dynamic_pointer_cast<TaskResult>(
          process(status, data, PAGE, settings, std::make_shared<ImageSettings>(), Options{false, true}, nullptr,
                  StepMode::INTERACTIVE_END, true));
      BOOST_REQUIRE(result);
      BOOST_REQUIRE(result->dbg());

      imageproc::BinaryImage cleaned(expectedRotated);
      cleanup(status, cleaned, expectedRotatedDpi);
      BOOST_CHECK(cleaned != expectedRotated);
      const Dpm rotatedDpm(expectedRotatedDpi);
      const double ratio = double(rotatedDpm.horizontal()) / rotatedDpm.vertical();
      imageproc::SkewFinder skewFinder;
      skewFinder.setResolutionRatio(ratio);
      const double deskew = findDeskewAngle(skewFinder, cleaned, DETECT_CONTENT).value_or(0);
      const double oblique = findObliqueAngle(status, cleaned, deskew, ratio).value_or(0);
      BOOST_CHECK_NE(deskew, 0.0);
      BOOST_CHECK_NE(oblique, 0.0);
      BOOST_CHECK_EQUAL(result->params().deskewAngle(), deskew);
      BOOST_CHECK_EQUAL(result->params().obliqueAngle(), oblique);
      originalXform.setDeskew(deskew, oblique);
      BOOST_CHECK(result->xform().transform() == originalXform.transform());
      BOOST_CHECK(result->image() == source);

      QString label;
      const AutoRemovingFile rotatedFile = result->dbg()->retrieveNext(&label);
      BOOST_CHECK(label == QStringLiteral("bw_rotated"));
      BOOST_CHECK(imageproc::BinaryImage(QImage(rotatedFile.get())) == expectedRotated);
      const AutoRemovingFile cleanedFile = result->dbg()->retrieveNext(&label);
      BOOST_CHECK(label == QStringLiteral("after_cleanup"));
      BOOST_CHECK(imageproc::BinaryImage(QImage(cleanedFile.get())) == cleaned);
      BOOST_CHECK(result->dbg()->empty());
    }
  }
}

BOOST_AUTO_TEST_CASE(cancelled_measurement_preserves_pending_auto_oblique) {
  struct CancelOnNthCheck : TaskStatus {
    explicit CancelOnNthCheck(const int cancelAt) : m_cancelAt(cancelAt) {}
    void cancel() override {}
    bool isCancelled() const override { return m_checks >= m_cancelAt; }
    void throwIfCancelled() const override {
      if (++m_checks >= m_cancelAt) {
        throw CancelToken::Cancelled();
      }
    }
    int m_cancelAt;
    mutable int m_checks = 0;
  };

  auto settings = std::make_shared<Settings>();
  settings->setPageParams(PAGE, outdatedParams(MODE_MANUAL));
  settings->setPendingAutoOblique(PAGE, true);

  FilterData data(textPage(DPM_300, DPM_300));
  const Options opts{false, false, DETECT_CONTENT};
  const CancelOnNthCheck cancelledAtEntry(1);
  const auto imageSettings = std::make_shared<ImageSettings>();
  BOOST_CHECK_THROW(
      process(cancelledAtEntry, data, PAGE, settings, imageSettings, opts, nullptr, StepMode::BATCH_END, false),
      CancelToken::Cancelled);
  BOOST_CHECK(!imageSettings->getPageParams(PAGE));
  BOOST_REQUIRE(settings->pendingAutoOblique(PAGE));

  // Call 1: entry of deskew::process(); call 2: after clipping; call 3: inside cleanup().
  const CancelOnNthCheck status(3);
  BOOST_CHECK_THROW(process(status, data, PAGE, settings, std::make_shared<ImageSettings>(), opts, nullptr,
                            StepMode::BATCH_END, false),
                    CancelToken::Cancelled);
  BOOST_CHECK(settings->takePendingAutoOblique(PAGE) == std::optional<bool>(true));

  // Successful measurement consumes the pending request.
  settings->setPendingAutoOblique(PAGE, true);
  const std::unique_ptr<Params> measured(runTask(settings, FilterData(textPage(DPM_300, DPM_300)), false));
  BOOST_REQUIRE(measured);
  BOOST_CHECK(measured->obliqueMode() == MODE_AUTO);
  BOOST_CHECK(!settings->pendingAutoOblique(PAGE).has_value());

  // Consuming an obsolete generation must not drop a newer pending edit.
  settings->setPendingAutoOblique(PAGE, true);
  const auto firstPending = settings->pendingAutoOblique(PAGE);
  BOOST_REQUIRE(firstPending.has_value());
  settings->setPendingAutoOblique(PAGE, false);
  settings->consumePendingAutoOblique(PAGE, firstPending->generation);
  const auto newerPending = settings->pendingAutoOblique(PAGE);
  BOOST_REQUIRE(newerPending.has_value());
  BOOST_CHECK(!newerPending->enabled);
}

BOOST_AUTO_TEST_CASE(concurrent_edit_during_measurement_is_not_overwritten) {
  struct MutateOnNthCheck : TaskStatus {
    MutateOnNthCheck(const int mutateAt, std::function<void()> mutate)
        : m_mutateAt(mutateAt), m_mutate(std::move(mutate)) {}
    void cancel() override {}
    bool isCancelled() const override { return false; }
    void throwIfCancelled() const override {
      if (++m_checks == m_mutateAt) {
        m_mutated = true;
        m_mutate();
      }
    }
    int m_mutateAt;
    std::function<void()> m_mutate;
    mutable int m_checks = 0;
    mutable bool m_mutated = false;
  };

  // Call 1: entry of process(); call 2: before cleanup(); calls 3-6: inside cleanup(); call 7: before SkewFinder.
  constexpr int kBeforeSkewFinder = 7;

  // 1. Newer manual oblique edit + newer pending auto-oblique request during measurement.
  {
    auto settings = std::make_shared<Settings>();
    settings->setPageParams(PAGE, outdatedParams(MODE_MANUAL));
    settings->setPendingAutoOblique(PAGE, true);
    const Dependencies emptyDeps;
    const Params newerManual(0.0, 3.25, emptyDeps, MODE_AUTO, MODE_MANUAL, DETECT_CONTENT);

    const MutateOnNthCheck status(kBeforeSkewFinder, [&] {
      settings->setPageParams(PAGE, newerManual);
      settings->setPendingAutoOblique(PAGE, false);
    });
    FilterData data(textPage(DPM_300, DPM_300));
    const Options opts{false, false, DETECT_CONTENT};
    const FilterResultPtr result = process(status, data, PAGE, settings, std::make_shared<ImageSettings>(), opts,
                                           nullptr, StepMode::INTERACTIVE_END, false);
    BOOST_REQUIRE(status.m_mutated);
    BOOST_CHECK(!result);

    const std::unique_ptr<Params> stored = settings->getPageParams(PAGE);
    BOOST_REQUIRE(stored);
    BOOST_CHECK(stored->obliqueMode() == MODE_MANUAL);
    BOOST_CHECK_CLOSE(stored->obliqueAngle(), 3.25, 1e-9);
    BOOST_CHECK(stored->needsRemeasure(Dependencies(data.xform().preCropArea(), data.xform().preRotation())));

    const auto pending = settings->pendingAutoOblique(PAGE);
    BOOST_REQUIRE(pending.has_value());
    BOOST_CHECK(!pending->enabled);
  }

  // 2. Concurrent detection method change clears dependencies during measurement.
  {
    auto settings = std::make_shared<Settings>();
    settings->setPageParams(PAGE, outdatedParams(MODE_AUTO));
    const Params newerDetection(0.0, 0.0, Dependencies(), MODE_AUTO, MODE_AUTO, DETECT_TOP_EDGE);

    const MutateOnNthCheck status(kBeforeSkewFinder, [&] { settings->setPageParams(PAGE, newerDetection); });
    FilterData data(textPage(DPM_300, DPM_300));
    const Options opts{false, true, DETECT_CONTENT};
    const FilterResultPtr result = process(status, data, PAGE, settings, std::make_shared<ImageSettings>(), opts,
                                           nullptr, StepMode::INTERACTIVE_END, false);
    BOOST_REQUIRE(status.m_mutated);
    BOOST_CHECK(!result);

    const std::unique_ptr<Params> stored = settings->getPageParams(PAGE);
    BOOST_REQUIRE(stored);
    BOOST_CHECK(stored->detection() == DETECT_TOP_EDGE);
    BOOST_CHECK(stored->needsRemeasure(Dependencies(data.xform().preCropArea(), data.xform().preRotation())));
  }

  // 3. New pending request arriving when none was initially pending.
  {
    auto settings = std::make_shared<Settings>();
    settings->setPageParams(PAGE, outdatedParams(MODE_AUTO));
    const MutateOnNthCheck status(kBeforeSkewFinder, [&] { settings->setPendingAutoOblique(PAGE, false); });
    FilterData data(textPage(DPM_300, DPM_300));
    const Options opts{false, true, DETECT_CONTENT};
    const FilterResultPtr result = process(status, data, PAGE, settings, std::make_shared<ImageSettings>(), opts,
                                           nullptr, StepMode::INTERACTIVE_END, false);
    BOOST_REQUIRE(status.m_mutated);
    BOOST_CHECK(!result);

    const std::unique_ptr<Params> stored = settings->getPageParams(PAGE);
    BOOST_REQUIRE(stored);
    BOOST_CHECK(stored->needsRemeasure(Dependencies(data.xform().preCropArea(), data.xform().preRotation())));
    const auto pending = settings->pendingAutoOblique(PAGE);
    BOOST_REQUIRE(pending.has_value());
    BOOST_CHECK(!pending->enabled);
  }

  // 4. Pending request explicitly cleared during measurement.
  {
    auto settings = std::make_shared<Settings>();
    settings->setPageParams(PAGE, outdatedParams(MODE_MANUAL));
    settings->setPendingAutoOblique(PAGE, true);
    const MutateOnNthCheck status(
        kBeforeSkewFinder, [&] { BOOST_CHECK(settings->takePendingAutoOblique(PAGE) == std::optional<bool>(true)); });
    FilterData data(textPage(DPM_300, DPM_300));
    const Options opts{false, false, DETECT_CONTENT};
    const FilterResultPtr result = process(status, data, PAGE, settings, std::make_shared<ImageSettings>(), opts,
                                           nullptr, StepMode::INTERACTIVE_END, false);
    BOOST_REQUIRE(status.m_mutated);
    BOOST_CHECK(!result);

    const std::unique_ptr<Params> stored = settings->getPageParams(PAGE);
    BOOST_REQUIRE(stored);
    BOOST_CHECK(stored->obliqueMode() == MODE_MANUAL);
    BOOST_CHECK(stored->needsRemeasure(Dependencies(data.xform().preCropArea(), data.xform().preRotation())));
    BOOST_CHECK(!settings->pendingAutoOblique(PAGE).has_value());
  }

  // 5. Manual settings replacing automatic settings during measurement.
  {
    auto settings = std::make_shared<Settings>();
    settings->setPageParams(PAGE, outdatedParams(MODE_AUTO));
    const Params manualOverride(4.0, -2.0, Dependencies(), MODE_MANUAL, MODE_MANUAL, DETECT_CONTENT);
    const MutateOnNthCheck status(kBeforeSkewFinder, [&] { settings->setPageParams(PAGE, manualOverride); });
    FilterData data(textPage(DPM_300, DPM_300));
    const Options opts{false, true, DETECT_CONTENT};
    const FilterResultPtr result = process(status, data, PAGE, settings, std::make_shared<ImageSettings>(), opts,
                                           nullptr, StepMode::INTERACTIVE_END, false);
    BOOST_REQUIRE(status.m_mutated);
    BOOST_CHECK(!result);

    const std::unique_ptr<Params> stored = settings->getPageParams(PAGE);
    BOOST_REQUIRE(stored);
    BOOST_CHECK(stored->mode() == MODE_MANUAL);
    BOOST_CHECK_CLOSE(stored->deskewAngle(), 4.0, 1e-9);
    BOOST_CHECK(stored->obliqueMode() == MODE_MANUAL);
    BOOST_CHECK_CLOSE(stored->obliqueAngle(), -2.0, 1e-9);
  }

  // 6. Follow-up run after a rejected stale commit remeasures with the newer settings and consumes the newer pending
  // request.
  {
    auto settings = std::make_shared<Settings>();
    settings->setPageParams(PAGE, outdatedParams(MODE_MANUAL));
    settings->setPendingAutoOblique(PAGE, true);
    const Params newerDetection(0.0, 0.0, Dependencies(), MODE_AUTO, MODE_AUTO, DETECT_TOP_EDGE);
    const MutateOnNthCheck status(kBeforeSkewFinder, [&] {
      settings->setPageParams(PAGE, newerDetection);
      settings->setPendingAutoOblique(PAGE, false);
    });
    FilterData data(textPage(DPM_300, DPM_300));
    const Options opts{false, true, DETECT_CONTENT};
    BOOST_CHECK(!process(status, data, PAGE, settings, std::make_shared<ImageSettings>(), opts, nullptr,
                         StepMode::INTERACTIVE_END, false));
    BOOST_REQUIRE(status.m_mutated);

    FilterData retryData(textPage(DPM_300, DPM_300));
    const FilterResultPtr retryResult
        = process(NullTaskStatus(), retryData, PAGE, settings, std::make_shared<ImageSettings>(), opts, nullptr,
                  StepMode::BATCH_END, false);
    BOOST_CHECK(retryResult);
    const std::unique_ptr<Params> stored = settings->getPageParams(PAGE);
    BOOST_REQUIRE(stored);
    BOOST_CHECK(stored->detection() == DETECT_TOP_EDGE);
    BOOST_CHECK(stored->obliqueMode() == MODE_MANUAL);
    BOOST_CHECK(
        !stored->needsRemeasure(Dependencies(retryData.xform().preCropArea(), retryData.xform().preRotation())));
    BOOST_CHECK(!settings->pendingAutoOblique(PAGE).has_value());
  }

  // 7. Non-measuring run preserves a pending request that arrived beforehand and leaves concurrent edits intact.
  {
    FilterData data(textPage(DPM_300, DPM_300));
    const Dependencies deps(data.xform().preCropArea(), data.xform().preRotation());
    auto settings = std::make_shared<Settings>();
    settings->setPageParams(PAGE, Params(0.5, 0.25, deps, MODE_AUTO, MODE_AUTO, DETECT_CONTENT));
    settings->setPendingAutoOblique(PAGE, true);
    const Options opts{false, true, DETECT_CONTENT};
    BOOST_CHECK(process(NullTaskStatus(), data, PAGE, settings, std::make_shared<ImageSettings>(), opts, nullptr,
                        StepMode::BATCH_END, false));
    const auto pending = settings->pendingAutoOblique(PAGE);
    BOOST_REQUIRE(pending.has_value());
    BOOST_CHECK(pending->enabled);
  }

  // 8. Concurrent edit to another page does not reject this page's commit.
  {
    const PageId otherPage(ImageId(QStringLiteral("other.png")));
    auto settings = std::make_shared<Settings>();
    settings->setPageParams(PAGE, outdatedParams(MODE_MANUAL));
    settings->setPendingAutoOblique(PAGE, true);
    const Params otherManual(2.0, -1.0, Dependencies(), MODE_MANUAL, MODE_MANUAL, DETECT_TOP_EDGE);

    const MutateOnNthCheck status(kBeforeSkewFinder, [&] { settings->setPageParams(otherPage, otherManual); });
    FilterData data(textPage(DPM_300, DPM_300));
    const Options opts{false, false, DETECT_CONTENT};
    const FilterResultPtr result = process(status, data, PAGE, settings, std::make_shared<ImageSettings>(), opts,
                                           nullptr, StepMode::INTERACTIVE_END, false);
    BOOST_REQUIRE(status.m_mutated);
    BOOST_CHECK(result != nullptr);
    BOOST_CHECK(!settings->pendingAutoOblique(PAGE).has_value());

    const std::unique_ptr<Params> pageParams = settings->getPageParams(PAGE);
    BOOST_REQUIRE(pageParams);
    BOOST_CHECK(pageParams->obliqueMode() == MODE_AUTO);

    const std::unique_ptr<Params> otherParams = settings->getPageParams(otherPage);
    BOOST_REQUIRE(otherParams);
    BOOST_CHECK(otherParams->detection() == DETECT_TOP_EDGE);
    BOOST_CHECK_CLOSE(otherParams->deskewAngle(), 2.0, 1e-9);
    BOOST_CHECK_CLOSE(otherParams->obliqueAngle(), -1.0, 1e-9);
  }

  // 9. StepMode::CONTINUE refreshes data.xform() with latest stored angles when commit is rejected.
  {
    auto settings = std::make_shared<Settings>();
    settings->setPageParams(PAGE, outdatedParams(MODE_AUTO));
    const Params newerManual(3.0, -1.5, Dependencies(), MODE_MANUAL, MODE_MANUAL, DETECT_CONTENT);

    const MutateOnNthCheck status(kBeforeSkewFinder, [&] { settings->setPageParams(PAGE, newerManual); });
    FilterData data(textPage(DPM_300, DPM_300));
    const Options opts{false, true, DETECT_CONTENT};
    const FilterResultPtr result = process(status, data, PAGE, settings, std::make_shared<ImageSettings>(), opts,
                                           nullptr, StepMode::CONTINUE, false);
    BOOST_REQUIRE(status.m_mutated);
    BOOST_CHECK(!result);
    BOOST_CHECK_CLOSE(data.xform().postRotation(), 3.0, 1e-9);
    BOOST_CHECK_CLOSE(data.xform().postOblique(), -1.5, 1e-9);
  }

  // 10. A rejected batch commit returns no result and leaves the input transformation alone.
  {
    auto settings = std::make_shared<Settings>();
    settings->setPageParams(PAGE, outdatedParams(MODE_AUTO));
    const Params newerManual(3.0, -1.5, Dependencies(), MODE_MANUAL, MODE_MANUAL);
    const MutateOnNthCheck status(kBeforeSkewFinder, [&] { settings->setPageParams(PAGE, newerManual); });
    FilterData data(textPage(DPM_300, DPM_300));
    const QTransform original = data.xform().transform();
    const Options opts{false, true, DETECT_CONTENT};
    BOOST_CHECK(!process(status, data, PAGE, settings, std::make_shared<ImageSettings>(), opts, nullptr,
                         StepMode::BATCH_END, false));
    BOOST_REQUIRE(status.m_mutated);
    BOOST_CHECK(data.xform().transform() == original);
    const auto stored = settings->getPageParams(PAGE);
    BOOST_REQUIRE(stored);
    BOOST_CHECK_EQUAL(stored->deskewAngle(), newerManual.deskewAngle());
    BOOST_CHECK_EQUAL(stored->obliqueAngle(), newerManual.obliqueAngle());
  }
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace Tests
