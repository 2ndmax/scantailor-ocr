// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_IMAGEPROC_LOCALWINDOW_H_
#define SCANTAILOR_IMAGEPROC_LOCALWINDOW_H_

#include <QRect>
#include <QSize>
#include <algorithm>
#include <cassert>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <utility>
#include <variant>

#include "IntegralImage.h"
#include "ParallelFor.h"

namespace imageproc {
/**
 * \brief The neighbourhood of a pixel that a local binarization method looks at.
 *
 * The two kinds of window differ for even sizes. They are kept apart on purpose: making them
 * the same would change the results of the methods.
 */
class LocalWindow {
 public:
  /**
   * The window of the classic methods. With an even size, it reaches one pixel further to the
   * left and to the top than to the right and to the bottom, the pixel included.
   */
  static LocalWindow ofSize(const QSize& size) {
    if (size.isEmpty()) {
      throw std::invalid_argument("LocalWindow::ofSize: window size must not be empty");
    }
    const int toLeft = size.width() >> 1;
    const int toTop = size.height() >> 1;
    return LocalWindow(toLeft, size.width() - toLeft, toTop, size.height() - toTop);
  }

  /** The window of the methods from ScanTailor Experimental: always 2 * radius + 1, centred. */
  static LocalWindow ofRadius(const int radius) {
    if (radius < 0) {
      throw std::invalid_argument("LocalWindow::ofRadius: radius must not be negative");
    }
    return LocalWindow(radius, radius + 1, radius, radius + 1);
  }

  int left(const int x) const { return std::max(0, x - m_toLeft); }

  int right(const int x, const int imageWidth) const { return std::min(imageWidth, x + m_toRight); }  // exclusive

  int top(const int y) const { return std::max(0, y - m_toTop); }

  int bottom(const int y, const int imageHeight) const { return std::min(imageHeight, y + m_toBottom); }  // exclusive

  int toLeft() const { return m_toLeft; }

  int toRight() const { return m_toRight; }

  int toTop() const { return m_toTop; }

  int toBottom() const { return m_toBottom; }

  /** The most pixels the window can cover in an image of this size. */
  int64_t largestArea(const int imageWidth, const int imageHeight) const {
    const int64_t width = std::min<int64_t>(imageWidth, int64_t(m_toLeft) + m_toRight);
    const int64_t height = std::min<int64_t>(imageHeight, int64_t(m_toTop) + m_toBottom);
    return width * height;
  }

 private:
  LocalWindow(const int toLeft, const int toRight, const int toTop, const int toBottom)
      : m_toLeft(toLeft), m_toRight(toRight), m_toTop(toTop), m_toBottom(toBottom) {}

  int m_toLeft;
  int m_toRight;
  int m_toTop;
  int m_toBottom;
};

// The most white pixels whose sum still fits 32 bits.
constexpr int64_t MAX_AREA_FOR_32_BITS = std::numeric_limits<uint32_t>::max() / 255;

namespace local_window_detail {
// Calls visit(x, windowRect, windowArea) for every pixel, row by row, and endOfRow() after each row.
template <std::invocable<int, QRect, int> Visit, std::invocable EndOfRow>
void forEachWindow(const LocalWindow& window, const int w, const int h, Visit visit, EndOfRow endOfRow) {
  for (int y = 0; y < h; ++y) {
    const int top = window.top(y);
    const int bottom = window.bottom(y, h);
    for (int x = 0; x < w; ++x) {
      const int left = window.left(x);
      const int right = window.right(x, w);
      const int area = (bottom - top) * (right - left);
      assert(area > 0);  // because the window and the image are not empty
      visit(x, QRect(left, top, right - left, bottom - top), area);
    }
    endOfRow();
  }
}

template <typename SumT>
inline SumT rowWindowSum(const SumT* const topRow, const SumT* const bottomRow, const int left, const int right) {
  SumT sum = bottomRow[right];
  sum -= topRow[right];
  sum += topRow[left];
  sum -= bottomRow[left];
  return sum;
}

template <typename SumT, typename Formula>
void visitMeanRow(const LocalWindow& window,
                  const int width,
                  const int height,
                  const IntegralImage<SumT>& sums,
                  const int y,
                  Formula&& formula) {
  const int top = window.top(y);
  const int bottom = window.bottom(y, height);
  const int rowHeight = bottom - top;
  const SumT* const topRow = sums.row(top);
  const SumT* const bottomRow = sums.row(bottom);
  const int toLeft = window.toLeft();
  const int toRight = window.toRight();
  const int leftEnd = std::min(width, toLeft);
  const int rightBegin = std::clamp(width - toRight + 1, leftEnd, width);

  for (int x = 0; x < leftEnd; ++x) {
    const int right = std::min(width, x + toRight);
    const double rArea = 1.0 / (rowHeight * right);
    formula(x, static_cast<double>(rowWindowSum(topRow, bottomRow, 0, right)) * rArea);
  }
  if (leftEnd < rightBegin) {
    const double rArea = 1.0 / (rowHeight * (toLeft + toRight));
    for (int x = leftEnd; x < rightBegin; ++x) {
      formula(x, static_cast<double>(rowWindowSum(topRow, bottomRow, x - toLeft, x + toRight)) * rArea);
    }
  }
  for (int x = rightBegin; x < width; ++x) {
    const int left = x - toLeft;
    const double rArea = 1.0 / (rowHeight * (width - left));
    formula(x, static_cast<double>(rowWindowSum(topRow, bottomRow, left, width)) * rArea);
  }
}

template <typename SumT, typename Formula>
void visitDeviationRow(const LocalWindow& window,
                       const int width,
                       const int height,
                       const IntegralImage<SumT>& sums,
                       const IntegralImage<uint64_t>& squareSums,
                       const int y,
                       Formula&& formula) {
  const int top = window.top(y);
  const int bottom = window.bottom(y, height);
  const int rowHeight = bottom - top;
  const SumT* const topSum = sums.row(top);
  const SumT* const bottomSum = sums.row(bottom);
  const uint64_t* const topSq = squareSums.row(top);
  const uint64_t* const bottomSq = squareSums.row(bottom);
  const int toLeft = window.toLeft();
  const int toRight = window.toRight();
  const int leftEnd = std::min(width, toLeft);
  const int rightBegin = std::clamp(width - toRight + 1, leftEnd, width);

  const auto eval = [&](const int x, const int left, const int right, const double rArea) {
    const double windowSum = static_cast<double>(rowWindowSum(topSum, bottomSum, left, right));
    const double windowSquareSum = static_cast<double>(rowWindowSum(topSq, bottomSq, left, right));
    const double mean = windowSum * rArea;
    const double squareMean = windowSquareSum * rArea;
    const double variance = squareMean - mean * mean;
    formula(x, mean, std::sqrt(std::fabs(variance)));
  };

  for (int x = 0; x < leftEnd; ++x) {
    const int right = std::min(width, x + toRight);
    eval(x, 0, right, 1.0 / (rowHeight * right));
  }
  if (leftEnd < rightBegin) {
    const double rArea = 1.0 / (rowHeight * (toLeft + toRight));
    for (int x = leftEnd; x < rightBegin; ++x) {
      eval(x, x - toLeft, x + toRight, rArea);
    }
  }
  for (int x = rightBegin; x < width; ++x) {
    const int left = x - toLeft;
    eval(x, left, width, 1.0 / (rowHeight * (width - left)));
  }
}

/**
 * \brief The sums of the gray levels of an image, for the windows of one LocalWindow.
 *
 * The sum of a window is right as long as it fits, even when the sum of the whole image wraps around.
 * So 32 bits do for all but absurdly large windows, and 64 bits, which would double the memory taken
 * for every page, are used only for those. The sum of a window is the same number either way.
 */
class GrayLevelSums {
 public:
  GrayLevelSums(const LocalWindow& window, const int width, const int height)
      : m_sums(makeSums(window, width, height)) {}

  void pushRow(const uint8_t* grayLine) {
    uint64_t rowSum = 0;
    std::visit([grayLine, &rowSum](auto& sums) { sums.pushRowBytes(grayLine, rowSum); }, m_sums);
    m_totalSum += rowSum;
  }

  double sum(const QRect& rect) const {
    return std::visit([&rect](const auto& sums) { return static_cast<double>(sums.sum(rect)); }, m_sums);
  }

  uint64_t totalSum() const { return m_totalSum; }

  template <typename Fn>
  decltype(auto) visit(Fn&& fn) const {
    return std::visit(std::forward<Fn>(fn), m_sums);
  }

 private:
  using Sums = std::variant<IntegralImage<uint32_t>, IntegralImage<uint64_t>>;

  static Sums makeSums(const LocalWindow& window, const int width, const int height) {
    if (window.largestArea(width, height) > MAX_AREA_FOR_32_BITS) {
      return Sums(std::in_place_type<IntegralImage<uint64_t>>, width, height);
    }
    return Sums(std::in_place_type<IntegralImage<uint32_t>>, width, height);
  }

  uint64_t m_totalSum = 0;
  Sums m_sums;
};
}  // namespace local_window_detail

/**
 * \brief Provides the mean gray level of the window around every pixel of a gray image.
 *
 * Results of the binarization methods depend on the exact floating point calculation here: the
 * order of the operations and the integer types must not change.
 */
class GrayWindowMeans {
 public:
  GrayWindowMeans(const uint8_t* grayLine,
                  const qsizetype bytesPerLine,
                  const int width,
                  const int height,
                  const LocalWindow& window)
      : m_window(window), m_width(width), m_height(height), m_sums(window, width, height) {
    for (int y = 0; y < height; ++y) {
      m_sums.pushRow(grayLine);
      grayLine += bytesPerLine;
    }
  }

  uint64_t totalGraySum() const { return m_sums.totalSum(); }

  /**
   * Calls formula(x, mean) for every pixel, row by row, and endOfRow() after each row.
   */
  template <typename Formula, typename EndOfRow>
  void forEachPixel(Formula formula, EndOfRow endOfRow) const {
    if ((m_width <= 0) || (m_height <= 0)) {
      return;
    }
    m_sums.visit([&](const auto& sums) {
      for (int y = 0; y < m_height; ++y) {
        local_window_detail::visitMeanRow(m_window, m_width, m_height, sums, y, formula);
        endOfRow();
      }
    });
  }

  /**
   * Calls onRow(y, visitRow) in parallel across rows, where visitRow(formula) invokes formula(x, mean)
   * for every pixel in row y.
   */
  template <typename OnRow>
  void forEachRowParallel(const OnRow& onRow) const {
    if ((m_width <= 0) || (m_height <= 0)) {
      return;
    }
    m_sums.visit([&](const auto& sums) {
      parallelFor(m_height, [&](const int yBegin, const int yEnd) {
        for (int y = yBegin; y < yEnd; ++y) {
          onRow(y, [&](auto&& formula) {
            local_window_detail::visitMeanRow(m_window, m_width, m_height, sums, y, formula);
          });
        }
      });
    });
  }

  /**
   * Calls body(yBegin, yEnd, sums) for parallel row ranges with direct read access to the integral image.
   */
  template <typename Body>
  void forEachRowRangeParallel(const Body& body) const {
    if ((m_width <= 0) || (m_height <= 0)) {
      return;
    }
    m_sums.visit([&](const auto& sums) {
      parallelFor(m_height, [&](const int yBegin, const int yEnd) { body(yBegin, yEnd, sums); });
    });
  }

  const LocalWindow& window() const { return m_window; }

  int width() const { return m_width; }

  int height() const { return m_height; }

 private:
  LocalWindow m_window;
  int m_width;
  int m_height;
  local_window_detail::GrayLevelSums m_sums;
};

/**
 * \brief Provides mean and standard deviation of the window around every pixel of a gray image.
 *
 * See the note on the calculation at GrayWindowMeans.
 */
class GrayWindowDeviations {
 public:
  GrayWindowDeviations(const uint8_t* grayLine,
                       const qsizetype bytesPerLine,
                       const int width,
                       const int height,
                       const LocalWindow& window)
      : m_window(window), m_width(width), m_height(height), m_sums(window, width, height), m_squareSums(width, height) {
    for (int y = 0; y < height; ++y) {
      m_sums.pushRow(grayLine);
      m_squareSums.pushRow([&](const int x) -> uint64_t {
        const uint32_t pixel = grayLine[x];
        return pixel * pixel;
      });
      grayLine += bytesPerLine;
    }
  }

  uint64_t totalGraySum() const { return m_sums.totalSum(); }

  /**
   * Calls formula(x, mean, deviation) for every pixel, row by row, and endOfRow() after each row.
   */
  template <typename Formula, typename EndOfRow>
  void forEachPixel(Formula formula, EndOfRow endOfRow) const {
    if ((m_width <= 0) || (m_height <= 0)) {
      return;
    }
    m_sums.visit([&](const auto& sums) {
      for (int y = 0; y < m_height; ++y) {
        local_window_detail::visitDeviationRow(m_window, m_width, m_height, sums, m_squareSums, y, formula);
        endOfRow();
      }
    });
  }

  /**
   * Calls onRow(y, visitRow) in parallel across rows, where visitRow(formula) invokes
   * formula(x, mean, deviation) for every pixel in row y.
   */
  template <typename OnRow>
  void forEachRowParallel(const OnRow& onRow) const {
    if ((m_width <= 0) || (m_height <= 0)) {
      return;
    }
    m_sums.visit([&](const auto& sums) {
      parallelFor(m_height, [&](const int yBegin, const int yEnd) {
        for (int y = yBegin; y < yEnd; ++y) {
          onRow(y, [&](auto&& formula) {
            local_window_detail::visitDeviationRow(m_window, m_width, m_height, sums, m_squareSums, y, formula);
          });
        }
      });
    });
  }

 private:
  LocalWindow m_window;
  int m_width;
  int m_height;
  local_window_detail::GrayLevelSums m_sums;
  IntegralImage<uint64_t> m_squareSums;
};
}  // namespace imageproc
#endif  // SCANTAILOR_IMAGEPROC_LOCALWINDOW_H_
