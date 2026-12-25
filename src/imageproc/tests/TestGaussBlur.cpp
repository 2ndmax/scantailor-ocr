// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <GaussBlur.h>
#include <GrayImage.h>
#include <ThreadBudget.h>

#include <algorithm>
#include <boost/test/unit_test.hpp>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

namespace imageproc {
namespace tests {

BOOST_AUTO_TEST_SUITE(GaussBlurTestSuite)

namespace {
// The largest difference of a pixel to 'value'.
int maxDeviation(const GrayImage& image, const int value) {
  int deviation = 0;
  for (int y = 0; y < image.height(); ++y) {
    const uint8_t* line = image.data() + y * image.stride();
    for (int x = 0; x < image.width(); ++x) {
      deviation = std::max(deviation, std::abs(line[x] - value));
    }
  }
  return deviation;
}

class ThreadLimit {
 public:
  explicit ThreadLimit(const int maxThreads) : m_saved(ThreadBudget::maxThreads()) {
    ThreadBudget::setMaxThreads(maxThreads);
  }

  ~ThreadLimit() { ThreadBudget::setMaxThreads(m_saved); }

  ThreadLimit(const ThreadLimit&) = delete;
  ThreadLimit& operator=(const ThreadLimit&) = delete;

 private:
  int m_saved;
};

struct ViolationState {
  int count{0};
  std::string firstMessage;

  void record(const char* name, const ptrdiff_t offset, const ptrdiff_t size) {
    ++count;
    if (firstMessage.empty()) {
      std::ostringstream oss;
      oss << name << ": offset " << offset << " outside [0, " << size << "]";
      firstMessage = oss.str();
    }
  }
};

// Tracks logical index as ptrdiff_t so out-of-bounds steps are detected without forming invalid raw pointers.
template <typename T>
class CheckedIterator {
 public:
  using value_type = T;
  using difference_type = ptrdiff_t;
  using pointer = T*;
  using reference = T&;
  using iterator_category = std::random_access_iterator_tag;

  CheckedIterator(T* base, ptrdiff_t size, const char* name, ViolationState* state, ptrdiff_t index = 0)
      : m_base(base), m_size(size), m_index(index), m_name(name), m_state(state) {}

  T& operator*() const {
    checkDereference(m_index);
    return m_base[m_index];
  }

  T& operator[](const ptrdiff_t delta) const {
    const ptrdiff_t target = checkedOffset(delta);
    checkDereference(target);
    return m_base[target];
  }

  CheckedIterator& operator++() {
    m_index = checkedOffset(1);
    return *this;
  }

  CheckedIterator& operator--() {
    m_index = checkedOffset(-1);
    return *this;
  }

  CheckedIterator& operator+=(const ptrdiff_t delta) {
    m_index = checkedOffset(delta);
    return *this;
  }

  CheckedIterator& operator-=(const ptrdiff_t delta) {
    m_index = checkedOffset(-delta);
    return *this;
  }

  CheckedIterator operator+(const ptrdiff_t delta) const {
    return CheckedIterator(m_base, m_size, m_name, m_state, checkedOffset(delta));
  }

  CheckedIterator operator-(const ptrdiff_t delta) const {
    return CheckedIterator(m_base, m_size, m_name, m_state, checkedOffset(-delta));
  }

 private:
  ptrdiff_t checkedOffset(const ptrdiff_t delta) const {
    const ptrdiff_t target = m_index + delta;
    if (target < 0 || target > m_size) {
      m_state->record(m_name, target, m_size);
    }
    return target;
  }

  void checkDereference(const ptrdiff_t index) const {
    if (index < 0 || index >= m_size) {
      m_state->record(m_name, index, m_size);
    }
  }

  T* m_base;
  ptrdiff_t m_size;
  ptrdiff_t m_index;
  const char* m_name;
  ViolationState* m_state;
};

GrayImage makePatternGray(const QSize size) {
  GrayImage image(size);
  for (int y = 0; y < size.height(); ++y) {
    uint8_t* line = image.data() + static_cast<ptrdiff_t>(y) * image.stride();
    for (int x = 0; x < size.width(); ++x) {
      line[x] = static_cast<uint8_t>((x * 37 + y * 91 + (x ^ y) * 17) & 0xff);
    }
  }
  return image;
}

std::vector<float> makePatternFloat(const QSize size, const int stride, const float padSentinel) {
  std::vector<float> buf(static_cast<size_t>(size.height()) * static_cast<size_t>(stride), padSentinel);
  for (int y = 0; y < size.height(); ++y) {
    for (int x = 0; x < size.width(); ++x) {
      buf[static_cast<size_t>(y) * stride + x] = static_cast<float>((x * 37 + y * 91 + (x ^ y) * 17) & 0xff);
    }
  }
  return buf;
}

bool activeGrayEqual(const GrayImage& a, const GrayImage& b) {
  if (a.size() != b.size()) {
    return false;
  }
  for (int y = 0; y < a.height(); ++y) {
    if (std::memcmp(a.data() + static_cast<ptrdiff_t>(y) * a.stride(),
                    b.data() + static_cast<ptrdiff_t>(y) * b.stride(), static_cast<size_t>(a.width()))
        != 0) {
      return false;
    }
  }
  return true;
}

bool activeFloatBitEqual(const QSize size,
                         const std::vector<float>& a,
                         const int strideA,
                         const std::vector<float>& b,
                         const int strideB) {
  for (int y = 0; y < size.height(); ++y) {
    if (std::memcmp(a.data() + static_cast<size_t>(y) * strideA, b.data() + static_cast<size_t>(y) * strideB,
                    static_cast<size_t>(size.width()) * sizeof(float))
        != 0) {
      return false;
    }
  }
  return true;
}

void checkPaddingUntouched(const QSize size, const std::vector<float>& buf, const int stride, const float sentinel) {
  for (int y = 0; y < size.height(); ++y) {
    for (int x = size.width(); x < stride; ++x) {
      BOOST_REQUIRE_MESSAGE(
          buf[static_cast<size_t>(y) * stride + x] == sentinel,
          "padding overwritten at (" << x << ", " << y << ") for size " << size.width() << "x" << size.height());
    }
  }
}
}  // namespace

// Blurring an even area leaves it as it is, whatever the sigma. In single precision the filter
// went wrong from a sigma of about 30 (Robust binarization uses half the window size, 100 by
// default), and a huge sigma from a project file gave NaN.
BOOST_AUTO_TEST_CASE(even_area_stays_even) {
  GrayImage image(QSize(1500, 1500));
  image.fill(200);
  for (const float sigma : {1.0f, 30.0f, 100.0f, 1000.0f, 5000.0f, 1e9f}) {
    BOOST_CHECK_MESSAGE(maxDeviation(gaussBlur(image, sigma, sigma), 200) <= 1, "sigma " << sigma);
  }
}

// A sigma of 0 or below means no blur; it divided by 0 before.
BOOST_AUTO_TEST_CASE(sigma_zero_or_below_leaves_the_image) {
  GrayImage image(QSize(50, 40));
  for (int y = 0; y < image.height(); ++y) {
    for (int x = 0; x < image.width(); ++x) {
      image.data()[y * image.stride() + x] = static_cast<uint8_t>((x * 7 + y * 13) % 256);
    }
  }
  for (const float sigma : {0.0f, -3.0f}) {
    const GrayImage blurred = gaussBlur(image, sigma, sigma);
    BOOST_CHECK_MESSAGE(blurred == image, "sigma " << sigma);
  }
}

BOOST_AUTO_TEST_CASE(checked_iterators_stay_in_bounds) {
  const QSize sizes[] = {
      QSize(1, 1), QSize(1, 5),   QSize(5, 1),   QSize(2, 1),   QSize(1, 2),   QSize(2, 2),   QSize(3, 5),
      QSize(5, 3), QSize(31, 13), QSize(32, 13), QSize(33, 13), QSize(63, 13), QSize(64, 13), QSize(65, 13),
  };
  struct SigmaPair {
    float h;
    float v;
  };
  const SigmaPair sigmas[] = {{2.0f, 0.0f}, {0.0f, 2.0f}, {2.0f, 2.0f}};
  constexpr float kSentinel = -999.0f;

  for (const QSize size : sizes) {
    for (const int extraPad : {0, 5}) {
      const int stride = size.width() + extraPad;
      const auto total = static_cast<ptrdiff_t>(size.height()) * stride;
      const std::vector<float> src = makePatternFloat(size, stride, kSentinel);

      for (const SigmaPair s : sigmas) {
        std::vector<float> rawDst(static_cast<size_t>(total), kSentinel);
        gaussBlurGeneric(
            size, s.h, s.v, src.data(), stride, [](const float v) { return v; }, rawDst.data(), stride,
            [](float& dst, const float v) { dst = v; });

        std::vector<float> checkedDst(static_cast<size_t>(total), kSentinel);
        ViolationState state;
        CheckedIterator<const float> srcIt(src.data(), total, "src", &state);
        CheckedIterator<float> dstIt(checkedDst.data(), total, "dst", &state);
        gaussBlurGeneric(
            size, s.h, s.v, srcIt, stride, [](const float v) { return v; }, dstIt, stride,
            [](float& dst, const float v) { dst = v; });

        BOOST_CHECK_MESSAGE(state.count == 0, "size " << size.width() << "x" << size.height() << " stride " << stride
                                                      << " sigma(" << s.h << "," << s.v << "): " << state.count
                                                      << " violations, first: " << state.firstMessage);
        BOOST_CHECK_MESSAGE(activeFloatBitEqual(size, checkedDst, stride, rawDst, stride),
                            "mismatch for size " << size.width() << "x" << size.height() << " stride " << stride
                                                 << " sigma(" << s.h << "," << s.v << ")");
        checkPaddingUntouched(size, checkedDst, stride, kSentinel);
        checkPaddingUntouched(size, rawDst, stride, kSentinel);
      }
    }
  }

  // Also test gauss_blur_impl::save directly with a strided column destination (as used by the vertical pass).
  {
    constexpr int kWidth = 3;
    constexpr int kHeight = 2;
    constexpr int kTotal = kWidth * kHeight;
    const std::vector<double> s1 = {1.0, 2.0};
    const std::vector<double> s2 = {3.0, 4.0};
    std::vector<float> dst(kTotal, kSentinel);
    ViolationState state;
    for (int x = 0; x < kWidth; ++x) {
      CheckedIterator<const double> it1(s1.data(), kHeight, "save_src1", &state);
      CheckedIterator<const double> it2(s2.data(), kHeight, "save_src2", &state);
      CheckedIterator<float> outIt(dst.data(), kTotal, "save_dst", &state, x);
      gauss_blur_impl::save(kHeight, it1, it2, outIt, kWidth, [](float& out, const float v) { out = v; });
    }
    BOOST_CHECK_MESSAGE(state.count == 0,
                        "save() strided column: " << state.count << " violations, first: " << state.firstMessage);
    for (int x = 0; x < kWidth; ++x) {
      BOOST_CHECK_EQUAL(dst[x], 4.0f);
      BOOST_CHECK_EQUAL(dst[kWidth + x], 6.0f);
    }
  }

  // Test gaussBlurPass1D directly on the horizontal axis so row 0 backward step (spM) is checked too.
  {
    constexpr int kWidth = 5;
    constexpr int kHeight = 3;
    constexpr int kTotal = kWidth * kHeight;
    const std::vector<float> src = makePatternFloat(QSize(kWidth, kHeight), kWidth, kSentinel);
    std::vector<float> dst(kTotal, kSentinel);
    ViolationState state;
    CheckedIterator<const float> srcIt(src.data(), kTotal, "hpass_src", &state);
    CheckedIterator<float> dstIt(dst.data(), kTotal, "hpass_dst", &state);
    gauss_blur_impl::gaussBlurPass1D(
        kHeight, kWidth, 2.0f, srcIt, kWidth, 1, [](const float v) { return v; }, dstIt, kWidth, 1,
        [](float& out, const float v) { out = v; });
    BOOST_CHECK_MESSAGE(state.count == 0,
                        "horizontal gaussBlurPass1D: " << state.count << " violations, first: " << state.firstMessage);
  }
}

BOOST_AUTO_TEST_CASE(dimensions_padding_and_thread_counts) {
  const QSize sizes[] = {
      QSize(1, 1),   QSize(1, 7),   QSize(7, 1),   QSize(1, 33),  QSize(33, 1),  QSize(2, 3),
      QSize(3, 2),   QSize(3, 5),   QSize(5, 3),   QSize(7, 11),  QSize(13, 9),  QSize(31, 13),
      QSize(32, 13), QSize(33, 13), QSize(63, 13), QSize(64, 13), QSize(65, 13), QSize(131, 135),
  };
  struct SigmaPair {
    float h;
    float v;
  };
  const SigmaPair sigmas[] = {{2.5f, 0.0f}, {0.0f, 2.5f}, {1.5f, 3.0f}};
  const int multiThreads = std::min(4, ThreadBudget::availableThreads());
  constexpr float kSentinel = -777.0f;

  for (const QSize size : sizes) {
    const GrayImage gray = makePatternGray(size);
    const int packedStride = size.width();
    const int paddedStride = size.width() + 7;
    const std::vector<float> packedSrc = makePatternFloat(size, packedStride, kSentinel);
    const std::vector<float> paddedSrc = makePatternFloat(size, paddedStride, kSentinel);

    for (const SigmaPair s : sigmas) {
      GrayImage out1;
      {
        const ThreadLimit limit(1);
        out1 = gaussBlur(gray, s.h, s.v);
      }
      GrayImage out4;
      {
        const ThreadLimit limit(multiThreads);
        out4 = gaussBlur(gray, s.h, s.v);
      }
      BOOST_CHECK_MESSAGE(activeGrayEqual(out1, out4), "thread mismatch for size " << size.width() << "x"
                                                                                   << size.height() << " sigma(" << s.h
                                                                                   << "," << s.v << ")");
      if (size == QSize(1, 1)) {
        BOOST_CHECK_MESSAGE(out1.data()[0] == gray.data()[0],
                            "1x1 pixel changed for sigma(" << s.h << "," << s.v << ")");
      }

      std::vector<float> packedDst(static_cast<size_t>(size.height()) * packedStride, kSentinel);
      std::vector<float> paddedDst(static_cast<size_t>(size.height()) * paddedStride, kSentinel);
      {
        const ThreadLimit limit(1);
        gaussBlurGeneric(
            size, s.h, s.v, packedSrc.data(), packedStride, [](const float v) { return v; }, packedDst.data(),
            packedStride, [](float& dst, const float v) { dst = v; });
      }
      {
        const ThreadLimit limit(multiThreads);
        gaussBlurGeneric(
            size, s.h, s.v, paddedSrc.data(), paddedStride, [](const float v) { return v; }, paddedDst.data(),
            paddedStride, [](float& dst, const float v) { dst = v; });
      }
      BOOST_CHECK_MESSAGE(activeFloatBitEqual(size, packedDst, packedStride, paddedDst, paddedStride),
                          "float padding/thread mismatch for size " << size.width() << "x" << size.height() << " sigma("
                                                                    << s.h << "," << s.v << ")");
      checkPaddingUntouched(size, paddedDst, paddedStride, kSentinel);
    }
  }
}

BOOST_AUTO_TEST_SUITE_END()
}  // namespace tests
}  // namespace imageproc
