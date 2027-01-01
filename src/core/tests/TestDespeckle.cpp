// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <AutoRemovingFile.h>
#include <BinaryImage.h>
#include <DebugImages.h>
#include <Despeckle.h>
#include <Dpi.h>
#include <NullTaskStatus.h>
#include <TaskStatus.h>
#include <filters/output/DespeckleState.h>
#include <filters/output/DespeckleVisualization.h>

#include <QImage>
#include <QRect>
#include <QStringList>
#include <boost/test/unit_test.hpp>
#include <cstdint>
#include <exception>
#include <thread>
#include <vector>

namespace Tests {
using namespace imageproc;

namespace {
// Only records the labels, to see which steps of the despeckling ran.
class DebugLabels : public DebugImages {
 public:
  void add(const QImage&, const QString& label, const std::function<QWidget*(const QImage&)>&) override {
    labels.push_back(label);
  }

  void add(const BinaryImage&, const QString& label, const std::function<QWidget*(const QImage&)>&) override {
    labels.push_back(label);
  }

  bool empty() const override { return true; }

  AutoRemovingFile retrieveNext(QString*, std::function<QWidget*(const QImage&)>*) override {
    return AutoRemovingFile();
  }

  QStringList labels;
};

// At NORMAL and 300 dpi: components of 12 px width or height are kept for sure, those of fewer
// than 2 px removed for sure. Any other reaches 8 * sqrt(area), at most 41.3 px, and needs a
// neighbour of at least 0.35 times its area.
BinaryImage despeckled(const BinaryImage& image) {
  return Despeckle::despeckle(image, Dpi(300, 300), Despeckle::NORMAL, NullTaskStatus());
}

QString toText(const BinaryImage& image) {
  QString text;
  for (int y = 0; y < image.height(); ++y) {
    for (int x = 0; x < image.width(); ++x) {
      text += image.getPixel(x, y) == BLACK ? QLatin1Char('#') : QLatin1Char('.');
    }
    text += QLatin1Char('/');
  }
  return text;
}

// FNV-1a over the pixels, independent of the unused bits at the end of each line.
uint64_t pixelHash(const BinaryImage& image) {
  uint64_t hash = 14695981039346656037ULL;
  for (int y = 0; y < image.height(); ++y) {
    for (int x = 0; x < image.width(); ++x) {
      hash = (hash ^ uint64_t(image.getPixel(x, y))) * 1099511628211ULL;
    }
  }
  return hash;
}

// A page-like test image: blocks of various sizes (some large enough to be kept for sure),
// and specks of one or a few pixels around them. The same seed gives the same image.
BinaryImage speckledPage(int width, int height, uint32_t seed) {
  uint32_t state = seed;
  auto next = [&state](int range) {
    state = state * 1664525u + 1013904223u;
    return int((state >> 8) % uint32_t(range));
  };
  BinaryImage image(width, height, WHITE);
  const int area = width * height;
  // y before x, each in a statement of its own: the order of function arguments is up to the
  // compiler, and the expected hashes below were recorded with y drawn first.
  for (int i = 0; i < area / 400; ++i) {
    const int w = 1 + next(next(4) == 0 ? 30 : 8);
    const int h = 1 + next(next(4) == 0 ? 30 : 8);
    const int y = next(height);
    const int x = next(width);
    image.fill(QRect(x, y, w, h) & image.rect(), BLACK);
  }
  for (int i = 0; i < area / 150; ++i) {
    const int y = next(height);
    const int x = next(width);
    image.setPixel(x, y, BLACK);
  }
  return image;
}
}  // namespace

BOOST_AUTO_TEST_SUITE(DespeckleTestSuite)

// A lone speck on the left, with nothing big to keep it.
BOOST_AUTO_TEST_CASE(speck_on_the_left_is_removed) {
  BinaryImage image(3, 1, WHITE);
  image.setPixel(0, 0, BLACK);
  BOOST_CHECK_EQUAL(toText(despeckled(image)).toStdString(), ".../");
}

// Components near each other but none big enough to be kept for sure: all go.
BOOST_AUTO_TEST_CASE(nothing_big_means_nothing_is_kept) {
  BinaryImage image(10, 3, WHITE);
  image.fill(QRect(0, 0, 3, 3), BLACK);
  image.fill(QRect(6, 1, 2, 1), BLACK);
  BOOST_CHECK_EQUAL(toText(despeckled(image)).toStdString(), "........../........../........../");
}

BOOST_AUTO_TEST_CASE(white_and_black_pages_stay_as_they_are) {
  const BinaryImage white(50, 20, WHITE);
  BOOST_CHECK(despeckled(white) == white);
  const BinaryImage black(50, 20, BLACK);
  BOOST_CHECK(despeckled(black) == black);
}

// Without a resolution there are no physical sizes; the image stays as it is.
BOOST_AUTO_TEST_CASE(image_without_resolution_is_not_changed) {
  BinaryImage image(10, 3, WHITE);
  image.setPixel(5, 1, BLACK);
  const BinaryImage result = Despeckle::despeckle(image, Dpi(0, 0), Despeckle::NORMAL, NullTaskStatus());
  BOOST_CHECK(result == image);
}

// A single pixel is too small to be anything, even right next to a letter; two pixels there stay.
BOOST_AUTO_TEST_CASE(single_pixel_next_to_text_is_removed) {
  BinaryImage image(30, 20, WHITE);
  image.fill(QRect(0, 0, 20, 20), BLACK);
  image.setPixel(21, 5, BLACK);
  image.fill(QRect(21, 12, 2, 1), BLACK);
  const BinaryImage result = despeckled(image);
  BOOST_CHECK(result.getPixel(21, 5) == WHITE);
  BOOST_CHECK(result.getPixel(21, 12) == BLACK);
}

// The two dots of an umlaut above the stem of a letter stay; a dot of the same size far away goes.
BOOST_AUTO_TEST_CASE(dots_above_a_letter_are_kept) {
  BinaryImage image(80, 30, WHITE);
  image.fill(QRect(10, 10, 3, 12), BLACK);
  image.fill(QRect(6, 4, 3, 3), BLACK);
  image.fill(QRect(14, 4, 3, 3), BLACK);
  image.fill(QRect(60, 10, 3, 3), BLACK);
  const BinaryImage result = despeckled(image);
  BOOST_CHECK(result.getPixel(7, 5) == BLACK);
  BOOST_CHECK(result.getPixel(15, 5) == BLACK);
  BOOST_CHECK(result.getPixel(61, 11) == WHITE);
}

// A dot leader after text is kept as a whole, each dot by the one before it. The same row of dots
// without text goes.
BOOST_AUTO_TEST_CASE(dot_leader_after_text_is_kept) {
  BinaryImage image(200, 70, WHITE);
  image.fill(QRect(0, 0, 12, 12), BLACK);
  for (int x = 22; x < 200; x += 12) {
    image.fill(QRect(x, 8, 3, 3), BLACK);
    image.fill(QRect(x, 60, 3, 3), BLACK);
  }
  const BinaryImage result = despeckled(image);
  for (int x = 22; x < 200; x += 12) {
    BOOST_CHECK_MESSAGE(result.getPixel(x, 8) == BLACK, "leader dot at x = " << x);
    BOOST_CHECK_MESSAGE(result.getPixel(x, 60) == WHITE, "lone dot at x = " << x);
  }
}

// A dot of a leader cut off from the dot before it by a bar too large for the dots to keep: it
// finds that dot by its distance, and the rest of the leader follows.
BOOST_AUTO_TEST_CASE(leader_dot_behind_a_large_speck_is_kept) {
  BinaryImage image(200, 19, WHITE);
  image.fill(QRect(0, 0, 12, 12), BLACK);
  for (int x = 22; x < 200; x += 12) {
    image.fill(QRect(x, 8, 3, 3), BLACK);
  }
  image.fill(QRect(64, 4, 3, 11), BLACK);  // between the dots at 58 and 70, out of the reach of the block
  const BinaryImage result = despeckled(image);
  BOOST_CHECK(result.getPixel(65, 8) == WHITE);
  for (int x = 22; x < 200; x += 12) {
    BOOST_CHECK_MESSAGE(result.getPixel(x, 8) == BLACK, "leader dot at x = " << x);
  }
}

// A component near a big block, but cut off from it by a wall of kept specks too small to keep it:
// it finds the block by its distance. Lines at the top and bottom keep the wall closed.
BOOST_AUTO_TEST_CASE(component_behind_a_wall_of_small_specks_is_kept) {
  BinaryImage image(40, 101, WHITE);
  image.fill(QRect(0, 0, 40, 1), BLACK);
  image.fill(QRect(0, 100, 40, 1), BLACK);
  image.fill(QRect(0, 30, 20, 41), BLACK);
  for (int y = 2; y <= 97; y += 3) {
    image.fill(QRect(24, y, 1, 2), BLACK);
  }
  image.fill(QRect(30, 46, 5, 8), BLACK);  // 40 px, 11 px from the block
  const BinaryImage result = despeckled(image);
  BOOST_CHECK(result.getPixel(24, 50) == BLACK);
  BOOST_CHECK(result.getPixel(32, 50) == BLACK);

  // A sparse search far from the page origin must index seed rows relative to the cropped region.
  constexpr int offset = 4096;
  BinaryImage shifted(offset + image.width(), image.height(), WHITE);
  for (int y = 0; y < image.height(); ++y) {
    for (int x = 0; x < image.width(); ++x) {
      shifted.setPixel(offset + x, y, image.getPixel(x, y));
    }
  }
  const BinaryImage shiftedResult = despeckled(shifted);
  for (int y = 0; y < image.height(); ++y) {
    for (int x = 0; x < image.width(); ++x) {
      BOOST_CHECK_EQUAL(shiftedResult.getPixel(offset + x, y), result.getPixel(x, y));
    }
  }
}

// The reach grows with the size: 2 x 2 pixels reach 8 * 2 = 16 px.
BOOST_AUTO_TEST_CASE(speck_is_kept_up_to_its_reach) {
  for (const int gap : {16, 17}) {
    BinaryImage image(60, 20, WHITE);
    image.fill(QRect(0, 0, 20, 20), BLACK);
    image.fill(QRect(19 + gap, 9, 2, 2), BLACK);
    BOOST_CHECK_MESSAGE((despeckled(image).getPixel(19 + gap, 9) == BLACK) == (gap == 16), "gap " << gap);
  }
}

// ... but not beyond 3.5 mm, 41.3 px: 8 x 8 pixels would reach 64 px.
BOOST_AUTO_TEST_CASE(reach_is_capped) {
  for (const int gap : {41, 42}) {
    BinaryImage image(80, 20, WHITE);
    image.fill(QRect(0, 0, 20, 20), BLACK);
    image.fill(QRect(19 + gap, 6, 8, 8), BLACK);
    BOOST_CHECK_MESSAGE((despeckled(image).getPixel(19 + gap, 6) == BLACK) == (gap == 41), "gap " << gap);
  }
}

// The sizes are in millimetres, so in pixels they follow the resolution. The content detection
// despeckles at 150 dpi, the output mostly at 600 dpi. At NORMAL the reach is capped at 3.5 mm:
// 20.7 px at 150 dpi, 82.7 px at 600 dpi. The specks reach 8 * 5 = 40 px and 8 * 12 = 96 px
// uncapped, and stay below the size kept for sure (1.016 mm: 6 and 24 px).
BOOST_AUTO_TEST_CASE(reach_is_capped_in_millimetres_at_any_resolution) {
  struct Case {
    int dpi;
    int block;
    int speck;
    int lastKeptGap;
  };
  for (const Case& c : {Case{150, 20, 5, 20}, Case{600, 30, 12, 82}}) {
    for (const int gap : {c.lastKeptGap, c.lastKeptGap + 1}) {
      BinaryImage image(c.block + gap + c.speck + 5, c.block, WHITE);
      image.fill(QRect(0, 0, c.block, c.block), BLACK);
      image.fill(QRect(c.block - 1 + gap, 0, c.speck, c.speck), BLACK);
      const BinaryImage result = Despeckle::despeckle(image, Dpi(c.dpi, c.dpi), Despeckle::NORMAL, NullTaskStatus());
      BOOST_CHECK_MESSAGE((result.getPixel(c.block - 1 + gap, 0) == BLACK) == (gap == c.lastKeptGap),
                          c.dpi << " dpi, gap " << gap);
    }
  }
}

// Below 0.015 mm² a component is removed for sure, even right next to a letter: fewer than 1 px at
// 150 dpi, so a single pixel stays there, and fewer than 8 px at 600 dpi.
BOOST_AUTO_TEST_CASE(smallest_area_kept_follows_the_resolution) {
  struct Case {
    int dpi;
    int block;
    QSize removed;  // empty: none is removed
    QSize kept;
  };
  for (const Case& c : {Case{150, 20, QSize(), QSize(1, 1)}, Case{600, 30, QSize(2, 3), QSize(2, 4)}}) {
    BinaryImage image(c.block + 10, c.block, WHITE);
    image.fill(QRect(0, 0, c.block, c.block), BLACK);
    image.fill(QRect(QPoint(c.block + 2, 2), c.kept), BLACK);
    if (!c.removed.isEmpty()) {
      image.fill(QRect(QPoint(c.block + 2, 12), c.removed), BLACK);
    }
    const BinaryImage result = Despeckle::despeckle(image, Dpi(c.dpi, c.dpi), Despeckle::NORMAL, NullTaskStatus());
    BOOST_CHECK_MESSAGE(result.getPixel(c.block + 2, 2) == BLACK, c.dpi << " dpi: kept speck");
    if (!c.removed.isEmpty()) {
      BOOST_CHECK_MESSAGE(result.getPixel(c.block + 2, 12) == WHITE, c.dpi << " dpi: removed speck");
    }
  }
}

// Kept dots keep components of similar size, not much larger ones. These are too far from the block
// to be kept by it.
BOOST_AUTO_TEST_CASE(small_component_keeps_only_similar_ones) {
  for (const int size : {3, 6}) {
    BinaryImage image(80, 20, WHITE);
    image.fill(QRect(0, 0, 20, 20), BLACK);
    image.fill(QRect(35, 9, 2, 2), BLACK);        // 16 px from the block: kept
    image.fill(QRect(51, 9, 2, 2), BLACK);        // 14 px from the dot before: kept
    image.fill(QRect(67, 7, size, size), BLACK);  // 48 px from the block, 14 px from the dot before
    const BinaryImage result = despeckled(image);
    BOOST_CHECK(result.getPixel(51, 9) == BLACK);
    BOOST_CHECK_MESSAGE((result.getPixel(67, 7) == BLACK) == (size == 3), "size " << size);
  }
}

// A speck inside a closed ring, too far from it to be kept.
BOOST_AUTO_TEST_CASE(speck_inside_a_ring_is_removed) {
  BinaryImage image(30, 30, WHITE);
  image.fill(QRect(0, 0, 30, 30), BLACK);
  image.fill(QRect(2, 2, 26, 26), WHITE);
  image.fill(QRect(14, 15, 2, 1), BLACK);  // 13 px from the ring, reaches 11.3 px
  const BinaryImage result = despeckled(image);
  BOOST_CHECK(result.getPixel(14, 15) == WHITE);
  BOOST_CHECK(result.getPixel(0, 0) == BLACK);
}

// A line of "letters" 7 x 14 px on the baseline y = 49, every 20 px, with marks in the gaps between
// them: marks of text where they sit in text stay, specks elsewhere next to the letters go.
BOOST_AUTO_TEST_CASE(marks_next_to_letters_stay_where_text_has_them) {
  BinaryImage image(220, 70, WHITE);
  for (int x = 10; x < 200; x += 20) {
    if (x != 170) {  // a wide gap between words
      image.fill(QRect(x, 36, 7, 14), BLACK);
    }
  }
  image.fill(QRect(19, 48, 2, 2), BLACK);   // period on the baseline
  image.fill(QRect(39, 41, 2, 2), BLACK);   // speck at mid-height
  image.fill(QRect(59, 53, 2, 2), BLACK);   // speck below the baseline
  image.fill(QRect(80, 41, 6, 2), BLACK);   // hyphen
  image.fill(QRect(100, 40, 2, 2), BLACK);  // colon
  image.fill(QRect(100, 47, 2, 2), BLACK);
  image.fill(QRect(120, 48, 2, 5), BLACK);  // comma across the baseline
  image.fill(QRect(152, 31, 2, 2), BLACK);  // dot above a letter
  image.fill(QRect(172, 31, 2, 2), BLACK);  // speck above the gap between words
  const BinaryImage result = despeckled(image);
  BOOST_CHECK_MESSAGE(result.getPixel(19, 48) == BLACK, "period");
  BOOST_CHECK_MESSAGE(result.getPixel(39, 41) == WHITE, "speck at mid-height");
  BOOST_CHECK_MESSAGE(result.getPixel(59, 53) == WHITE, "speck below the baseline");
  BOOST_CHECK_MESSAGE(result.getPixel(80, 41) == BLACK, "hyphen");
  BOOST_CHECK_MESSAGE(result.getPixel(100, 40) == BLACK, "upper dot of the colon");
  BOOST_CHECK_MESSAGE(result.getPixel(100, 47) == BLACK, "lower dot of the colon");
  BOOST_CHECK_MESSAGE(result.getPixel(120, 48) == BLACK, "comma");
  BOOST_CHECK_MESSAGE(result.getPixel(152, 31) == BLACK, "dot above a letter");
  BOOST_CHECK_MESSAGE(result.getPixel(172, 31) == WHITE, "speck above a gap");
}

// Without a line of letters nearby (fewer than three), there is nothing to judge the position by:
// the speck at mid-height beside a single letter stays.
BOOST_AUTO_TEST_CASE(speck_beside_a_lone_letter_stays) {
  BinaryImage image(60, 70, WHITE);
  image.fill(QRect(10, 36, 7, 14), BLACK);
  image.fill(QRect(30, 36, 7, 14), BLACK);
  image.fill(QRect(19, 41, 2, 2), BLACK);
  BOOST_CHECK(despeckled(image).getPixel(19, 41) == BLACK);
}

// Three lines of 10 letters on the left; at the right edge a clump of dirt, big enough to be kept,
// outside the text and on no line. Specks of 3 x 3 px reach 24 px, next to such a clump only 9.6.
BOOST_AUTO_TEST_CASE(clump_off_the_text_keeps_specks_only_close_by) {
  BinaryImage image(500, 120, WHITE);
  for (int baseline : {30, 60, 90}) {
    for (int x = 20; x < 140; x += 12) {
      image.fill(QRect(x, baseline - 13, 7, 14), BLACK);
    }
  }
  image.fill(QRect(420, 50, 14, 14), BLACK);
  image.fill(QRect(442, 55, 3, 3), BLACK);  // 9 px from the clump
  image.fill(QRect(398, 55, 3, 3), BLACK);  // 20 px from the clump
  const BinaryImage result = despeckled(image);
  BOOST_CHECK(result.getPixel(420, 50) == BLACK);
  BOOST_CHECK(result.getPixel(442, 55) == BLACK);
  BOOST_CHECK(result.getPixel(398, 55) == WHITE);
}

BOOST_AUTO_TEST_CASE(debug_images_show_the_steps) {
  BinaryImage image(30, 20, WHITE);
  image.fill(QRect(0, 0, 20, 20), BLACK);
  image.fill(QRect(25, 5, 2, 2), BLACK);
  DebugLabels steps;
  Despeckle::despeckle(image, Dpi(300, 300), Despeckle::NORMAL, NullTaskStatus(), &steps);
  BOOST_CHECK_EQUAL(steps.labels.join(u',').toStdString(), "components,voronoi,despeckled");
}

// Characterization: the results of the despeckling on generated pages, so that any change of them
// is deliberate.
BOOST_AUTO_TEST_CASE(results_are_unchanged) {
  struct Case {
    int width;
    int height;
    uint32_t seed;
    uint64_t expected[5];  // CAUTIOUS, NORMAL, AGGRESSIVE, level 0.5, level 3.5
  };
  const Case cases[] = {
      {97,
       61,
       1,
       {17881253642145317734ULL, 8956172799035862734ULL, 776708475556728212ULL, 18355458573948367603ULL,
        776708475556728212ULL}},
      {256,
       193,
       2,
       {4066094122314015042ULL, 9507686487759242760ULL, 10685311043735323495ULL, 5497798018484983095ULL,
        10685311043735323495ULL}},
      {400,
       300,
       3,
       {2172329608748404732ULL, 18168882280203925951ULL, 10603863443824478450ULL, 1467042386336497495ULL,
        11239362042837949490ULL}},
  };
  for (const Case& c : cases) {
    const BinaryImage image = speckledPage(c.width, c.height, c.seed);
    const Dpi dpi(300, 300);
    const uint64_t results[5] = {
        pixelHash(Despeckle::despeckle(image, dpi, Despeckle::CAUTIOUS, NullTaskStatus())),
        pixelHash(Despeckle::despeckle(image, dpi, Despeckle::NORMAL, NullTaskStatus())),
        pixelHash(Despeckle::despeckle(image, dpi, Despeckle::AGGRESSIVE, NullTaskStatus())),
        pixelHash(Despeckle::despeckle(image, dpi, 0.5, NullTaskStatus())),
        pixelHash(Despeckle::despeckle(image, dpi, 3.5, NullTaskStatus())),
    };
    for (int i = 0; i < 5; ++i) {
      BOOST_CHECK_EQUAL(results[i], c.expected[i]);
    }
  }
}

BOOST_AUTO_TEST_CASE(mismatched_speckles_are_dropped_and_zero_dpi_visualization_is_safe) {
  QImage img10x10(10, 10, QImage::Format_RGB32);
  img10x10.fill(Qt::white);

  BinaryImage speckles5x5(5, 5, WHITE);
  speckles5x5.setPixel(2, 2, BLACK);
  const output::DespeckleState state(img10x10, speckles5x5, 1.0, Dpi(300, 300));
  const output::DespeckleVisualization visMismatch = state.visualize();
  BOOST_CHECK(!visMismatch.isNull());
  BOOST_CHECK(visMismatch.image().size() == QSize(10, 10));

  BinaryImage speckles10x10(10, 10, WHITE);
  speckles10x10.setPixel(3, 3, BLACK);
  const output::DespeckleVisualization visZeroDpi(img10x10, speckles10x10, Dpi(0, 0));
  BOOST_CHECK(!visZeroDpi.isNull());
  BOOST_CHECK(visZeroDpi.image().size() == QSize(10, 10));
}

BOOST_AUTO_TEST_CASE(extreme_dpi_and_despeckle_level_do_not_overflow_or_oom) {
  BinaryImage image(32, 32, WHITE);
  image.fill(QRect(4, 4, 8, 8), BLACK);
  const BinaryImage result = Despeckle::despeckle(image, Dpi(200000000, 200000000), 54000000.0, NullTaskStatus());
  BOOST_CHECK(result.size() == QSize(32, 32));
}

// Reusing NearestSeedMap across Voronoi, keepNearestToKept(true) and multiple keepNearestToKept(false)
// rounds must not leak stale seeds or distances from earlier rounds.
BOOST_AUTO_TEST_CASE(consecutive_seed_map_rounds_do_not_leak_stale_seeds) {
  // Build a chain of leader dots separated by tall thin walls that force Voronoi -> big -> multiple all rounds.
  BinaryImage image(260, 25, WHITE);
  image.fill(QRect(0, 6, 14, 14), BLACK);  // big seed on the left
  for (int x = 26; x <= 230; x += 14) {
    image.fill(QRect(x, 11, 3, 3), BLACK);  // leader dot (area 9 >= minArea at 300 dpi)
  }
  // Three separating bars positioned between dots so Voronoi, onlyBig and all rounds execute.
  image.fill(QRect(62, 1, 2, 23), BLACK);
  image.fill(QRect(118, 1, 2, 23), BLACK);
  image.fill(QRect(174, 1, 2, 23), BLACK);
  // Also add isolated specks far away on top and bottom edges so they stay CANDIDATE after every round.
  image.fill(QRect(245, 0, 2, 2), BLACK);
  image.fill(QRect(245, 23, 2, 2), BLACK);

  const BinaryImage res = despeckled(image);
  BOOST_CHECK(res.getPixel(245, 0) == WHITE);
  BOOST_CHECK(res.getPixel(245, 23) == WHITE);

  // Now shrink seed set drastically: page with NO big components at all, right after a big-seed run.
  BinaryImage noBig(120, 40, WHITE);
  noBig.fill(QRect(10, 10, 4, 4), BLACK);
  noBig.fill(QRect(60, 20, 3, 3), BLACK);
  noBig.fill(QRect(110, 35, 2, 2), BLACK);
  const BinaryImage noBigRes = despeckled(noBig);
  BOOST_CHECK(noBigRes == BinaryImage(120, 40, WHITE));

  // Verify repeated identical calls on the same image produce identical pixels and speckle masks.
  const BinaryImage second = despeckled(image);
  BOOST_CHECK(second == res);
}

// Narrow images, border pixels, empty/full pages and widths straddling 32-bit word boundaries.
BOOST_AUTO_TEST_CASE(borders_narrow_images_and_word_boundaries) {
  const int narrowSizes[][2] = {{1, 1}, {1, 40}, {40, 1}, {2, 2}, {3, 5}};
  for (const auto& sz : narrowSizes) {
    const BinaryImage white(sz[0], sz[1], WHITE);
    const BinaryImage black(sz[0], sz[1], BLACK);
    BOOST_CHECK(despeckled(white) == white);
    // At NORMAL/300 dpi, bigSize is 12 px: narrow images with a side >= 12 px stay black; smaller ones are removed.
    const bool isBig = (sz[0] >= 12) || (sz[1] >= 12);
    BOOST_CHECK(despeckled(black) == (isBig ? black : white));

    // Single pixel at each corner of narrow/tiny images.
    BinaryImage dot(sz[0], sz[1], WHITE);
    dot.setPixel(0, 0, BLACK);
    const BinaryImage dotRes = despeckled(dot);
    BOOST_CHECK(dotRes == white);
  }

  // Test widths straddling 32-bit word boundaries with specks directly on all four borders.
  const int widths[] = {31, 32, 33, 63, 64, 65, 127, 128, 129};
  const int height = 37;
  for (const int w : widths) {
    const BinaryImage white(w, height, WHITE);
    const BinaryImage black(w, height, BLACK);
    BOOST_CHECK(despeckled(white) == white);
    BOOST_CHECK(despeckled(black) == black);

    BinaryImage borders(w, height, WHITE);
    // Keep a big block in the middle so Voronoi/nearest rounds actually execute.
    borders.fill(QRect(w / 2 - 6, height / 2 - 6, 12, 12), BLACK);
    // 1-pixel specks on all four borders and corners (always < minArea at 300 dpi).
    borders.setPixel(0, 0, BLACK);
    borders.setPixel(w - 1, 0, BLACK);
    borders.setPixel(0, height - 1, BLACK);
    borders.setPixel(w - 1, height - 1, BLACK);
    borders.setPixel(0, height / 2, BLACK);
    borders.setPixel(w - 1, height / 2, BLACK);
    borders.setPixel(w / 2, 0, BLACK);
    borders.setPixel(w / 2, height - 1, BLACK);
    // Word-boundary-straddling 2x2 kept speck right next to big block (leave right border pixel clear).
    if (w >= 63) {
      borders.fill(QRect(31, height / 2 - 1, 2, 2), BLACK);
    }

    const BinaryImage res = despeckled(borders);
    BOOST_CHECK(res.getPixel(0, 0) == WHITE);
    BOOST_CHECK(res.getPixel(w - 1, 0) == WHITE);
    BOOST_CHECK(res.getPixel(0, height - 1) == WHITE);
    BOOST_CHECK(res.getPixel(w - 1, height - 1) == WHITE);
    BOOST_CHECK(res.getPixel(0, height / 2) == WHITE);
    BOOST_CHECK(res.getPixel(w - 1, height / 2) == WHITE);
    BOOST_CHECK(res.getPixel(w / 2, 0) == WHITE);
    BOOST_CHECK(res.getPixel(w / 2, height - 1) == WHITE);
    BOOST_CHECK(res.getPixel(w / 2, height / 2) == BLACK);
  }
}

// Equidistant ties between a big parent and a non-big small parent (behind a wall of specks)
// must preserve exact deterministic tie-breaking across all pixels of the candidate.
BOOST_AUTO_TEST_CASE(equidistant_seed_ties_and_multiple_dpis_and_levels) {
  // Symmetric two-seed configuration with candidate exactly midway in both X and Y.
  BinaryImage sym(81, 81, WHITE);
  // Left big block and right big block at exact same distance (20 px) from center 3x3 candidate.
  sym.fill(QRect(5, 34, 14, 14), BLACK);
  sym.fill(QRect(62, 34, 14, 14), BLACK);
  sym.fill(QRect(39, 39, 3, 3), BLACK);
  // Also place a small text-like line of blocks to exercise sitsLikeAMark and Voronoi tie-breaking.
  sym.fill(QRect(39, 10, 3, 3), BLACK);
  sym.fill(QRect(39, 68, 3, 3), BLACK);

  const uint64_t expectedSymHash = pixelHash(despeckled(sym));
  // Repeat across multiple DPIs and all discrete + slider levels to ensure determinism and no UB/overflow.
  const double levels[] = {0.5, 1.0, 1.5, 2.0, 2.5, 3.0, 3.5};
  const int dpis[] = {150, 300, 600};
  const BinaryImage page = speckledPage(129, 97, 7);
  for (const int dpiVal : dpis) {
    const Dpi dpi(dpiVal, dpiVal);
    for (const double lvl : levels) {
      const BinaryImage r1 = Despeckle::despeckle(page, dpi, lvl, NullTaskStatus());
      const BinaryImage r2 = Despeckle::despeckle(page, dpi, lvl, NullTaskStatus());
      BOOST_CHECK(r1 == r2);
    }
    const BinaryImage e1 = Despeckle::despeckle(sym, dpi, Despeckle::CAUTIOUS, NullTaskStatus());
    const BinaryImage e2 = Despeckle::despeckle(sym, dpi, Despeckle::NORMAL, NullTaskStatus());
    const BinaryImage e3 = Despeckle::despeckle(sym, dpi, Despeckle::AGGRESSIVE, NullTaskStatus());
    BOOST_CHECK(e1 == Despeckle::despeckle(sym, dpi, 1.0, NullTaskStatus()));
    BOOST_CHECK(e2 == Despeckle::despeckle(sym, dpi, 2.0, NullTaskStatus()));
    BOOST_CHECK(e3 == Despeckle::despeckle(sym, dpi, 3.0, NullTaskStatus()));
  }
  BOOST_CHECK_EQUAL(pixelHash(despeckled(sym)), expectedSymHash);
}

// Cancellation during despeckling must throw cleanly and leave no shared state corrupted.
BOOST_AUTO_TEST_CASE(cancellation_unwinds_cleanly) {
  struct CancelAfterCalls : public TaskStatus {
    explicit CancelAfterCalls(int limit) : remaining(limit) {}
    mutable int remaining;
    void cancel() override {}
    bool isCancelled() const override { return remaining <= 0; }
    void throwIfCancelled() const override {
      if (remaining-- <= 0) {
        throw std::runtime_error("cancelled");
      }
    }
  };

  const BinaryImage page = speckledPage(160, 120, 11);
  for (int limit = 0; limit < 5; ++limit) {
    BinaryImage copy(page);
    CancelAfterCalls status(limit);
    BOOST_CHECK_THROW(Despeckle::despeckleInPlace(copy, Dpi(300, 300), Despeckle::NORMAL, status), std::runtime_error);
  }
  // Subsequent uncancelled call must produce the exact same result as a fresh call.
  BOOST_CHECK(despeckled(page) == Despeckle::despeckle(page, Dpi(300, 300), Despeckle::NORMAL, NullTaskStatus()));
}

// Multiple threads despeckling distinct pages concurrently must produce bit-exact results
// and speckle masks identical to serial execution (no shared/global/thread-local state races).
BOOST_AUTO_TEST_CASE(parallel_pages_match_serial_bit_exactly) {
  constexpr int kNumPages = 4;
  std::vector<BinaryImage> inputs;
  std::vector<uint64_t> expectedOutputHashes;
  std::vector<uint64_t> expectedSpeckleHashes;
  const Dpi dpi(600, 600);
  for (int i = 0; i < kNumPages; ++i) {
    BinaryImage src = speckledPage(257 + i * 31, 193 + i * 17, uint32_t(100 + i));
    const BinaryImage out = Despeckle::despeckle(src, dpi, Despeckle::NORMAL, NullTaskStatus());
    BinaryImage speckles(src.size(), WHITE);
    for (int y = 0; y < src.height(); ++y) {
      for (int x = 0; x < src.width(); ++x) {
        if ((src.getPixel(x, y) == BLACK) && (out.getPixel(x, y) == WHITE)) {
          speckles.setPixel(x, y, BLACK);
        }
      }
    }
    inputs.push_back(src);
    expectedOutputHashes.push_back(pixelHash(out));
    expectedSpeckleHashes.push_back(pixelHash(speckles));
  }

  std::vector<uint64_t> actualOutputHashes(kNumPages, 0);
  std::vector<uint64_t> actualSpeckleHashes(kNumPages, 0);
  std::vector<std::thread> threads;
  threads.reserve(kNumPages);
  for (int i = 0; i < kNumPages; ++i) {
    threads.emplace_back([&, i]() {
      for (int rep = 0; rep < 3; ++rep) {
        const BinaryImage out = Despeckle::despeckle(inputs[i], dpi, Despeckle::NORMAL, NullTaskStatus());
        BinaryImage speckles(inputs[i].size(), WHITE);
        for (int y = 0; y < inputs[i].height(); ++y) {
          for (int x = 0; x < inputs[i].width(); ++x) {
            if ((inputs[i].getPixel(x, y) == BLACK) && (out.getPixel(x, y) == WHITE)) {
              speckles.setPixel(x, y, BLACK);
            }
          }
        }
        actualOutputHashes[i] = pixelHash(out);
        actualSpeckleHashes[i] = pixelHash(speckles);
      }
    });
  }
  for (std::thread& t : threads) {
    t.join();
  }
  for (int i = 0; i < kNumPages; ++i) {
    BOOST_CHECK_EQUAL(actualOutputHashes[i], expectedOutputHashes[i]);
    BOOST_CHECK_EQUAL(actualSpeckleHashes[i], expectedSpeckleHashes[i]);
  }
}

BOOST_AUTO_TEST_CASE(isolated_specks_across_the_linear_and_grid_search_boundary) {
  BinaryImage expected(1200, 180, WHITE);
  expected.fill(QRect(0, 0, 1150, 30), BLACK);
  for (const int count : {16, 17, 32}) {
    BinaryImage page(expected);
    for (int i = 0; i < count; ++i) {
      page.fill(QRect(i * 35, 155, 3, 3), BLACK);
    }
    BOOST_CHECK(despeckled(page) == expected);
  }
}

// Isolated candidates far outside reach of all big/kept seeds, missing seeds, grouped leader
// chains behind walls, and specks near text rejected by sitsLikeAMark across both onlyBig modes.
BOOST_AUTO_TEST_CASE(prefilter_isolated_and_grouped_candidates_both_modes) {
  // 1) Big block plus multiple far-isolated candidates (both onlyBig=true and onlyBig=false).
  BinaryImage isolated(300, 120, WHITE);
  isolated.fill(QRect(10, 40, 20, 20), BLACK);
  isolated.fill(QRect(150, 10, 3, 3), BLACK);   // far isolated (> 120 px, maxReach ~41.3)
  isolated.fill(QRect(220, 60, 4, 4), BLACK);   // far isolated
  isolated.fill(QRect(270, 100, 2, 2), BLACK);  // far isolated
  const BinaryImage isoRes = despeckled(isolated);
  BOOST_CHECK(isoRes.getPixel(15, 50) == BLACK);
  BOOST_CHECK(isoRes.getPixel(151, 11) == WHITE);
  BOOST_CHECK(isoRes.getPixel(221, 61) == WHITE);
  BOOST_CHECK(isoRes.getPixel(270, 100) == WHITE);

  // 2) Only small candidate components, zero big seeds -> everything removed.
  BinaryImage noSeeds(200, 80, WHITE);
  noSeeds.fill(QRect(20, 20, 3, 3), BLACK);
  noSeeds.fill(QRect(30, 20, 3, 3), BLACK);
  noSeeds.fill(QRect(160, 60, 4, 4), BLACK);
  BOOST_CHECK(despeckled(noSeeds) == BinaryImage(200, 80, WHITE));

  // 3) Grouped leader chain cut off by a tall wall PLUS isolated specks far away.
  BinaryImage grouped(280, 30, WHITE);
  grouped.fill(QRect(0, 8, 14, 14), BLACK);
  for (int x = 26; x <= 140; x += 14) {
    grouped.fill(QRect(x, 13, 3, 3), BLACK);
  }
  grouped.fill(QRect(62, 1, 2, 28), BLACK);   // blocks Voronoi between dots
  grouped.fill(QRect(250, 5, 3, 3), BLACK);   // isolated far candidate
  grouped.fill(QRect(260, 22, 2, 2), BLACK);  // isolated far candidate
  const BinaryImage grpRes = despeckled(grouped);
  BOOST_CHECK(grpRes.getPixel(26, 13) == BLACK);
  BOOST_CHECK(grpRes.getPixel(70, 13) == BLACK);
  BOOST_CHECK(grpRes.getPixel(138, 13) == BLACK);
  BOOST_CHECK(grpRes.getPixel(251, 6) == WHITE);
  BOOST_CHECK(grpRes.getPixel(260, 22) == WHITE);

  // 4) Candidate cut off by a wall of kept small specks (onlyBig=true rescue).
  BinaryImage behindWall(120, 101, WHITE);
  behindWall.fill(QRect(0, 0, 40, 1), BLACK);
  behindWall.fill(QRect(0, 100, 40, 1), BLACK);
  behindWall.fill(QRect(0, 30, 20, 41), BLACK);
  for (int y = 2; y <= 97; y += 3) {
    behindWall.fill(QRect(24, y, 1, 2), BLACK);
  }
  behindWall.fill(QRect(30, 46, 5, 8), BLACK);   // must be kept via onlyBig=true
  behindWall.fill(QRect(105, 50, 3, 3), BLACK);  // far isolated, must be removed
  const BinaryImage wallRes = despeckled(behindWall);
  BOOST_CHECK(wallRes.getPixel(32, 50) == BLACK);
  BOOST_CHECK(wallRes.getPixel(106, 51) == WHITE);

  // 5) Text line with valid marks (period, umlaut, colon, hyphen) and mid-height specks
  //    rejected by sitsLikeAMark; plus far-isolated specks.
  BinaryImage textLine(260, 70, WHITE);
  for (int x = 10; x < 180; x += 20) {
    textLine.fill(QRect(x, 36, 7, 14), BLACK);
  }
  textLine.fill(QRect(19, 48, 2, 2), BLACK);   // period (kept)
  textLine.fill(QRect(39, 41, 2, 2), BLACK);   // mid-height speck (removed)
  textLine.fill(QRect(59, 53, 2, 2), BLACK);   // below baseline (removed)
  textLine.fill(QRect(80, 41, 6, 2), BLACK);   // hyphen (kept)
  textLine.fill(QRect(100, 40, 2, 2), BLACK);  // colon upper dot (kept)
  textLine.fill(QRect(100, 47, 2, 2), BLACK);  // colon lower dot (kept)
  textLine.fill(QRect(130, 31, 2, 2), BLACK);  // umlaut dot 1 (kept)
  textLine.fill(QRect(134, 31, 2, 2), BLACK);  // umlaut dot 2 (kept)
  textLine.fill(QRect(240, 20, 3, 3), BLACK);  // far isolated speck (removed)
  const BinaryImage txtRes = despeckled(textLine);
  BOOST_CHECK(txtRes.getPixel(19, 48) == BLACK);
  BOOST_CHECK(txtRes.getPixel(39, 41) == WHITE);
  BOOST_CHECK(txtRes.getPixel(59, 53) == WHITE);
  BOOST_CHECK(txtRes.getPixel(80, 41) == BLACK);
  BOOST_CHECK(txtRes.getPixel(100, 40) == BLACK);
  BOOST_CHECK(txtRes.getPixel(100, 47) == BLACK);
  BOOST_CHECK(txtRes.getPixel(130, 31) == BLACK);
  BOOST_CHECK(txtRes.getPixel(134, 31) == BLACK);
  BOOST_CHECK(txtRes.getPixel(240, 20) == WHITE);
}

// Exact Euclidean distance boundaries (below, on, and just above reach), diagonal offsets,
// concave bounding boxes where bboxDistSq == 0, off-text reduced reach, and equidistant ties.
BOOST_AUTO_TEST_CASE(prefilter_exact_distance_boundaries_and_concave_boxes) {
  // Axis-aligned boundary for 2x2 at 300 dpi NORMAL: reach = 8 * sqrt(4) = 16 px.
  for (const int dx : {15, 16, 17}) {
    BinaryImage img(60, 20, WHITE);
    img.fill(QRect(0, 0, 20, 20), BLACK);
    img.fill(QRect(19 + dx, 9, 2, 2), BLACK);
    const bool expectKept = (dx <= 16);
    BOOST_CHECK_MESSAGE((despeckled(img).getPixel(19 + dx, 9) == BLACK) == expectKept, "axis dx=" << dx);
  }

  // Diagonal Pythagorean distances for 2x2 (reach = 16):
  // (9, 12) -> dist = 15 < 16 (kept), (10, 13) -> dist = sqrt(269) = 16.40 > 16 (removed).
  for (const auto& off : {std::pair<int, int>{9, 12}, std::pair<int, int>{10, 13}}) {
    BinaryImage img(60, 60, WHITE);
    img.fill(QRect(0, 0, 20, 20), BLACK);
    img.fill(QRect(19 + off.first, 19 + off.second, 2, 2), BLACK);
    const bool expectKept = (off.first == 9);
    BOOST_CHECK_MESSAGE((despeckled(img).getPixel(19 + off.first, 19 + off.second) == BLACK) == expectKept,
                        "diag (" << off.first << "," << off.second << ")");
  }

  // 150 dpi cap (3.5 mm = 20.67 px): diagonal (12, 16) -> 20 <= 20.67 (kept), (13, 17) -> 21.40 > 20.67 (removed).
  for (const auto& off : {std::pair<int, int>{12, 16}, std::pair<int, int>{13, 17}}) {
    BinaryImage img(60, 60, WHITE);
    img.fill(QRect(0, 0, 20, 20), BLACK);
    img.fill(QRect(19 + off.first, 19 + off.second, 5, 5), BLACK);
    const BinaryImage res = Despeckle::despeckle(img, Dpi(150, 150), Despeckle::NORMAL, NullTaskStatus());
    const bool expectKept = (off.first == 12);
    BOOST_CHECK_MESSAGE((res.getPixel(19 + off.first, 19 + off.second) == BLACK) == expectKept,
                        "150dpi diag (" << off.first << "," << off.second << ")");
  }

  // Concave L-shaped big component whose bounding box overlaps candidate (bboxDistSq == 0),
  // with one candidate inside reach and one candidate outside reach.
  BinaryImage concave(80, 80, WHITE);
  concave.fill(QRect(10, 10, 4, 60), BLACK);  // left vertical arm
  concave.fill(QRect(10, 66, 60, 4), BLACK);  // bottom horizontal arm
  concave.fill(QRect(26, 53, 2, 2), BLACK);   // 12 px from bottom arm, 13 px from left arm (kept)
  concave.fill(QRect(55, 20, 2, 2), BLACK);   // inside bbox, but > 40 px from both arms (removed)
  const BinaryImage concRes = despeckled(concave);
  BOOST_CHECK(concRes.getPixel(26, 53) == BLACK);
  BOOST_CHECK(concRes.getPixel(55, 20) == WHITE);

  // Off-text big clump (kOffTextReach = 0.4) at distances between 0.4 * reach and 1.0 * reach.
  // For 3x3 at 300 dpi NORMAL: full reach = 24 px, off-text reach = 9.6 px.
  BinaryImage offText(500, 120, WHITE);
  for (int baseline : {30, 60, 90}) {
    for (int x = 20; x < 140; x += 12) {
      offText.fill(QRect(x, baseline - 13, 7, 14), BLACK);
    }
  }
  offText.fill(QRect(420, 50, 14, 14), BLACK);
  offText.fill(QRect(442, 55, 3, 3), BLACK);  // gap 9 px <= 9.6 (kept)
  offText.fill(QRect(407, 55, 3, 3), BLACK);  // gap 10 px > 9.6 (removed)
  offText.fill(QRect(398, 55, 3, 3), BLACK);  // gap 19 px > 9.6 (removed)
  const BinaryImage offRes = despeckled(offText);
  BOOST_CHECK(offRes.getPixel(442, 55) == BLACK);
  BOOST_CHECK(offRes.getPixel(407, 55) == WHITE);
  BOOST_CHECK(offRes.getPixel(398, 55) == WHITE);
}

// Reference matrix across DPIs, levels, widths straddling 32/64, and fixed-seed random pages.
// Compare the active pixels with the output before the reach prefilter was introduced.
BOOST_AUTO_TEST_CASE(prefilter_reference_matrix_dpis_levels_and_buffer_reuse) {
  const int widths[] = {31, 32, 33, 63, 64, 65, 129};
  const int dpis[] = {150, 300, 400, 600};
  const double levels[] = {0.5, 1.0, 1.5, 2.0, 2.5, 3.0, 3.5};

  uint64_t combinedHash = 14695981039346656037ULL;
  for (size_t wi = 0; wi < std::size(widths); ++wi) {
    const BinaryImage page = speckledPage(widths[wi], 73, static_cast<uint32_t>(0x5B00 + wi));
    const Dpi dpi(dpis[wi % std::size(dpis)], dpis[wi % std::size(dpis)]);
    for (const double lvl : levels) {
      const BinaryImage out1 = Despeckle::despeckle(page, dpi, lvl, NullTaskStatus());
      const BinaryImage out2 = Despeckle::despeckle(page, dpi, lvl, NullTaskStatus());
      BOOST_CHECK(out1 == out2);
      // Verify no white pixel turned black (strict subset property).
      for (int y = 0; y < page.height(); ++y) {
        for (int x = 0; x < page.width(); ++x) {
          if (page.getPixel(x, y) == WHITE) {
            BOOST_REQUIRE(out1.getPixel(x, y) == WHITE);
          }
        }
      }
      combinedHash = (combinedHash ^ pixelHash(out1)) * 1099511628211ULL;
    }
  }
  BOOST_CHECK_EQUAL(combinedHash, 17736649956222520920ULL);

  // Also run a sparse-seed large-canvas image where prefilter skips all nearest rounds.
  BinaryImage sparse(600, 400, WHITE);
  sparse.fill(QRect(20, 20, 30, 30), BLACK);
  for (int i = 0; i < 20; ++i) {
    sparse.fill(QRect(200 + (i % 5) * 80, 50 + (i / 5) * 80, 4, 4), BLACK);
  }
  const BinaryImage sparseOut = Despeckle::despeckle(sparse, Dpi(300, 300), Despeckle::NORMAL, NullTaskStatus());
  BOOST_CHECK(sparseOut.getPixel(25, 25) == BLACK);
  for (int i = 0; i < 20; ++i) {
    BOOST_CHECK(sparseOut.getPixel(201 + (i % 5) * 80, 51 + (i / 5) * 80) == WHITE);
  }
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace Tests
