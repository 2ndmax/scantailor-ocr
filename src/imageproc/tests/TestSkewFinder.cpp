// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <BinaryImage.h>
#include <SkewFinder.h>

#include <QColor>
#include <QImage>
#include <QPainter>
#include <QTransform>
#include <boost/test/unit_test.hpp>
#include <cmath>
#include <random>
#include <stdexcept>

namespace imageproc {
namespace tests {
BOOST_AUTO_TEST_SUITE(SkewFinderTestSuite)

BOOST_AUTO_TEST_CASE(test_positive_detection) {
  QImage image(1000, 800, QImage::Format_ARGB32_Premultiplied);
  image.fill(0xffffffff);
  {
    // Draw parallel strokes in "skewed page" space (no QTextDocument / fonts).
    // Headless RPM/mock chroots often have no fonts; QPainter::drawText() can abort there.
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.setPen(QPen(QColor(0, 0, 0), 2));
    QTransform xform1;
    xform1.translate(-0.5 * image.width(), -0.5 * image.height());
    QTransform xform2;
    xform2.rotate(4.5);
    QTransform xform3;
    xform3.translate(0.5 * image.width(), 0.5 * image.height());
    painter.setWorldTransform(xform1 * xform2 * xform3);
    for (int y = -500; y <= 500; y += 14) {
      painter.drawLine(QLineF(-700, y, 700, y));
    }
  }

  SkewFinder skewFinder;
  const Skew skew(skewFinder.findSkew(BinaryImage(image)));
  BOOST_REQUIRE(std::fabs(skew.angle() - 4.5) < 0.15);
  BOOST_CHECK(skew.confidence() >= Skew::GOOD_CONFIDENCE);
}

BOOST_AUTO_TEST_CASE(test_negative_detection) {
  QImage image(1000, 800, QImage::Format_Mono);
  image.setColorCount(2);
  image.setColor(0, 0xff000000);
  image.setColor(1, 0xffffffff);
  image.fill(1);

  std::mt19937 rng(0x5CA1E005u);
  const int numDots = image.width() * image.height() / 5;
  for (int i = 0; i < numDots; ++i) {
    const int x = static_cast<int>(rng() % static_cast<unsigned>(image.width()));
    const int y = static_cast<int>(rng() % static_cast<unsigned>(image.height()));
    image.setPixel(x, y, 0);
  }

  SkewFinder skewFinder;
  skewFinder.setCoarseReduction(0);
  skewFinder.setFineReduction(0);
  const Skew skew(skewFinder.findSkew(BinaryImage(image)));
  BOOST_CHECK(skew.confidence() < Skew::GOOD_CONFIDENCE);
}

BOOST_AUTO_TEST_CASE(test_negative_detection_default_reductions) {
  const unsigned int seeds[] = {0x5CA1E005u, 0x5CA1E006u, 0x5CA1E007u, 0x5CA1E008u, 0x5CA1E009u, 0x5CA1E00Au};
  for (const unsigned int seed : seeds) {
    QImage image(1000, 800, QImage::Format_Mono);
    image.setColorCount(2);
    image.setColor(0, 0xff000000);
    image.setColor(1, 0xffffffff);
    image.fill(1);

    std::mt19937 rng(seed);
    const int numDots = image.width() * image.height() / 5;
    for (int i = 0; i < numDots; ++i) {
      const int x = static_cast<int>(rng() % static_cast<unsigned>(image.width()));
      const int y = static_cast<int>(rng() % static_cast<unsigned>(image.height()));
      image.setPixel(x, y, 0);
    }

    const BinaryImage bin(image);

    SkewFinder defaultFinder;
    const Skew defaultSkew(defaultFinder.findSkew(bin));
    BOOST_TEST_MESSAGE("seed=0x" << std::hex << seed << std::dec << " reductions=(2,1) angle=" << defaultSkew.angle()
                                 << " confidence=" << defaultSkew.confidence());
    BOOST_CHECK(std::isfinite(defaultSkew.angle()));
    BOOST_CHECK(std::isfinite(defaultSkew.confidence()));
    BOOST_CHECK_GE(defaultSkew.confidence(), 0.0);
    BOOST_CHECK_NE(defaultSkew.angle(), 0.0);
    BOOST_CHECK_LT(defaultSkew.confidence(), Skew::GOOD_CONFIDENCE);

    for (const int reduction : {0, 1, 2}) {
      SkewFinder sameResFinder;
      sameResFinder.setCoarseReduction(reduction);
      sameResFinder.setFineReduction(reduction);
      const Skew sameResSkew(sameResFinder.findSkew(bin));
      BOOST_TEST_MESSAGE("seed=0x" << std::hex << seed << std::dec << " reductions=(" << reduction << "," << reduction
                                   << ") angle=" << sameResSkew.angle() << " confidence=" << sameResSkew.confidence());
      BOOST_CHECK((sameResSkew.angle() == 0.0) || (sameResSkew.confidence() < Skew::GOOD_CONFIDENCE));
    }
  }
}

// A DPI of 0 on both axes gives 0 / 0. NaN passed the check "ratio <= 0", and the shear built from it
// ended in an undefined cast to int.
BOOST_AUTO_TEST_CASE(test_non_finite_resolution_ratio_is_refused) {
  SkewFinder skewFinder;
  for (const double ratio : {std::nan(""), HUGE_VAL, 0.0, -1.0}) {
    BOOST_CHECK_THROW(skewFinder.setResolutionRatio(ratio), std::invalid_argument);
  }
  BOOST_CHECK_NO_THROW(skewFinder.setResolutionRatio(0.5));
}

BOOST_AUTO_TEST_CASE(test_parameter_validation_and_search_bounds) {
  SkewFinder finder;
  for (const double bad : {std::nan(""), HUGE_VAL, -1.0, 46.0}) {
    BOOST_CHECK_THROW(finder.setMaxAngle(bad), std::invalid_argument);
  }
  for (const double bad : {std::nan(""), HUGE_VAL, -0.1, SkewFinder::DEFAULT_MAX_ANGLE + 1.0}) {
    BOOST_CHECK_THROW(finder.setMinAngle(bad), std::invalid_argument);
  }
  for (const double bad : {std::nan(""), HUGE_VAL, 0.0, -0.1}) {
    BOOST_CHECK_THROW(finder.setDesiredAccuracy(bad), std::invalid_argument);
  }

  // Blank image with coarse accuracy >= 1.0 must produce finite non-negative confidence (no 0/0 NaN).
  SkewFinder coarseFinder;
  coarseFinder.setDesiredAccuracy(2.0);
  const BinaryImage blank(200, 200, WHITE);
  const Skew blankSkew = coarseFinder.findSkew(blank);
  BOOST_CHECK(std::isfinite(blankSkew.angle()));
  BOOST_CHECK(std::isfinite(blankSkew.confidence()));
  BOOST_CHECK_GE(blankSkew.confidence(), 0.0);

  // Fine search must remain clamped within [-maxAngle, maxAngle].
  BinaryImage skewed(400, 300, WHITE);
  for (int x = 0; x < 400; ++x) {
    for (int offset = 40; offset <= 220; offset += 20) {
      const int lineY = offset + static_cast<int>(std::lround(0.08 * x));  // ~4.6 deg
      for (int dy = -1; dy <= 1; ++dy) {
        const int y = lineY + dy;
        if ((y >= 0) && (y < 300)) {
          skewed.setPixel(x, y, BLACK);
        }
      }
    }
  }
  SkewFinder clampedFinder;
  clampedFinder.setMaxAngle(2.0);
  clampedFinder.setCoarseReduction(0);
  clampedFinder.setFineReduction(0);
  const Skew clampedSkew = clampedFinder.findSkew(skewed);
  BOOST_CHECK_LE(std::fabs(clampedSkew.angle()), 2.0 + 1e-6);

  // findSkewFromTopEdge must apply resolutionRatio consistently.
  BinaryImage topEdge(300, 300, WHITE);
  for (int x = 0; x < 300; ++x) {
    const int edgeY = 30 + static_cast<int>(std::lround(0.05 * x));
    for (int y = 0; y < edgeY; ++y) {
      topEdge.setPixel(x, y, BLACK);
    }
  }
  SkewFinder edgeFinder;
  const Skew s1 = edgeFinder.findSkewFromTopEdge(topEdge);
  edgeFinder.setResolutionRatio(2.0);
  const Skew s2 = edgeFinder.findSkewFromTopEdge(topEdge);
  BOOST_CHECK(s1.confidence() >= Skew::GOOD_CONFIDENCE);
  BOOST_CHECK(s2.confidence() >= Skew::GOOD_CONFIDENCE);
  BOOST_CHECK_CLOSE(s2.angle() / s1.angle(), 2.0, 5.0);
}

namespace {
BinaryImage makeNoiseImage(const int width, const int height, const double density, const unsigned int seed) {
  BinaryImage image(width, height, WHITE);
  std::mt19937 rng(seed);
  std::uniform_real_distribution<double> dist(0.0, 1.0);
  uint32_t* data = image.data();
  const int wpl = image.wordsPerLine();
  for (int y = 0; y < height; ++y) {
    uint32_t* line = data + y * wpl;
    for (int x = 0; x < width; ++x) {
      if (dist(rng) < density) {
        line[x >> 5] |= (uint32_t(1) << (31 - (x & 31)));
      }
    }
  }
  return image;
}

BinaryImage makeRandomDotImage(const int width, const int height, const int numDots, const unsigned int seed) {
  QImage image(width, height, QImage::Format_Mono);
  image.setColorCount(2);
  image.setColor(0, 0xff000000);
  image.setColor(1, 0xffffffff);
  image.fill(1);
  std::mt19937 rng(seed);
  for (int i = 0; i < numDots; ++i) {
    const int x = static_cast<int>(rng() % static_cast<unsigned>(width));
    const int y = static_cast<int>(rng() % static_cast<unsigned>(height));
    image.setPixel(x, y, 0);
  }
  return BinaryImage(image);
}

BinaryImage makeSpeckNoiseImage(const int width,
                                const int height,
                                const int speckSize,
                                const int count,
                                const unsigned int seed) {
  QImage image(width, height, QImage::Format_ARGB32_Premultiplied);
  image.fill(0xffffffff);
  QPainter painter(&image);
  painter.setPen(Qt::NoPen);
  painter.setBrush(Qt::black);
  std::mt19937 rng(seed);
  for (int i = 0; i < count; ++i) {
    const int x = static_cast<int>(rng() % static_cast<unsigned>(width - speckSize));
    const int y = static_cast<int>(rng() % static_cast<unsigned>(height - speckSize));
    painter.drawRect(x, y, speckSize, speckSize);
  }
  painter.end();
  return BinaryImage(image);
}

BinaryImage makeTextBlockImage(const int width,
                               const int height,
                               const double angleDeg,
                               const int numLines,
                               const int lineLen,
                               const int spacing,
                               const int strokeHeight,
                               const double resolutionRatio = 1.0) {
  QImage image(width, height, QImage::Format_ARGB32_Premultiplied);
  image.fill(0xffffffff);
  QPainter painter(&image);
  painter.setRenderHint(QPainter::Antialiasing, false);
  painter.setPen(Qt::NoPen);
  painter.setBrush(Qt::black);
  QTransform t1;
  t1.translate(-0.5 * width, -0.5 * height);
  QTransform t2;
  t2.scale(resolutionRatio, 1.0);
  t2.rotate(angleDeg);
  t2.scale(1.0 / resolutionRatio, 1.0);
  QTransform t3;
  t3.translate(0.5 * width, 0.5 * height);
  painter.setWorldTransform(t1 * t2 * t3);
  const int totalHeight = (numLines - 1) * spacing;
  std::mt19937 rng(0x12345u);
  for (int l = 0; l < numLines; ++l) {
    const int y = -totalHeight / 2 + l * spacing;
    int x = -lineLen / 2;
    const int xEnd = lineLen / 2;
    while (x < xEnd) {
      const int glyphW = 4 + static_cast<int>(rng() % 10u);
      const int gap = 2 + static_cast<int>(rng() % 6u);
      painter.drawRect(QRectF(x, y, std::min(glyphW, xEnd - x), strokeHeight));
      x += glyphW + gap;
    }
  }
  painter.end();
  return BinaryImage(image);
}
}  // namespace

BOOST_AUTO_TEST_CASE(test_noise_densities_sizes_and_reductions) {
  const std::pair<int, int> sizes[] = {{300, 240}, {1000, 800}};
  const double densities[] = {0.001, 0.01, 0.05, 0.20, 0.40};
  const std::pair<int, int> reductions[] = {{2, 1}, {3, 1}, {2, 0}, {1, 0}, {1, 2}};

  for (const auto& size : sizes) {
    for (const double density : densities) {
      const BinaryImage noise = makeNoiseImage(size.first, size.second, density, 0xABC123u);
      for (const auto& red : reductions) {
        SkewFinder finder;
        finder.setCoarseReduction(red.first);
        finder.setFineReduction(red.second);
        const Skew skew = finder.findSkew(noise);
        BOOST_CHECK(std::isfinite(skew.angle()));
        BOOST_CHECK(std::isfinite(skew.confidence()));
        BOOST_CHECK_GE(skew.confidence(), 0.0);
        BOOST_CHECK_MESSAGE((skew.angle() == 0.0) || (skew.confidence() < Skew::GOOD_CONFIDENCE),
                            "noise " << size.first << "x" << size.second << " p=" << density << " red=(" << red.first
                                     << "," << red.second << ") angle=" << skew.angle()
                                     << " conf=" << skew.confidence());
      }
    }
  }

  for (const auto& speck : {std::pair<int, int>{3, 15000}, {5, 1500}, {5, 5000}}) {
    const BinaryImage img = makeSpeckNoiseImage(1000, 800, speck.first, speck.second, 0xF00Du);
    const Skew skew = SkewFinder().findSkew(img);
    BOOST_CHECK(std::isfinite(skew.angle()));
    BOOST_CHECK(std::isfinite(skew.confidence()));
    BOOST_CHECK_GE(skew.confidence(), 0.0);
    BOOST_CHECK_MESSAGE((skew.angle() == 0.0) || (skew.confidence() < Skew::GOOD_CONFIDENCE),
                        "speck " << speck.first << "x" << speck.first << " n=" << speck.second
                                 << " angle=" << skew.angle() << " conf=" << skew.confidence());
  }
}

BOOST_AUTO_TEST_CASE(test_blank_and_nearly_blank_pages) {
  const BinaryImage allWhite(1000, 800, WHITE);
  const BinaryImage allBlack(1000, 800, BLACK);
  const BinaryImage sparse5 = makeRandomDotImage(1000, 800, 5, 0xBEEFu);
  const BinaryImage sparse50 = makeRandomDotImage(1000, 800, 50, 0xBEEFu);
  const BinaryImage sparse500 = makeRandomDotImage(1000, 800, 500, 0xBEEFu);

  QImage bordersImg(1000, 800, QImage::Format_ARGB32_Premultiplied);
  bordersImg.fill(0xffffffff);
  {
    QPainter painter(&bordersImg);
    painter.setPen(Qt::NoPen);
    painter.setBrush(Qt::black);
    painter.drawRect(0, 0, 12, 800);
    painter.drawRect(988, 0, 12, 800);
  }
  const BinaryImage vertBorders(bordersImg);

  const BinaryImage* nonSkewImages[] = {&allWhite, &sparse5, &sparse50, &sparse500, &vertBorders};
  for (const BinaryImage* img : nonSkewImages) {
    for (const double accuracy : {SkewFinder::DEFAULT_ACCURACY, 1.5}) {
      SkewFinder finder;
      finder.setDesiredAccuracy(accuracy);
      const Skew skew = finder.findSkew(*img);
      BOOST_CHECK(std::isfinite(skew.angle()));
      BOOST_CHECK(std::isfinite(skew.confidence()));
      BOOST_CHECK_GE(skew.confidence(), 0.0);
      BOOST_CHECK((skew.angle() == 0.0) || (skew.confidence() < Skew::GOOD_CONFIDENCE));
    }
  }

  // Solid black images trigger white-border shear triangles in vShearFromTo(..., WHITE),
  // so only finite, non-negative confidence is asserted here.
  const Skew blackSkew = SkewFinder().findSkew(allBlack);
  BOOST_CHECK(std::isfinite(blackSkew.angle()));
  BOOST_CHECK(std::isfinite(blackSkew.confidence()));
  BOOST_CHECK_GE(blackSkew.confidence(), 0.0);
}

BOOST_AUTO_TEST_CASE(test_text_angles_weak_clear_and_dpi_ratios) {
  for (const double angle : {0.25, 0.5, 1.5, -2.5, 4.5, -6.5}) {
    QImage image(1200, 1000, QImage::Format_ARGB32_Premultiplied);
    image.fill(0xffffffff);
    {
      QPainter painter(&image);
      painter.setRenderHint(QPainter::Antialiasing, false);
      painter.setPen(QPen(Qt::black, 3));
      QTransform t1;
      t1.translate(-0.5 * image.width(), -0.5 * image.height());
      QTransform t2;
      t2.rotate(angle);
      QTransform t3;
      t3.translate(0.5 * image.width(), 0.5 * image.height());
      painter.setWorldTransform(t1 * t2 * t3);
      for (int y = -390; y <= 390; y += 20) {
        painter.drawLine(QLineF(-840, y, 840, y));
      }
    }
    const Skew skew = SkewFinder().findSkew(BinaryImage(image));
    BOOST_CHECK_MESSAGE(std::fabs(skew.angle() - angle) < 0.2,
                        "clear angle=" << angle << " measured=" << skew.angle() << " conf=" << skew.confidence());
    BOOST_CHECK_GE(skew.confidence(), Skew::GOOD_CONFIDENCE);
  }

  for (const double angle : {0.3, 1.5, -2.5, 4.5}) {
    const BinaryImage med = makeTextBlockImage(1200, 1000, angle, 25, 800, 26, 6);
    const BinaryImage tight = makeTextBlockImage(1200, 1000, angle, 40, 800, 10, 2);
    const BinaryImage thin = makeTextBlockImage(1200, 1000, angle, 20, 800, 20, 1);
    for (const BinaryImage* img : {&med, &tight, &thin}) {
      const Skew skew = SkewFinder().findSkew(*img);
      BOOST_CHECK_MESSAGE(std::fabs(skew.angle() - angle) < 0.25,
                          "text angle=" << angle << " measured=" << skew.angle() << " conf=" << skew.confidence());
      BOOST_CHECK_GE(skew.confidence(), Skew::GOOD_CONFIDENCE);
    }
  }

  for (const double angle : {0.8, 2.1, -3.7, 5.8}) {
    const BinaryImage img = makeTextBlockImage(1200, 1000, angle, 20, 600, 28, 6);
    const Skew skew = SkewFinder().findSkew(img);
    BOOST_CHECK_MESSAGE(skew.confidence() >= Skew::GOOD_CONFIDENCE,
                        "unseen angle=" << angle << " measured=" << skew.angle() << " conf=" << skew.confidence());
  }

  const BinaryImage weak = makeTextBlockImage(1200, 1000, 0.25, 4, 300, 24, 4);
  const Skew weakSkew = SkewFinder().findSkew(weak);
  BOOST_CHECK_LT(std::fabs(weakSkew.angle() - 0.25), 0.3);
  BOOST_CHECK_GE(weakSkew.confidence(), Skew::GOOD_CONFIDENCE);

  for (const double ratio : {0.5, 1.0, 2.0}) {
    const BinaryImage img = makeTextBlockImage(1200, 1000, 2.5, 25, 800, 26, 6, ratio);
    SkewFinder finder;
    finder.setResolutionRatio(ratio);
    const Skew skew = finder.findSkew(img);
    BOOST_CHECK_LT(std::fabs(skew.angle() - 2.5), 0.2);
    BOOST_CHECK_GE(skew.confidence(), Skew::GOOD_CONFIDENCE);
  }

  const BinaryImage text25 = makeTextBlockImage(1200, 1000, 2.5, 25, 800, 26, 6);
  const std::pair<int, int> reductions[] = {{0, 0}, {1, 1}, {2, 2}, {2, 1}, {3, 1}, {2, 0}, {1, 0}, {1, 2}};
  for (const auto& red : reductions) {
    SkewFinder finder;
    finder.setCoarseReduction(red.first);
    finder.setFineReduction(red.second);
    const Skew skew = finder.findSkew(text25);
    BOOST_CHECK_MESSAGE(std::fabs(skew.angle() - 2.5) < 0.25, "red=(" << red.first << "," << red.second << ") angle="
                                                                      << skew.angle() << " conf=" << skew.confidence());
    BOOST_CHECK_GE(skew.confidence(), Skew::GOOD_CONFIDENCE);
  }
}

BOOST_AUTO_TEST_CASE(test_thin_and_short_text_blocks_default_reductions) {
  // These cases must be detected accurately and accepted with default (2,1) reductions.
  // 04g rejected the thin/short blocks due to coarse-resolution smearing; 04g-B2 rejected
  // the two minimal narrow-block cases (n=25,len=300,st=6,-2.5 and n=15,len=300,st=1,+0.5).
  const struct {
    int lines;
    int length;
    int spacing;
    int stroke;
    double angle;
  } acceptedCases[] = {
      {2, 300, 26, 1, -2.5},  {2, 450, 26, 1, 1.5},   {2, 450, 26, 1, -2.5},  {4, 450, 26, 3, 4.5},
      {25, 450, 26, 6, -2.5}, {15, 350, 20, 2, -2.1}, {25, 300, 26, 6, -2.5}, {15, 300, 26, 1, 0.5},
  };
  for (const auto& tc : acceptedCases) {
    const BinaryImage img = makeTextBlockImage(1200, 1000, tc.angle, tc.lines, tc.length, tc.spacing, tc.stroke);
    const Skew skew = SkewFinder().findSkew(img);
    BOOST_TEST_MESSAGE("block n=" << tc.lines << " len=" << tc.length << " sp=" << tc.spacing << " st=" << tc.stroke
                                  << " exp=" << tc.angle << " measured=" << skew.angle()
                                  << " conf=" << skew.confidence());
    BOOST_CHECK_MESSAGE(std::fabs(skew.angle() - tc.angle) < 0.2,
                        "block n=" << tc.lines << " len=" << tc.length << " st=" << tc.stroke << " exp=" << tc.angle
                                   << " measured=" << skew.angle() << " conf=" << skew.confidence());
    BOOST_CHECK_MESSAGE(skew.confidence() >= Skew::GOOD_CONFIDENCE,
                        "block n=" << tc.lines << " len=" << tc.length << " st=" << tc.stroke << " exp=" << tc.angle
                                   << " measured=" << skew.angle() << " conf=" << skew.confidence());
  }

  // With (2,0), the narrow text block must also remain accurately detected and accepted.
  {
    const BinaryImage narrow = makeTextBlockImage(1200, 1000, -2.5, 25, 300, 26, 6);
    SkewFinder red20Finder;
    red20Finder.setCoarseReduction(2);
    red20Finder.setFineReduction(0);
    const Skew red20 = red20Finder.findSkew(narrow);
    BOOST_TEST_MESSAGE("narrow (2,0) angle=" << red20.angle() << " conf=" << red20.confidence());
    BOOST_CHECK_LT(std::fabs(red20.angle() + 2.5), 0.15);
    BOOST_CHECK_GE(red20.confidence(), Skew::GOOD_CONFIDENCE);
  }
}

BOOST_AUTO_TEST_CASE(text_confidence_at_coarse_and_fine_resolutions) {
  const BinaryImage page = makeTextBlockImage(1200, 1000, 3.0, 25, 800, 26, 6);
  for (const int fine : {1, 2}) {
    for (const double accuracy : {1.0, 0.1}) {
      SkewFinder finder;
      finder.setFineReduction(fine);
      finder.setDesiredAccuracy(accuracy);
      const Skew skew = finder.findSkew(page);
      BOOST_TEST(skew.angle() == 3.0);
      if (fine == 1 && accuracy < 1.0) {
        BOOST_TEST(skew.confidence() > 50.0);
      } else {
        BOOST_TEST(skew.confidence() > 4.0);
        BOOST_TEST(skew.confidence() < 5.0);
      }
    }
  }
}

BOOST_AUTO_TEST_CASE(test_single_coarse_step_and_near_zero_angle) {
  const BinaryImage noise = makeRandomDotImage(1000, 800, 160000, 0x5CA1E005u);
  for (const int reduction : {0, 2}) {
    SkewFinder finder;
    finder.setCoarseReduction(reduction);
    finder.setFineReduction(reduction == 2 ? 1 : 0);
    finder.setMaxAngle(0.4);
    const Skew skew = finder.findSkew(noise);
    BOOST_CHECK(std::isfinite(skew.angle()));
    BOOST_CHECK(std::isfinite(skew.confidence()));
    BOOST_CHECK_GE(skew.confidence(), 0.0);
    BOOST_CHECK((skew.angle() == 0.0) || (skew.confidence() < Skew::GOOD_CONFIDENCE));
  }

  // Fallback path when maxAngle <= 2.0 leaves no grid angle outside |angle - bestAngle| > 2.0.
  for (const double maxAngle : {1.0, 2.0}) {
    SkewFinder finder;
    finder.setMaxAngle(maxAngle);
    const Skew noiseSkew = finder.findSkew(noise);
    BOOST_CHECK(std::isfinite(noiseSkew.angle()));
    BOOST_CHECK(std::isfinite(noiseSkew.confidence()));
    BOOST_CHECK_GE(noiseSkew.confidence(), 0.0);
    BOOST_CHECK((noiseSkew.angle() == 0.0) || (noiseSkew.confidence() < Skew::GOOD_CONFIDENCE));

    const double textAngle = 0.6 * maxAngle;
    const BinaryImage text = makeTextBlockImage(1200, 1000, textAngle, 20, 600, 26, 6);
    const Skew textSkew = finder.findSkew(text);
    BOOST_CHECK(std::isfinite(textSkew.angle()));
    BOOST_CHECK(std::isfinite(textSkew.confidence()));
    BOOST_CHECK_GE(textSkew.confidence(), 0.0);
    BOOST_CHECK_LT(std::fabs(textSkew.angle() - textAngle), 0.25);
    // At maxAngle = 1.0 the coarse grid is only {-1, 0, +1}, so the fallback baseline includes 0 deg
    // on the peak shoulder of +0.6 deg; require GOOD_CONFIDENCE once the grid spans at least 2 deg.
    if (maxAngle >= 2.0) {
      BOOST_CHECK_GE(textSkew.confidence(), Skew::GOOD_CONFIDENCE);
    }
  }

  {
    const BinaryImage smallText = makeTextBlockImage(1200, 1000, 0.35, 25, 800, 26, 6);
    for (const int reduction : {0, 2}) {
      SkewFinder finder;
      finder.setCoarseReduction(reduction);
      finder.setFineReduction(reduction == 2 ? 1 : 0);
      finder.setMaxAngle(0.4);
      const Skew skew = finder.findSkew(smallText);
      BOOST_CHECK(std::isfinite(skew.angle()));
      BOOST_CHECK(std::isfinite(skew.confidence()));
      BOOST_CHECK_GE(skew.confidence(), 0.0);
      BOOST_CHECK_LE(std::fabs(skew.angle()), 0.4 + 1e-6);
    }
  }

  {
    SkewFinder finder;
    finder.setMaxAngle(0.0);
    finder.setMinAngle(0.0);
    const Skew skew = finder.findSkew(noise);
    BOOST_CHECK_EQUAL(skew.angle(), 0.0);
    BOOST_CHECK(std::isfinite(skew.confidence()));
    BOOST_CHECK_EQUAL(skew.confidence(), 0.0);
  }

  {
    SkewFinder finder;
    finder.setMaxAngle(0.0);
    const Skew skew = finder.findSkew(noise);
    BOOST_CHECK_EQUAL(skew.angle(), 0.0);
    BOOST_CHECK_EQUAL(skew.confidence(), Skew::GOOD_CONFIDENCE);
  }

  {
    const BinaryImage horizontal = makeTextBlockImage(1200, 1000, 0.0, 25, 800, 26, 6);
    const Skew skew = SkewFinder().findSkew(horizontal);
    BOOST_CHECK_EQUAL(skew.angle(), 0.0);
    BOOST_CHECK_EQUAL(skew.confidence(), Skew::GOOD_CONFIDENCE);
  }

  // Tiny white images must return finite non-negative confidence without division by zero.
  for (const int size : {4, 16}) {
    const BinaryImage tiny(size, size, WHITE);
    const Skew skew = SkewFinder().findSkew(tiny);
    BOOST_CHECK(std::isfinite(skew.angle()));
    BOOST_CHECK(std::isfinite(skew.confidence()));
    BOOST_CHECK_GE(skew.confidence(), 0.0);
  }

  // Same-resolution reductions (0,0) and (1,1) must stay usable and finite on text and noise.
  const BinaryImage text25 = makeTextBlockImage(1200, 1000, 2.5, 25, 800, 26, 6);
  for (const int red : {0, 1}) {
    SkewFinder finder;
    finder.setCoarseReduction(red);
    finder.setFineReduction(red);
    const Skew sText = finder.findSkew(text25);
    BOOST_CHECK_LT(std::fabs(sText.angle() - 2.5), 0.2);
    BOOST_CHECK_GE(sText.confidence(), Skew::GOOD_CONFIDENCE);
    const Skew sNoise = finder.findSkew(noise);
    BOOST_CHECK(std::isfinite(sNoise.confidence()));
    BOOST_CHECK((sNoise.angle() == 0.0) || (sNoise.confidence() < Skew::GOOD_CONFIDENCE));
  }
}

BOOST_AUTO_TEST_CASE(test_noisy_text_pages_default_reductions) {
  auto applyXorNoise = [](BinaryImage& image, const double prob, const unsigned int seed) {
    std::mt19937 rng(seed);
    std::bernoulli_distribution noise(prob);
    uint32_t* data = image.data();
    const int width = image.width();
    const int height = image.height();
    const int wpl = image.wordsPerLine();
    for (int y = 0; y < height; ++y) {
      uint32_t* line = data + y * wpl;
      for (int x = 0; x < width; ++x) {
        if (noise(rng)) {
          line[x >> 5] ^= (uint32_t(1) << (31 - (x & 31)));
        }
      }
    }
  };

  for (const int numLines : {6, 20}) {
    for (const double prob : {0.005, 0.015, 0.03}) {
      for (const double angle : {-3.3, -0.9, 1.3, 3.8}) {
        BinaryImage img = makeTextBlockImage(1200, 1600, angle, numLines, 700, 34, 8);
        applyXorNoise(img, prob, 44u);
        const Skew skew = SkewFinder().findSkew(img);
        const double maxErr = (prob >= 0.025) ? 0.6 : 0.3;
        BOOST_CHECK(std::isfinite(skew.angle()));
        BOOST_CHECK(std::isfinite(skew.confidence()));
        BOOST_CHECK_MESSAGE(std::fabs(skew.angle() - angle) < maxErr,
                            "noisy text n=" << numLines << " p=" << prob << " exp=" << angle
                                            << " measured=" << skew.angle() << " conf=" << skew.confidence());
        BOOST_CHECK_MESSAGE(skew.confidence() >= Skew::GOOD_CONFIDENCE,
                            "noisy text rejected n=" << numLines << " p=" << prob << " exp=" << angle
                                                     << " measured=" << skew.angle() << " conf=" << skew.confidence());
      }
    }
  }

  // Narrow noisy text blocks must also stay accepted with accurate angle.
  const struct {
    double prob;
    double angle;
    unsigned int seed;
  } narrowCases[] = {
      {0.015, -3.3, 0x88330001u},
      {0.03, 3.8, 0x88330002u},
  };
  for (const auto& tc : narrowCases) {
    BinaryImage img = makeTextBlockImage(1200, 1000, tc.angle, 20, 320, 26, 5);
    applyXorNoise(img, tc.prob, tc.seed);
    const Skew skew = SkewFinder().findSkew(img);
    const double maxErr = (tc.prob >= 0.025) ? 0.6 : 0.3;
    BOOST_CHECK(std::isfinite(skew.angle()));
    BOOST_CHECK(std::isfinite(skew.confidence()));
    BOOST_CHECK_MESSAGE(std::fabs(skew.angle() - tc.angle) < maxErr,
                        "narrow noisy p=" << tc.prob << " exp=" << tc.angle << " measured=" << skew.angle()
                                          << " conf=" << skew.confidence());
    BOOST_CHECK_MESSAGE(skew.confidence() >= Skew::GOOD_CONFIDENCE,
                        "narrow noisy rejected p=" << tc.prob << " exp=" << tc.angle << " measured=" << skew.angle()
                                                   << " conf=" << skew.confidence());
  }

  // Pure random noise at the same dimensions (including high densities 0.35 and 0.45) must be rejected.
  for (const double prob : {0.03, 0.18, 0.35, 0.45}) {
    const BinaryImage noise = makeNoiseImage(1200, 1600, prob, 0xE4000000u + static_cast<unsigned int>(prob * 1000));
    const Skew skew = SkewFinder().findSkew(noise);
    BOOST_CHECK(std::isfinite(skew.angle()));
    BOOST_CHECK(std::isfinite(skew.confidence()));
    BOOST_CHECK_GE(skew.confidence(), 0.0);
    BOOST_CHECK_MESSAGE(
        (skew.angle() == 0.0) || (skew.confidence() < Skew::GOOD_CONFIDENCE),
        "pure noise 1200x1600 p=" << prob << " angle=" << skew.angle() << " conf=" << skew.confidence());
  }
}

BOOST_AUTO_TEST_CASE(test_unequal_dpi_noisy_text_and_negatives) {
  auto applyXorNoise = [](BinaryImage& image, const double prob, const unsigned int seed) {
    std::mt19937 rng(seed);
    std::bernoulli_distribution noise(prob);
    uint32_t* data = image.data();
    const int width = image.width();
    const int height = image.height();
    const int wpl = image.wordsPerLine();
    for (int y = 0; y < height; ++y) {
      uint32_t* line = data + y * wpl;
      for (int x = 0; x < width; ++x) {
        if (noise(rng)) {
          line[x >> 5] ^= (uint32_t(1) << (31 - (x & 31)));
        }
      }
    }
  };

  auto makeCenteredText
      = [](const int width, const int height, const double angleDeg, const int numLines, const int lineLen,
           const int spacing, const int strokeHeight, const double resolutionRatio) {
          QImage image(width, height, QImage::Format_ARGB32_Premultiplied);
          image.fill(0xffffffff);
          QPainter painter(&image);
          painter.setRenderHint(QPainter::Antialiasing, false);
          painter.setPen(Qt::NoPen);
          painter.setBrush(Qt::black);
          QTransform t;
          t.translate(0.5 * width, 0.5 * height);
          t.scale(resolutionRatio, 1.0);
          t.rotate(angleDeg);
          t.scale(1.0 / resolutionRatio, 1.0);
          painter.setWorldTransform(t);
          const int totalHeight = (numLines - 1) * spacing;
          std::mt19937 rng(0x54321u);
          for (int l = 0; l < numLines; ++l) {
            const int y = -totalHeight / 2 + l * spacing;
            int x = -lineLen / 2;
            const int xEnd = lineLen / 2;
            while (x < xEnd) {
              const int glyphW = 4 + static_cast<int>(rng() % 10u);
              const int gap = 2 + static_cast<int>(rng() % 6u);
              painter.drawRect(QRectF(x, y, std::min(glyphW, xEnd - x), strokeHeight));
              x += glyphW + gap;
            }
          }
          painter.end();
          return BinaryImage(image);
        };

  // Noisy 600x300 dpi (ratio = 2.0) -4.1 deg cases where 04g-B4 falsely rejected accurate angles.
  const std::pair<int, double> acceptedRatioCases[] = {
      {6, 0.005}, {6, 0.015}, {20, 0.005}, {20, 0.015}, {20, 0.03},
  };
  for (const auto& tc : acceptedRatioCases) {
    BinaryImage img = makeTextBlockImage(1200, 1600, -4.1, tc.first, 700, 34, 8, 2.0);
    applyXorNoise(img, tc.second, 44u);
    SkewFinder finder;
    finder.setResolutionRatio(2.0);
    const Skew skew = finder.findSkew(img);
    BOOST_CHECK(std::isfinite(skew.angle()));
    BOOST_CHECK(std::isfinite(skew.confidence()));
    BOOST_CHECK_MESSAGE(std::fabs(skew.angle() - (-4.1)) < 0.8, "ratio=2.0 n=" << tc.first << " p=" << tc.second
                                                                               << " measured=" << skew.angle()
                                                                               << " conf=" << skew.confidence());
    BOOST_CHECK_MESSAGE(skew.confidence() >= Skew::GOOD_CONFIDENCE,
                        "ratio=2.0 rejected n=" << tc.first << " p=" << tc.second << " measured=" << skew.angle()
                                                << " conf=" << skew.confidence());
  }

  // Wrong-angle search result on ratio=2.0 (finds ~+0.5 deg instead of -4.1 deg) must stay rejected.
  {
    BinaryImage img = makeTextBlockImage(1200, 1600, -4.1, 6, 700, 34, 8, 2.0);
    applyXorNoise(img, 0.03, 44u);
    SkewFinder finder;
    finder.setResolutionRatio(2.0);
    const Skew skew = finder.findSkew(img);
    BOOST_CHECK(std::isfinite(skew.angle()));
    BOOST_CHECK(std::isfinite(skew.confidence()));
    BOOST_CHECK_MESSAGE(skew.confidence() < Skew::GOOD_CONFIDENCE,
                        "ratio=2.0 wrong angle accepted measured=" << skew.angle() << " conf=" << skew.confidence());
  }

  // Centered noisy text blocks across both DPI ratio directions and intermediate ratios.
  for (const double ratio : {0.5, 0.75, 1.5, 2.0}) {
    for (const double angle : {-3.6, 2.4}) {
      BinaryImage img = makeCenteredText(1200, 1600, angle, 18, 700, 34, 8, ratio);
      applyXorNoise(img, 0.015, 0xB5000044u + static_cast<unsigned int>(ratio * 100));
      SkewFinder finder;
      finder.setResolutionRatio(ratio);
      const Skew skew = finder.findSkew(img);
      BOOST_CHECK(std::isfinite(skew.angle()));
      BOOST_CHECK(std::isfinite(skew.confidence()));
      BOOST_CHECK_MESSAGE(std::fabs(skew.angle() - angle) < 0.4, "centered ratio=" << ratio << " exp=" << angle
                                                                                   << " measured=" << skew.angle()
                                                                                   << " conf=" << skew.confidence());
      BOOST_CHECK_MESSAGE(skew.confidence() >= Skew::GOOD_CONFIDENCE,
                          "centered ratio=" << ratio << " rejected exp=" << angle << " measured=" << skew.angle()
                                            << " conf=" << skew.confidence());
    }
  }

  // Pure random noise across unequal DPI ratios must be rejected.
  for (const double ratio : {0.5, 1.5, 2.0}) {
    for (const double prob : {0.03, 0.18, 0.35, 0.45}) {
      const BinaryImage noise = makeNoiseImage(
          1000, 800, prob,
          0xE5000000u + static_cast<unsigned int>(ratio * 100) + static_cast<unsigned int>(prob * 1000));
      SkewFinder finder;
      finder.setResolutionRatio(ratio);
      const Skew skew = finder.findSkew(noise);
      BOOST_CHECK(std::isfinite(skew.angle()));
      BOOST_CHECK(std::isfinite(skew.confidence()));
      BOOST_CHECK_GE(skew.confidence(), 0.0);
      BOOST_CHECK_MESSAGE(
          (skew.angle() == 0.0) || (skew.confidence() < Skew::GOOD_CONFIDENCE),
          "noise ratio=" << ratio << " p=" << prob << " angle=" << skew.angle() << " conf=" << skew.confidence());
    }
  }

  // Blank white and vertical borders at unequal DPI ratios must be rejected.
  const BinaryImage allWhite(1000, 800, WHITE);
  QImage bordersImg(1000, 800, QImage::Format_ARGB32_Premultiplied);
  bordersImg.fill(0xffffffff);
  {
    QPainter painter(&bordersImg);
    painter.setPen(Qt::NoPen);
    painter.setBrush(Qt::black);
    painter.drawRect(0, 0, 12, 800);
    painter.drawRect(988, 0, 12, 800);
  }
  const BinaryImage vertBorders(bordersImg);
  for (const double ratio : {0.5, 2.0}) {
    SkewFinder finder;
    finder.setResolutionRatio(ratio);
    for (const BinaryImage* img : {&allWhite, &vertBorders}) {
      const Skew skew = finder.findSkew(*img);
      BOOST_CHECK(std::isfinite(skew.angle()));
      BOOST_CHECK(std::isfinite(skew.confidence()));
      BOOST_CHECK_GE(skew.confidence(), 0.0);
      BOOST_CHECK((skew.angle() == 0.0) || (skew.confidence() < Skew::GOOD_CONFIDENCE));
    }
  }

  // Extreme resolution ratios must stay finite and non-negative on text and reject pure noise.
  for (const double ratio : {0.25, 4.0}) {
    SkewFinder finder;
    finder.setResolutionRatio(ratio);
    const BinaryImage text = makeCenteredText(1200, 1200, 2.5, 18, 700, 34, 8, ratio);
    const Skew textSkew = finder.findSkew(text);
    BOOST_CHECK(std::isfinite(textSkew.angle()));
    BOOST_CHECK(std::isfinite(textSkew.confidence()));
    BOOST_CHECK_GE(textSkew.confidence(), 0.0);

    const BinaryImage noise = makeNoiseImage(1000, 800, 0.18, 0xE6000000u + static_cast<unsigned int>(ratio * 100));
    const Skew noiseSkew = finder.findSkew(noise);
    BOOST_CHECK(std::isfinite(noiseSkew.angle()));
    BOOST_CHECK(std::isfinite(noiseSkew.confidence()));
    BOOST_CHECK_GE(noiseSkew.confidence(), 0.0);
    BOOST_CHECK_MESSAGE(
        (noiseSkew.angle() == 0.0) || (noiseSkew.confidence() < Skew::GOOD_CONFIDENCE),
        "extreme noise ratio=" << ratio << " angle=" << noiseSkew.angle() << " conf=" << noiseSkew.confidence());
  }
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace tests
}  // namespace imageproc
