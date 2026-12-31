// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <Grayscale.h>
#include <ParallelFor.h>
#include <SavGolFilter.h>
#include <SavGolKernel.h>
#include <ThreadBudget.h>

#include <QImage>
#include <QPoint>
#include <QSize>
#include <algorithm>
#include <boost/test/unit_test.hpp>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <new>
#include <random>
#include <stdexcept>
#include <thread>
#include <vector>

#include "Utils.h"

namespace imageproc {
namespace tests {
using namespace utils;

namespace {
boost::test_tools::assertion_result hasMultipleThreads(boost::unit_test::test_unit_id /*id*/) {
  if (ThreadBudget::availableThreads() >= 2) {
    return true;
  }
  boost::test_tools::assertion_result result(false);
  result.message() << "only one thread available";
  return result;
}

class ScopedThreadLimit {
 public:
  explicit ScopedThreadLimit(const int maxThreads) : m_saved(ThreadBudget::maxThreads()) {
    ThreadBudget::setMaxThreads(maxThreads);
  }

  ~ScopedThreadLimit() { ThreadBudget::setMaxThreads(m_saved); }

  ScopedThreadLimit(const ScopedThreadLimit&) = delete;
  ScopedThreadLimit& operator=(const ScopedThreadLimit&) = delete;

 private:
  int m_saved;
};

QImage makeDeterministicGray(const int width, const int height, const uint32_t seed) {
  QImage img(width, height, QImage::Format_Indexed8);
  img.setColorTable(createGrayscalePalette());
  img.setDotsPerMeterX(11811);
  img.setDotsPerMeterY(23622);
  std::mt19937 rng(seed);
  for (int y = 0; y < height; ++y) {
    uchar* line = img.scanLine(y);
    for (int x = 0; x < width; ++x) {
      if ((x < 16) && (y < 16)) {
        line[x] = (((x + y) & 1) == 0) ? 0 : 255;
      } else if (((x + y * 3) % 29) == 0) {
        line[x] = 0;
      } else if (((x * 5 + y) % 31) == 0) {
        line[x] = 255;
      } else {
        const int grad = (x * 120) / std::max(width - 1, 1) + (y * 100) / std::max(height - 1, 1);
        const int noise = static_cast<int>(rng() % 55u) - 20;
        line[x] = static_cast<uchar>(std::clamp(grad + noise, 0, 255));
      }
    }
  }
  return img;
}

QImage makeDeterministicRgb(const int width, const int height, const uint32_t seed) {
  QImage img(width, height, QImage::Format_RGB32);
  img.setDotsPerMeterX(11811);
  img.setDotsPerMeterY(11811);
  std::mt19937 rng(seed);
  for (int y = 0; y < height; ++y) {
    auto* line = reinterpret_cast<uint32_t*>(img.scanLine(y));
    for (int x = 0; x < width; ++x) {
      const int r = static_cast<int>((rng() + x * 3u) & 0xFFu);
      const int g = static_cast<int>((rng() + y * 5u) & 0xFFu);
      const int b = static_cast<int>(rng() & 0xFFu);
      line[x] = qRgb(r, g, b);
    }
  }
  return img;
}

void requireGrayImagesIdentical(const QImage& a, const QImage& b, const char* context = "Image comparison") {
  BOOST_TEST_INFO_SCOPE(context);
  BOOST_REQUIRE_EQUAL(a.format(), b.format());
  BOOST_REQUIRE(a.size() == b.size());
  BOOST_REQUIRE(a.colorTable() == b.colorTable());
  BOOST_REQUIRE_EQUAL(a.dotsPerMeterX(), b.dotsPerMeterX());
  BOOST_REQUIRE_EQUAL(a.dotsPerMeterY(), b.dotsPerMeterY());
  for (int y = 0; y < a.height(); ++y) {
    const auto* expected = a.constScanLine(y);
    const auto* actual = b.constScanLine(y);
    const auto mismatch = std::mismatch(expected, expected + a.width(), actual);
    if (mismatch.first != expected + a.width()) {
      BOOST_FAIL("Pixel (" << (mismatch.first - expected) << ", " << y << ") expected " << int(*mismatch.first)
                           << ", got " << int(*mismatch.second));
    }
  }
}

void convolveSerial(const SavGolKernel& kernel, uint8_t* dst, const uint8_t* srcTopLeft, const qsizetype srcBpl) {
  const float* pKernel = kernel.data();
  float sum = 0.5;
  const int w = kernel.width();
  const int h = kernel.height();
  for (int y = 0; y < h; ++y) {
    const uint8_t* const pSrc = srcTopLeft + static_cast<ptrdiff_t>(y) * srcBpl;
    for (int x = 0; x < w; ++x) {
      sum += pSrc[x] * *pKernel;
      ++pKernel;
    }
  }
  const auto val = static_cast<int>(sum);
  *dst = static_cast<uint8_t>(qBound(0, val, 255));
}

// Exact serial reference matching the original savGolFilter implementation.
QImage referenceSavGolFilterSerial(const QImage& input,
                                   const QSize& windowSize,
                                   const int horDegree,
                                   const int vertDegree) {
  const QImage src = toGrayscale(input);
  const int width = src.width();
  const int height = src.height();
  const int kw = windowSize.width();
  const int kh = windowSize.height();
  if ((kw > width) || (kh > height)) {
    return src;
  }

  const QPoint kCenter(kw / 2, kh / 2);
  QPoint kOrigin;
  const int kTop = kCenter.y();
  const int kBottom = kh - kTop - 1;
  const int kLeft = kCenter.x();
  const int kRight = kw - kLeft - 1;

  const uint8_t* const srcData = src.bits();
  const qsizetype srcBpl = src.bytesPerLine();

  QImage dst(width, height, QImage::Format_Indexed8);
  dst.setColorTable(createGrayscalePalette());
  if ((width > 0) && (height > 0) && dst.isNull()) {
    throw std::bad_alloc();
  }

  uint8_t* const dstData = dst.bits();
  const qsizetype dstBpl = dst.bytesPerLine();

  const uint8_t* srcLine = srcData;
  uint8_t* dstLine = dstData;
  SavGolKernel kernel(windowSize, QPoint(0, 0), horDegree, vertDegree);
  for (int y = 0; y < kTop; ++y, dstLine += dstBpl) {
    kOrigin.setY(y);
    for (int x = 0; x < kLeft; ++x) {
      kOrigin.setX(x);
      kernel.recalcForOrigin(kOrigin);
      convolveSerial(kernel, dstLine + x, srcLine, srcBpl);
    }
  }

  kOrigin.setX(kCenter.x());
  srcLine = srcData;
  dstLine = dstData;
  for (int y = 0; y < kTop; ++y, dstLine += dstBpl) {
    kOrigin.setY(y);
    kernel.recalcForOrigin(kOrigin);
    for (int x = kLeft; x < width - kRight; ++x) {
      convolveSerial(kernel, dstLine + x, srcLine + (x - kLeft), srcBpl);
    }
  }

  kOrigin.setY(0);
  srcLine = srcData + width - kw;
  dstLine = dstData;
  for (int y = 0; y < kTop; ++y, dstLine += dstBpl) {
    kOrigin.setX(kCenter.x() + 1);
    for (int x = width - kRight; x < width; ++x) {
      kernel.recalcForOrigin(kOrigin);
      convolveSerial(kernel, dstLine + x, srcLine, srcBpl);
      kOrigin.rx() += 1;
    }
    kOrigin.ry() += 1;
  }

  {
    const SavGolKernel horKernel(QSize(windowSize.width(), 1), QPoint(kCenter.x(), 0), horDegree, 0);
    const SavGolKernel vertKernel(QSize(1, windowSize.height()), QPoint(0, kCenter.y()), 0, vertDegree);
    const int shift = kw - 1;
    const int tempStride = (width - shift + 3) & ~3;
    std::vector<float> tempArray(static_cast<size_t>(tempStride) * static_cast<size_t>(height));

    srcLine = srcData;
    float* tempLine = tempArray.data();
    for (int y = 0; y < height; ++y) {
      for (int x = 0; x < width - shift; ++x) {
        float sum = 0.0f;
        const uint8_t* srcPixels = srcLine + x;
        for (int j = 0; j < kw; ++j) {
          sum += srcPixels[j] * horKernel[j];
        }
        tempLine[x] = sum;
      }
      tempLine += tempStride;
      srcLine += srcBpl;
    }

    dstLine = dstData + static_cast<ptrdiff_t>(kTop) * dstBpl;
    tempLine = tempArray.data();
    for (int y = kTop; y < height - kBottom; ++y) {
      for (int x = 0; x < width - shift; ++x) {
        float sum = 0.5f;
        float* tmp = tempLine + x;
        for (int j = 0; j < kh; ++j) {
          sum += tmp[static_cast<ptrdiff_t>(j) * tempStride] * vertKernel[j];
        }
        const auto val = static_cast<int>(sum);
        dstLine[kLeft + x] = static_cast<uint8_t>(qBound(0, val, 255));
      }
      tempLine += tempStride;
      dstLine += dstBpl;
    }
  }

  kOrigin.setX(0);
  kOrigin.setY(kCenter.y());
  for (int x = 0; x < kLeft; ++x) {
    srcLine = srcData;
    dstLine = dstData + static_cast<ptrdiff_t>(dstBpl) * kTop;
    kernel.recalcForOrigin(kOrigin);
    for (int y = kTop; y < height - kBottom; ++y) {
      convolveSerial(kernel, dstLine + x, srcLine, srcBpl);
      srcLine += srcBpl;
      dstLine += dstBpl;
    }
    kOrigin.rx() += 1;
  }

  kOrigin.setX(kCenter.x() + 1);
  kOrigin.setY(kCenter.y());
  for (int x = width - kRight; x < width; ++x) {
    srcLine = srcData;
    dstLine = dstData + static_cast<ptrdiff_t>(dstBpl) * kTop;
    kernel.recalcForOrigin(kOrigin);
    for (int y = kTop; y < height - kBottom; ++y) {
      convolveSerial(kernel, dstLine + x, srcLine + (width - kw), srcBpl);
      srcLine += srcBpl;
      dstLine += dstBpl;
    }
    kOrigin.rx() += 1;
  }

  kOrigin.setY(kCenter.y() + 1);
  srcLine = srcData + static_cast<ptrdiff_t>(srcBpl) * (height - kh);
  dstLine = dstData + static_cast<ptrdiff_t>(dstBpl) * (height - kBottom);
  for (int y = height - kBottom; y < height; ++y, dstLine += dstBpl) {
    for (int x = 0; x < kLeft; ++x) {
      kOrigin.setX(x);
      kernel.recalcForOrigin(kOrigin);
      convolveSerial(kernel, dstLine + x, srcLine, srcBpl);
    }
    kOrigin.ry() += 1;
  }

  kOrigin.setX(kCenter.x());
  kOrigin.setY(kCenter.y() + 1);
  srcLine = srcData + static_cast<ptrdiff_t>(srcBpl) * (height - kh);
  dstLine = dstData + static_cast<ptrdiff_t>(dstBpl) * (height - kBottom);
  for (int y = height - kBottom; y < height; ++y, dstLine += dstBpl) {
    kernel.recalcForOrigin(kOrigin);
    for (int x = kLeft; x < width - kRight; ++x) {
      convolveSerial(kernel, dstLine + x, srcLine + (x - kLeft), srcBpl);
    }
    kOrigin.ry() += 1;
  }

  kOrigin.setY(kCenter.y() + 1);
  srcLine = srcData + static_cast<ptrdiff_t>(srcBpl) * (height - kh) + (width - kw);
  dstLine = dstData + static_cast<ptrdiff_t>(dstBpl) * (height - kBottom);
  for (int y = height - kBottom; y < height; ++y, dstLine += dstBpl) {
    kOrigin.setX(kCenter.x() + 1);
    for (int x = width - kRight; x < width; ++x) {
      kernel.recalcForOrigin(kOrigin);
      convolveSerial(kernel, dstLine + x, srcLine, srcBpl);
      kOrigin.rx() += 1;
    }
    kOrigin.ry() += 1;
  }

  dst.setDotsPerMeterX(src.dotsPerMeterX());
  dst.setDotsPerMeterY(src.dotsPerMeterY());
  return dst;
}
}  // namespace

BOOST_AUTO_TEST_SUITE(SavGolFilterTestSuite)

BOOST_AUTO_TEST_CASE(test_central_area_is_rounded) {
  // Degree 0 is a plain mean: 15 / 25 = 0.6 in every 5x5 window, which rounds to 1.
  // The central area and the border areas must round the same way.
  std::vector<int> inp(9 * 9, 0);
  inp[4 * 9 + 4] = 15;

  const QImage result(savGolFilter(makeGrayImage(inp.data(), 9, 9), QSize(5, 5), 0, 0));
  for (int y = 0; y < 9; ++y) {
    for (int x = 0; x < 9; ++x) {
      BOOST_REQUIRE_EQUAL(qGray(result.pixel(x, y)), 1);
    }
  }
}

BOOST_AUTO_TEST_CASE(test_vertical_ramp_is_kept) {
  // A polynomial of degree 1 passes through the filter unchanged, at the borders too.
  std::vector<int> inp(9 * 9);
  for (int y = 0; y < 9; ++y) {
    for (int x = 0; x < 9; ++x) {
      inp[y * 9 + x] = 20 * y;
    }
  }

  const QImage result(savGolFilter(makeGrayImage(inp.data(), 9, 9), QSize(5, 5), 0, 1));
  for (int y = 0; y < 9; ++y) {
    for (int x = 0; x < 9; ++x) {
      BOOST_REQUIRE_LE(std::abs(qGray(result.pixel(x, y)) - 20 * y), 1);
    }
  }
}

BOOST_AUTO_TEST_CASE(test_dpi_preserved_and_kernel_validated) {
  std::vector<int> inp(9 * 9, 100);
  QImage img = makeGrayImage(inp.data(), 9, 9);
  img.setDotsPerMeterX(11811);
  img.setDotsPerMeterY(11811);

  const QImage filtered(savGolFilter(img, QSize(5, 5), 1, 1));
  BOOST_CHECK_EQUAL(filtered.dotsPerMeterX(), 11811);
  BOOST_CHECK_EQUAL(filtered.dotsPerMeterY(), 11811);

  const QImage unsmoothed(savGolFilter(img, QSize(15, 15), 1, 1));
  BOOST_CHECK_EQUAL(unsmoothed.dotsPerMeterX(), 11811);
  BOOST_CHECK_EQUAL(unsmoothed.dotsPerMeterY(), 11811);

  BOOST_CHECK_THROW(SavGolKernel(QSize(5, 5), QPoint(-1, 0), 1, 1), std::invalid_argument);
  BOOST_CHECK_THROW(SavGolKernel(QSize(5, 5), QPoint(5, 2), 1, 1), std::invalid_argument);
  BOOST_CHECK_THROW(SavGolKernel(QSize(5, 5), QPoint(2, 5), 1, 1), std::invalid_argument);

  SavGolKernel kernel(QSize(5, 5), QPoint(2, 2), 1, 1);
  BOOST_CHECK_THROW(kernel.recalcForOrigin(QPoint(0, -1)), std::invalid_argument);
  BOOST_CHECK_THROW(kernel.recalcForOrigin(QPoint(5, 4)), std::invalid_argument);

  // Rank-deficient 3x3 window with horizontal degree 3 (only 3 distinct x coordinates for 4 x-terms).
  BOOST_CHECK_THROW(SavGolKernel(QSize(3, 3), QPoint(1, 1), 3, 0), std::invalid_argument);
}

BOOST_AUTO_TEST_CASE(test_large_and_odd_multithread_matches_serial_reference) {
  struct FilterCase {
    int kw;
    int kh;
    int horDegree;
    int vertDegree;
  };
  const FilterCase cases[] = {
      {5, 5, 3, 3}, {7, 7, 4, 4}, {11, 11, 4, 4}, {11, 11, 2, 2}, {5, 7, 2, 3},
      {4, 6, 1, 2}, {3, 3, 0, 0}, {1, 5, 0, 2},   {5, 1, 2, 0},   {1, 1, 0, 0},
  };
  const QSize sizes[] = {QSize(173, 193), QSize(259, 257)};

  bool sawZero = false;
  bool saw255 = false;
  for (const QSize& sz : sizes) {
    const QImage src = makeDeterministicGray(sz.width(), sz.height(),
                                             static_cast<uint32_t>(0x5A760100u + sz.width() * 31 + sz.height()));
    BOOST_REQUIRE_GT(src.bytesPerLine(), src.width());

    for (const FilterCase& tc : cases) {
      const QSize win(tc.kw, tc.kh);
      BOOST_TEST_INFO_SCOPE("Image " << sz.width() << "x" << sz.height() << ", window " << tc.kw << "x" << tc.kh
                                     << ", degrees " << tc.horDegree << "/" << tc.vertDegree);
      BOOST_REQUIRE_GE((sz.height() - tc.kh + 1) / 32, 4);
      const QImage ref = referenceSavGolFilterSerial(src, win, tc.horDegree, tc.vertDegree);

      QImage out1;
      {
        const ScopedThreadLimit limit1(1);
        out1 = savGolFilter(src, win, tc.horDegree, tc.vertDegree);
      }
      requireGrayImagesIdentical(ref, out1, "Single thread");

      QImage out4;
      {
        const ScopedThreadLimit limit4(4);
        out4 = savGolFilter(src, win, tc.horDegree, tc.vertDegree);
      }
      requireGrayImagesIdentical(ref, out4, "Four threads");

      QImage out4Scoped;
      {
        const ScopedThreadLimit limit4(4);
        const ThreadBudget::TaskScope scope;
        out4Scoped = savGolFilter(src, win, tc.horDegree, tc.vertDegree);
      }
      requireGrayImagesIdentical(ref, out4Scoped, "Four threads in task scope");

      if ((tc.kw == 11) && (tc.kh == 11) && (tc.horDegree == 4)) {
        for (int y = 0; y < out4.height(); ++y) {
          const uchar* line = out4.constScanLine(y);
          for (int x = 0; x < out4.width(); ++x) {
            sawZero = sawZero || (line[x] == 0);
            saw255 = saw255 || (line[x] == 255);
          }
        }
      }
    }

    // Shared QImage input must stay intact and produce identical output.
    const QImage snapshot = src.copy();
    const QImage shared = src;
    const QImage refShared = referenceSavGolFilterSerial(shared, QSize(11, 11), 4, 4);
    QImage outShared;
    {
      const ScopedThreadLimit limit4(4);
      outShared = savGolFilter(shared, QSize(11, 11), 4, 4);
    }
    requireGrayImagesIdentical(snapshot, src, "Shared input");
    requireGrayImagesIdentical(refShared, outShared, "Shared output");

    // Non-grayscale input goes through toGrayscale() before filtering.
    const QImage rgb = makeDeterministicRgb(sz.width(), sz.height(), 0xC0105A76u + sz.width());
    const QImage refRgb = referenceSavGolFilterSerial(rgb, QSize(7, 7), 4, 4);
    QImage outRgb;
    {
      const ScopedThreadLimit limit4(4);
      outRgb = savGolFilter(rgb, QSize(7, 7), 4, 4);
    }
    requireGrayImagesIdentical(refRgb, outRgb, "RGB input");
  }
  BOOST_CHECK(sawZero);
  BOOST_CHECK(saw255);
}

BOOST_AUTO_TEST_CASE(test_small_images_and_slice_boundaries) {
  // Images smaller than or exactly equal to the window size.
  const struct {
    int w;
    int h;
    int kw;
    int kh;
    int deg;
  } exactAndSmaller[] = {
      {4, 4, 5, 5, 3}, {10, 10, 11, 11, 4}, {5, 5, 5, 5, 3}, {13, 1, 5, 1, 0}, {11, 11, 11, 11, 4},
  };
  for (const auto& tc : exactAndSmaller) {
    const QImage src = makeDeterministicGray(tc.w, tc.h, static_cast<uint32_t>(tc.w * 100 + tc.h));
    const QSize win(tc.kw, tc.kh);
    const QImage ref = referenceSavGolFilterSerial(src, win, tc.deg, tc.deg);
    QImage out1;
    QImage out4;
    {
      const ScopedThreadLimit limit1(1);
      out1 = savGolFilter(src, win, tc.deg, tc.deg);
    }
    {
      const ScopedThreadLimit limit4(4);
      out4 = savGolFilter(src, win, tc.deg, tc.deg);
    }
    requireGrayImagesIdentical(ref, out1);
    requireGrayImagesIdentical(ref, out4);
  }

  // Sweep centralHeight across minPerSlice=32 boundaries with odd widths (padding active).
  const int centralHeights[] = {1, 31, 32, 63, 64, 65, 96, 128, 129};
  for (const int w : {13, 17, 37}) {
    for (const int ch : centralHeights) {
      const int h = ch + 6;  // 7x7 window => centralHeight = h - 6.
      const QImage src = makeDeterministicGray(w, h, static_cast<uint32_t>(w * 1000 + h));
      BOOST_REQUIRE_GT(src.bytesPerLine(), src.width());
      const QImage ref = referenceSavGolFilterSerial(src, QSize(7, 7), 4, 4);
      QImage out1;
      QImage out4;
      {
        const ScopedThreadLimit limit1(1);
        out1 = savGolFilter(src, QSize(7, 7), 4, 4);
      }
      {
        const ScopedThreadLimit limit4(4);
        out4 = savGolFilter(src, QSize(7, 7), 4, 4);
      }
      requireGrayImagesIdentical(ref, out1);
      requireGrayImagesIdentical(ref, out4);
    }
  }

  // Even/asymmetric window (kTop != kBottom, kLeft != kRight) crossing slice boundary.
  const QImage asymSrc = makeDeterministicGray(17, 38, 0xA51F3817u);
  const QImage asymRef = referenceSavGolFilterSerial(asymSrc, QSize(4, 6), 1, 2);
  QImage asymOut4;
  {
    const ScopedThreadLimit limit4(4);
    asymOut4 = savGolFilter(asymSrc, QSize(4, 6), 1, 2);
  }
  requireGrayImagesIdentical(asymRef, asymOut4);
}

BOOST_AUTO_TEST_CASE(test_repeated_and_concurrent_batch_execution) {
  const QImage repeatedSrc = makeDeterministicGray(259, 257, 0x5A76BEEFu);
  const QImage repeatedRef = referenceSavGolFilterSerial(repeatedSrc, QSize(11, 11), 4, 4);
  {
    const ScopedThreadLimit limit4(4);
    for (int i = 0; i < 5; ++i) {
      const QImage out = savGolFilter(repeatedSrc, QSize(11, 11), 4, 4);
      requireGrayImagesIdentical(repeatedRef, out);
    }
  }

  // Simulate 4 concurrent batch pages sharing the ThreadBudget.
  struct BatchJob {
    QImage src;
    QSize win;
    int horDeg;
    int vertDeg;
    QImage ref;
    QImage out;
  };
  std::vector<BatchJob> jobs = {
      {makeDeterministicGray(259, 257, 0xB001u), QSize(11, 11), 4, 4, {}, {}},
      {makeDeterministicGray(173, 193, 0xB002u), QSize(7, 7), 4, 4, {}, {}},
      {makeDeterministicGray(195, 221, 0xB003u), QSize(5, 7), 2, 3, {}, {}},
      {makeDeterministicGray(211, 189, 0xB004u), QSize(4, 6), 1, 2, {}, {}},
  };
  for (BatchJob& job : jobs) {
    job.ref = referenceSavGolFilterSerial(job.src, job.win, job.horDeg, job.vertDeg);
  }

  {
    const ScopedThreadLimit limit4(4);
    std::vector<std::thread> workers;
    workers.reserve(jobs.size());
    for (BatchJob& job : jobs) {
      workers.emplace_back([&job] {
        const ThreadBudget::TaskScope scope;
        job.out = savGolFilter(job.src, job.win, job.horDeg, job.vertDeg);
      });
    }
    for (std::thread& worker : workers) {
      worker.join();
    }
  }

  for (const BatchJob& job : jobs) {
    requireGrayImagesIdentical(job.ref, job.out);
  }
}

BOOST_AUTO_TEST_CASE(test_parallel_path_uses_helper_threads, *boost::unit_test::precondition(hasMultipleThreads)) {
  const int targetThreads = std::min(4, ThreadBudget::availableThreads());
  const ScopedThreadLimit limit(targetThreads);
  BOOST_REQUIRE_GE(ThreadBudget::maxThreads(), 2);

  const QImage src = makeDeterministicGray(1024, 1024, 0x7A4A11E1u);
  QImage serialOut;
  {
    const ScopedThreadLimit limit1(1);
    const uint64_t beforeSerial = detail::parallelWorkerSlicesCompleted();
    serialOut = savGolFilter(src, QSize(11, 11), 4, 4);
    BOOST_CHECK_EQUAL(detail::parallelWorkerSlicesCompleted() - beforeSerial, 0u);
  }

  const uint64_t beforeParallel = detail::parallelWorkerSlicesCompleted();
  const QImage parallelOut = savGolFilter(src, QSize(11, 11), 4, 4);
  BOOST_CHECK_GT(detail::parallelWorkerSlicesCompleted() - beforeParallel, 0u);
  requireGrayImagesIdentical(serialOut, parallelOut);
}

BOOST_AUTO_TEST_CASE(test_extreme_degree_overflow_rejected) {
  constexpr int kMaxInt = std::numeric_limits<int>::max();
  const int64_t maxTermsAxis = static_cast<int64_t>(kMaxInt) + 1;
  BOOST_CHECK_EQUAL(sav_gol_detail::calcNumTerms(kMaxInt, 0), maxTermsAxis);
  BOOST_CHECK_EQUAL(sav_gol_detail::calcNumTerms(0, kMaxInt), maxTermsAxis);
  BOOST_CHECK_EQUAL(sav_gol_detail::calcNumTerms(kMaxInt, kMaxInt), maxTermsAxis * maxTermsAxis);

  const QImage img = makeDeterministicGray(9, 9, 0x12345678u);
  const QImage smallImg = makeDeterministicGray(2, 2, 0x87654321u);
  const struct {
    int horDegree;
    int vertDegree;
  } cases[] = {
      {kMaxInt, 0}, {0, kMaxInt},           {kMaxInt, kMaxInt},     {kMaxInt, 1},
      {1, kMaxInt}, {kMaxInt - 1, kMaxInt}, {kMaxInt, kMaxInt - 1}, {kMaxInt - 1, kMaxInt - 1},
  };
  for (const auto& tc : cases) {
    BOOST_TEST_INFO_SCOPE("degrees " << tc.horDegree << "/" << tc.vertDegree);
    BOOST_CHECK_THROW(savGolFilter(img, QSize(5, 5), tc.horDegree, tc.vertDegree), std::invalid_argument);
    BOOST_CHECK_THROW(savGolFilter(smallImg, QSize(5, 5), tc.horDegree, tc.vertDegree), std::invalid_argument);
    BOOST_CHECK_THROW(SavGolKernel(QSize(5, 5), QPoint(2, 2), tc.horDegree, tc.vertDegree), std::invalid_argument);
  }
}

BOOST_AUTO_TEST_CASE(test_asymmetric_degree_bounds) {
  const QImage img = makeDeterministicGray(12, 12, 0x5A76A51Du);
  const QImage tinyImg = makeDeterministicGray(1, 1, 0x00010001u);

  const struct {
    int kw;
    int kh;
    int horDegree;
    int vertDegree;
  } invalidCases[] = {
      {1, 5, 1, 0}, {5, 1, 0, 1}, {2, 5, 2, 0}, {5, 2, 0, 2}, {3, 3, 3, 0}, {3, 3, 0, 3}, {2, 6, 2, 1}, {6, 2, 1, 2},
  };
  for (const auto& tc : invalidCases) {
    const QSize win(tc.kw, tc.kh);
    BOOST_TEST_INFO_SCOPE("invalid window " << tc.kw << "x" << tc.kh << ", degrees " << tc.horDegree << "/"
                                            << tc.vertDegree);
    BOOST_CHECK_THROW(savGolFilter(img, win, tc.horDegree, tc.vertDegree), std::invalid_argument);
    BOOST_CHECK_THROW(savGolFilter(tinyImg, win, tc.horDegree, tc.vertDegree), std::invalid_argument);
    BOOST_CHECK_THROW(SavGolKernel(win, QPoint(0, 0), tc.horDegree, tc.vertDegree), std::invalid_argument);
  }

  // Boundary valid configurations where each degree reaches size - 1 on its axis.
  const struct {
    int kw;
    int kh;
    int horDegree;
    int vertDegree;
  } validCases[] = {
      {1, 5, 0, 4}, {5, 1, 4, 0}, {2, 4, 1, 3}, {4, 2, 3, 1}, {1, 1, 0, 0},
  };
  for (const auto& tc : validCases) {
    const QSize win(tc.kw, tc.kh);
    BOOST_TEST_INFO_SCOPE("valid window " << tc.kw << "x" << tc.kh << ", degrees " << tc.horDegree << "/"
                                          << tc.vertDegree);
    const QImage ref = referenceSavGolFilterSerial(img, win, tc.horDegree, tc.vertDegree);
    const QImage out = savGolFilter(img, win, tc.horDegree, tc.vertDegree);
    requireGrayImagesIdentical(ref, out);
  }

  // Valid configuration on an image smaller than the window still returns the grayscale input unchanged.
  requireGrayImagesIdentical(tinyImg, savGolFilter(tinyImg, QSize(1, 5), 0, 4));
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace tests
}  // namespace imageproc
