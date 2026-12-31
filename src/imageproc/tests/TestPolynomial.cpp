// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <BinaryImage.h>
#include <GrayImage.h>
#include <PolynomialLine.h>
#include <PolynomialSurface.h>
#include <ThreadBudget.h>

#include <QSize>
#include <boost/test/unit_test.hpp>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <random>
#include <vector>

namespace imageproc {
namespace tests {
namespace {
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

GrayImage makeDeterministicSurfaceInput(const int width, const int height, const uint32_t seed) {
  GrayImage img(QSize(width, height));
  std::mt19937 rng(seed);
  for (int y = 0; y < height; ++y) {
    uint8_t* line = img.data() + static_cast<std::ptrdiff_t>(y) * img.stride();
    for (int x = 0; x < width; ++x) {
      const int grad = (x * 110) / std::max(width - 1, 1) + (y * 90) / std::max(height - 1, 1);
      const int noise = static_cast<int>(rng() % 55u);
      line[x] = static_cast<uint8_t>(std::clamp(grad + noise, 0, 255));
    }
  }
  return img;
}

BinaryImage makeDeterministicMask(const int width, const int height) {
  BinaryImage mask(width, height, WHITE);
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      // Structured pattern crossing 32-bit word boundaries.
      if (((x + y) % 3 != 0) && ((x % 37) != 31)) {
        mask.setPixel(x, y, BLACK);
      }
    }
  }
  return mask;
}

void requireGrayActiveBytesIdentical(const GrayImage& a, const GrayImage& b) {
  BOOST_REQUIRE(a.size() == b.size());
  BOOST_REQUIRE_EQUAL(a.dotsPerMeterX(), b.dotsPerMeterX());
  BOOST_REQUIRE_EQUAL(a.dotsPerMeterY(), b.dotsPerMeterY());
  for (int y = 0; y < a.height(); ++y) {
    const uint8_t* lineA = a.data() + static_cast<std::ptrdiff_t>(y) * a.stride();
    const uint8_t* lineB = b.data() + static_cast<std::ptrdiff_t>(y) * b.stride();
    BOOST_REQUIRE_EQUAL(std::memcmp(lineA, lineB, static_cast<std::size_t>(a.width())), 0);
  }
}
}  // namespace

BOOST_AUTO_TEST_SUITE(PolynomialTestSuite)

BOOST_AUTO_TEST_CASE(test_polynomial_line_fit_and_nan_fallback) {
  const std::vector<uint8_t> linear{10, 30, 50, 70, 90};
  const PolynomialLine poly(1, linear.data(), static_cast<int>(linear.size()), 1);
  std::vector<uint8_t> fitted(5, 0);
  poly.output(fitted.data(), static_cast<int>(fitted.size()), 1);
  for (size_t i = 0; i < linear.size(); ++i) {
    BOOST_CHECK_EQUAL(fitted[i], linear[i]);
  }

  // Non-finite input triggers LinearSolver runtime_error and falls back to the mean of finite values.
  const double qnan = std::numeric_limits<double>::quiet_NaN();
  const double inf = std::numeric_limits<double>::infinity();
  const std::vector<double> noisy{100.0, qnan, 200.0};
  const PolynomialLine fallbackPoly(2, noisy.data(), static_cast<int>(noisy.size()), 1);
  std::vector<uint8_t> out(3, 0);
  fallbackPoly.output(out.data(), static_cast<int>(out.size()), 1);
  BOOST_CHECK_EQUAL(out[0], 150);
  BOOST_CHECK_EQUAL(out[1], 150);
  BOOST_CHECK_EQUAL(out[2], 150);

  // Non-finite inputs keep RoundAndClipPostProcessor bounded without UB.
  const std::vector<double> badOut{qnan, inf, -inf};
  const PolynomialLine nanCheck(0, badOut.data(), 1, 1);
  std::vector<uint8_t> nanOut(1, 42);
  nanCheck.output(nanOut.data(), 1, 1);
  BOOST_CHECK_EQUAL(nanOut[0], 0);

  const std::vector<double> extremeOut{-1e20, 1e20};
  const PolynomialLine clippedPoly(1, extremeOut.data(), static_cast<int>(extremeOut.size()), 1);
  std::vector<uint8_t> clippedOut(2, 128);
  clippedPoly.output(clippedOut.data(), 2, 1);
  BOOST_CHECK_EQUAL(clippedOut[0], 0);
  BOOST_CHECK_EQUAL(clippedOut[1], 255);
}

BOOST_AUTO_TEST_CASE(test_polynomial_surface_unmasked_masked_and_empty) {
  GrayImage src(QSize(16, 16));
  for (int y = 0; y < 16; ++y) {
    uint8_t* line = src.data() + y * src.stride();
    for (int x = 0; x < 16; ++x) {
      line[x] = static_cast<uint8_t>(100 + x * 4 + y * 2);
    }
  }

  const PolynomialSurface surf(2, 2, src);
  const GrayImage rendered = surf.render(QSize(16, 16));
  BOOST_REQUIRE(rendered.size() == QSize(16, 16));
  for (int y = 0; y < 16; ++y) {
    for (int x = 0; x < 16; ++x) {
      const int diff = std::abs(static_cast<int>(rendered.data()[y * rendered.stride() + x])
                                - static_cast<int>(src.data()[y * src.stride() + x]));
      BOOST_CHECK_LE(diff, 2);
    }
  }

  BinaryImage halfMask(16, 16, WHITE);
  halfMask.fill(QRect(0, 0, 16, 8), BLACK);
  const PolynomialSurface masked(1, 1, src, halfMask);
  const GrayImage maskedOut = masked.render(QSize(16, 16));
  BOOST_CHECK_CLOSE(static_cast<double>(maskedOut.data()[0]), 100.0, 2.5);

  const BinaryImage emptyMask(16, 16, WHITE);
  const PolynomialSurface emptySurf(2, 2, src, emptyMask);
  BOOST_CHECK(emptySurf.render(QSize(8, 8)).size() == QSize(8, 8));
  BOOST_CHECK(surf.render(QSize(0, 8)).isNull());
}

BOOST_AUTO_TEST_CASE(test_surface_mask_across_word_boundary) {
  GrayImage src(QSize(37, 5));
  src.fill(27);
  BinaryImage mask(src.width(), src.height(), WHITE);
  mask.fill(QRect(31, 0, 4, 5), BLACK);
  for (int y = 0; y < src.height(); ++y) {
    for (int x = 31; x < 35; ++x) {
      src.data()[y * src.stride() + x] = 180;
    }
  }
  BOOST_CHECK_EQUAL(PolynomialSurface(0, 0, src, mask).render(QSize(1, 1)).data()[0], 180);
  const BinaryImage full(src.width(), src.height(), BLACK);
  BOOST_CHECK(PolynomialSurface(3, 2, src).render(src.size()) == PolynomialSurface(3, 2, src, full).render(src.size()));
}

BOOST_AUTO_TEST_CASE(test_polynomial_surface_render_multithread_identity) {
  const GrayImage src = makeDeterministicSurfaceInput(131, 137, 0x5011A051u);
  BOOST_REQUIRE_GT(src.stride(), src.width());
  const BinaryImage mask = makeDeterministicMask(src.width(), src.height());

  // Render target with odd width (row padding active) and height >= 4 * 32 so 4 threads split into 4 slices.
  const QSize targetSize(259, 193);
  BOOST_REQUIRE_GE(targetSize.height() / 32, 4);

  struct DegreeCase {
    int horDegree;
    int vertDegree;
    bool masked;
  };
  const DegreeCase cases[] = {
      {0, 0, false}, {1, 1, false}, {3, 2, false}, {8, 5, false}, {3, 2, true}, {8, 5, true},
  };

  for (const auto& tc : cases) {
    const PolynomialSurface surf = tc.masked ? PolynomialSurface(tc.horDegree, tc.vertDegree, src, mask)
                                             : PolynomialSurface(tc.horDegree, tc.vertDegree, src);

    GrayImage out1;
    {
      ScopedThreadLimit limit1(1);
      out1 = surf.render(targetSize);
    }
    BOOST_REQUIRE_GT(out1.stride(), out1.width());

    GrayImage out4;
    {
      ScopedThreadLimit limit4(4);
      out4 = surf.render(targetSize);
    }
    requireGrayActiveBytesIdentical(out1, out4);

    GrayImage out4Scoped;
    {
      ScopedThreadLimit limit4(4);
      ThreadBudget::TaskScope scope;
      out4Scoped = surf.render(targetSize);
    }
    requireGrayActiveBytesIdentical(out1, out4Scoped);
  }

  // Extrapolating masked steep ramp to exercise clamping to both 0 and 255.
  GrayImage steepSrc(QSize(64, 64));
  steepSrc.fill(128);
  BinaryImage steepMask(64, 64, WHITE);
  for (int y = 20; y < 44; ++y) {
    uint8_t* line = steepSrc.data() + static_cast<std::ptrdiff_t>(y) * steepSrc.stride();
    for (int x = 20; x < 44; ++x) {
      steepMask.setPixel(x, y, BLACK);
      line[x] = static_cast<uint8_t>(std::clamp((x - 20) * 10 + (y - 20) * 10, 0, 255));
    }
  }
  const PolynomialSurface steepSurf(2, 2, steepSrc, steepMask);
  GrayImage steep1;
  GrayImage steep4;
  {
    ScopedThreadLimit limit1(1);
    steep1 = steepSurf.render(targetSize);
  }
  {
    ScopedThreadLimit limit4(4);
    steep4 = steepSurf.render(targetSize);
  }
  requireGrayActiveBytesIdentical(steep1, steep4);
  bool sawZero = false;
  bool saw255 = false;
  for (int y = 0; y < steep4.height(); ++y) {
    const uint8_t* line = steep4.data() + static_cast<std::ptrdiff_t>(y) * steep4.stride();
    for (int x = 0; x < steep4.width(); ++x) {
      sawZero = sawZero || (line[x] == 0);
      saw255 = saw255 || (line[x] == 255);
    }
  }
  BOOST_CHECK(sawZero);
  BOOST_CHECK(saw255);

  // Constant boundary surfaces (0 via empty mask, 255 via uniform white) with 4 threads.
  {
    ScopedThreadLimit limit4(4);
    const BinaryImage emptyMask(src.width(), src.height(), WHITE);
    const GrayImage zeroOut = PolynomialSurface(2, 2, src, emptyMask).render(targetSize);
    for (int y = 0; y < zeroOut.height(); ++y) {
      const uint8_t* line = zeroOut.data() + static_cast<std::ptrdiff_t>(y) * zeroOut.stride();
      for (int x = 0; x < zeroOut.width(); ++x) {
        BOOST_REQUIRE_EQUAL(line[x], 0);
      }
    }

    GrayImage whiteSrc(QSize(16, 16));
    whiteSrc.fill(255);
    const GrayImage whiteOut = PolynomialSurface(0, 0, whiteSrc).render(targetSize);
    for (int y = 0; y < whiteOut.height(); ++y) {
      const uint8_t* line = whiteOut.data() + static_cast<std::ptrdiff_t>(y) * whiteOut.stride();
      for (int x = 0; x < whiteOut.width(); ++x) {
        BOOST_REQUIRE_EQUAL(line[x], 255);
      }
    }
  }
}

BOOST_AUTO_TEST_CASE(test_polynomial_surface_render_small_and_odd_sizes) {
  const GrayImage src = makeDeterministicSurfaceInput(43, 47, 0x5011B052u);
  const PolynomialSurface surf32(3, 2, src);
  const PolynomialSurface surf85(8, 5, src);

  const int widths[] = {1, 3, 17, 131};
  const int heights[] = {1, 31, 32, 63, 64, 65};

  for (const int w : widths) {
    for (const int h : heights) {
      const QSize sz(w, h);
      for (const PolynomialSurface* s : {&surf32, &surf85}) {
        GrayImage out1;
        GrayImage out4;
        {
          ScopedThreadLimit limit1(1);
          out1 = s->render(sz);
        }
        {
          ScopedThreadLimit limit4(4);
          out4 = s->render(sz);
        }
        if ((w % 4) != 0) {
          BOOST_REQUIRE_GT(out1.stride(), out1.width());
        }
        requireGrayActiveBytesIdentical(out1, out4);
      }
    }
  }

  ScopedThreadLimit limit4(4);
  BOOST_CHECK(surf32.render(QSize(0, 0)).isNull());
  BOOST_CHECK(surf32.render(QSize(0, 100)).isNull());
  BOOST_CHECK(surf32.render(QSize(100, 0)).isNull());
}

BOOST_AUTO_TEST_CASE(test_polynomial_line_strided_and_offset_access) {
  struct CustomPostProcessor {
    int16_t operator()(const double val) const { return static_cast<int16_t>(std::lround(val * 3.0 - 11.0)); }
  };

  auto checkAllSentinels = [](const auto& buf, const int width, const int height, const int stride, const int activeCol,
                              const auto sentinel) {
    for (int y = 0; y < height; ++y) {
      for (int x = 0; x < stride; ++x) {
        if (x != activeCol) {
          BOOST_REQUIRE_MESSAGE(buf[static_cast<std::size_t>(y) * stride + x] == sentinel,
                                "sentinel modified at (" << x << ", " << y << ") for activeCol " << activeCol
                                                         << ", width " << width << ", stride " << stride);
        }
      }
    }
  };

  const int sizes[] = {1, 2, 5, 13};
  const int degrees[] = {0, 1, 2, 4};
  constexpr int kCols = 4;
  constexpr uint8_t kByteSentinel = 0xA5;
  constexpr double kDblSentinel = -999.25;
  constexpr int16_t kCustomSentinel = -12345;
  const CustomPostProcessor customPp{};

  for (const int n : sizes) {
    std::vector<uint8_t> packedBytes(static_cast<std::size_t>(n));
    std::vector<double> packedDbls(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
      packedBytes[static_cast<std::size_t>(i)] = static_cast<uint8_t>((i * 41 + i * i * 7 + 19) & 0xff);
      packedDbls[static_cast<std::size_t>(i)] = 12.25 + i * 7.5 - (i % 3) * 19.125;
    }

    for (const int degree : degrees) {
      const PolynomialLine refBytePoly(degree, packedBytes.data(), n, 1);
      std::vector<uint8_t> refByteOut(static_cast<std::size_t>(n), kByteSentinel);
      refBytePoly.output(refByteOut.data(), n, 1);

      std::vector<int16_t> refCustomOut(static_cast<std::size_t>(n), kCustomSentinel);
      refBytePoly.output(refCustomOut.data(), n, 1, customPp);

      const PolynomialLine refDblPoly(degree, packedDbls.data(), n, 1);
      std::vector<double> refDblOut(static_cast<std::size_t>(n), kDblSentinel);
      refDblPoly.output(refDblOut.data(), n, 1);

      // Minimal (stride == kCols) and padded (stride == kCols + 5) column buffers.
      for (const int extraPad : {0, 5}) {
        const int stride = kCols + extraPad;
        const auto total = static_cast<std::size_t>(n) * static_cast<std::size_t>(stride);
        for (int col = 0; col < kCols; ++col) {
          std::vector<uint8_t> byteSrc(total, kByteSentinel);
          std::vector<double> dblSrc(total, kDblSentinel);
          for (int y = 0; y < n; ++y) {
            const auto idx = static_cast<std::size_t>(y) * stride + col;
            byteSrc[idx] = packedBytes[static_cast<std::size_t>(y)];
            dblSrc[idx] = packedDbls[static_cast<std::size_t>(y)];
          }

          const PolynomialLine colBytePoly(degree, byteSrc.data() + col, n, stride);
          std::vector<uint8_t> outByteRow(static_cast<std::size_t>(n), kByteSentinel);
          colBytePoly.output(outByteRow.data(), n, 1);
          BOOST_CHECK(std::memcmp(outByteRow.data(), refByteOut.data(), outByteRow.size()) == 0);

          std::vector<uint8_t> byteDst(total, kByteSentinel);
          colBytePoly.output(byteDst.data() + col, n, stride);
          checkAllSentinels(byteDst, kCols, n, stride, col, kByteSentinel);
          for (int y = 0; y < n; ++y) {
            BOOST_CHECK_EQUAL(byteDst[static_cast<std::size_t>(y) * stride + col],
                              refByteOut[static_cast<std::size_t>(y)]);
          }

          std::vector<int16_t> customDst(total, kCustomSentinel);
          colBytePoly.output(customDst.data() + col, n, stride, customPp);
          checkAllSentinels(customDst, kCols, n, stride, col, kCustomSentinel);
          for (int y = 0; y < n; ++y) {
            BOOST_CHECK_EQUAL(customDst[static_cast<std::size_t>(y) * stride + col],
                              refCustomOut[static_cast<std::size_t>(y)]);
          }

          const PolynomialLine colDblPoly(degree, dblSrc.data() + col, n, stride);
          std::vector<double> dblDst(total, kDblSentinel);
          colDblPoly.output(dblDst.data() + col, n, stride);
          checkAllSentinels(dblDst, kCols, n, stride, col, kDblSentinel);
          for (int y = 0; y < n; ++y) {
            const double got = dblDst[static_cast<std::size_t>(y) * stride + col];
            const double expected = refDblOut[static_cast<std::size_t>(y)];
            BOOST_CHECK(std::memcmp(&got, &expected, sizeof(double)) == 0);
          }
        }
      }

      // Reverse traversal (step == -1) on minimal buffer.
      std::vector<uint8_t> revByteSrc(static_cast<std::size_t>(n));
      std::vector<double> revDblSrc(static_cast<std::size_t>(n));
      for (int i = 0; i < n; ++i) {
        revByteSrc[static_cast<std::size_t>(n - 1 - i)] = packedBytes[static_cast<std::size_t>(i)];
        revDblSrc[static_cast<std::size_t>(n - 1 - i)] = packedDbls[static_cast<std::size_t>(i)];
      }
      const PolynomialLine revBytePoly(degree, revByteSrc.data() + (n - 1), n, -1);
      std::vector<uint8_t> revByteDst(static_cast<std::size_t>(n), kByteSentinel);
      revBytePoly.output(revByteDst.data() + (n - 1), n, -1);
      for (int i = 0; i < n; ++i) {
        BOOST_CHECK_EQUAL(revByteDst[static_cast<std::size_t>(n - 1 - i)], refByteOut[static_cast<std::size_t>(i)]);
      }
      const PolynomialLine revDblPoly(degree, revDblSrc.data() + (n - 1), n, -1);
      std::vector<double> revDblDst(static_cast<std::size_t>(n), kDblSentinel);
      revDblPoly.output(revDblDst.data() + (n - 1), n, -1);
      for (int i = 0; i < n; ++i) {
        const double got = revDblDst[static_cast<std::size_t>(n - 1 - i)];
        const double expected = refDblOut[static_cast<std::size_t>(i)];
        BOOST_CHECK(std::memcmp(&got, &expected, sizeof(double)) == 0);
      }

      // Rescaled output into minimal and padded offset columns.
      for (const int outLen : {1, 9}) {
        std::vector<uint8_t> refScaled(static_cast<std::size_t>(outLen), kByteSentinel);
        refBytePoly.output(refScaled.data(), outLen, 1);
        for (const int extraPad : {0, 5}) {
          const int stride = 3 + extraPad;
          const int col = 2;
          std::vector<uint8_t> scaledDst(static_cast<std::size_t>(outLen) * stride, kByteSentinel);
          refBytePoly.output(scaledDst.data() + col, outLen, stride);
          checkAllSentinels(scaledDst, 3, outLen, stride, col, kByteSentinel);
          for (int y = 0; y < outLen; ++y) {
            BOOST_CHECK_EQUAL(scaledDst[static_cast<std::size_t>(y) * stride + col],
                              refScaled[static_cast<std::size_t>(y)]);
          }
        }
      }
    }
  }

  // Single-element steps (0 and 4) at an offset inside a 2-element buffer, plus numValues == 0 in output().
  {
    const std::vector<uint8_t> twoBytes{kByteSentinel, 73};
    for (const int step : {0, 4}) {
      const PolynomialLine singlePoly(0, twoBytes.data() + 1, 1, step);
      std::vector<uint8_t> out(2, kByteSentinel);
      singlePoly.output(out.data() + 1, 1, step);
      BOOST_CHECK_EQUAL(out[0], kByteSentinel);
      BOOST_CHECK_EQUAL(out[1], 73);
      out[1] = kByteSentinel;
      singlePoly.output(out.data() + 1, 0, step);
      BOOST_CHECK_EQUAL(out[0], kByteSentinel);
      BOOST_CHECK_EQUAL(out[1], kByteSentinel);
    }
  }
}

BOOST_AUTO_TEST_CASE(test_polynomial_surface_render_widths_and_degrees) {
  const GrayImage src = makeDeterministicSurfaceInput(64, 48, 0xC0FFEEu);
  const int widths[] = {1, 3, 7, 8, 9, 15, 16, 17, 63, 137};
  const std::pair<int, int> degrees[] = {
      {0, 0}, {1, 0}, {0, 1}, {1, 1}, {2, 2}, {3, 3}, {4, 4}, {7, 2}, {8, 5},
  };
  for (const auto& [hDeg, vDeg] : degrees) {
    const PolynomialSurface surface(hDeg, vDeg, src);
    GrayImage refWide;
    {
      ScopedThreadLimit limit1(1);
      refWide = surface.render(QSize(137, 19));
    }
    for (const int w : widths) {
      const QSize sz(w, 19);
      GrayImage out1;
      GrayImage out4;
      {
        ScopedThreadLimit limit1(1);
        out1 = surface.render(sz);
      }
      {
        ScopedThreadLimit limit4(4);
        out4 = surface.render(sz);
      }
      requireGrayActiveBytesIdentical(out1, out4);
      // Endpoints x = 0 and x = w - 1 evaluate xAdjusted = 0.0 and 1.0 regardless of width >= 2.
      if (w >= 2) {
        for (int y = 0; y < 19; ++y) {
          const uint8_t* refLine = refWide.data() + static_cast<std::ptrdiff_t>(y) * refWide.stride();
          const uint8_t* outLine = out1.data() + static_cast<std::ptrdiff_t>(y) * out1.stride();
          BOOST_CHECK_EQUAL(outLine[0], refLine[0]);
          BOOST_CHECK_EQUAL(outLine[w - 1], refLine[136]);
        }
      }
    }
  }
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace tests
}  // namespace imageproc
