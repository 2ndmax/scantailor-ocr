// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "PolynomialSurface.h"

#include <QtGlobal>
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

#include "BinaryImage.h"
#include "GrayImage.h"
#include "Grayscale.h"
#include "MatT.h"
#include "MatrixCalc.h"
#include "ParallelFor.h"
#include "SimdDispatch.h"
#include "VecT.h"

#if SCANTAILOR_X86_64
#include <emmintrin.h>
#include <immintrin.h>
#endif

namespace imageproc {
namespace {
constexpr float kRenderBias = 0.5f / 255.0f;
constexpr float kMaxSafeRowCoeff = 1e30f;

void renderRowScalar(unsigned char* const line,
                     const int xBegin,
                     const int width,
                     const float* const vertLine,
                     const float* const xPowers,
                     const size_t xStride,
                     const int hDeg,
                     const int vDeg) {
  for (int x = xBegin; x < width; ++x) {
    float sum = kRenderBias;
    int pos = 0;
    for (int i = 0; i <= vDeg; ++i) {
      for (int j = 0; j <= hDeg; ++j, ++pos) {
        sum += xPowers[static_cast<size_t>(j) * xStride + x] * vertLine[pos];
      }
    }
    const double scaled = std::isfinite(sum) ? (static_cast<double>(sum) * 255.0) : 0.0;
    line[x] = static_cast<unsigned char>(std::clamp(scaled, 0.0, 255.0));
  }
}

#if SCANTAILOR_X86_64
inline void storeSse2Sum(unsigned char* const dst, const __m128 sum, const __m128d zero, const __m128d scale) {
  const __m128d lo = _mm_cvtps_pd(sum);
  const __m128d hi = _mm_cvtps_pd(_mm_movehl_ps(sum, sum));
  const __m128d loScaled = _mm_min_pd(_mm_max_pd(_mm_mul_pd(lo, scale), zero), scale);
  const __m128d hiScaled = _mm_min_pd(_mm_max_pd(_mm_mul_pd(hi, scale), zero), scale);
  alignas(16) int32_t out[4];
  _mm_store_si128(reinterpret_cast<__m128i*>(out),
                  _mm_unpacklo_epi64(_mm_cvttpd_epi32(loScaled), _mm_cvttpd_epi32(hiScaled)));
  dst[0] = static_cast<unsigned char>(out[0]);
  dst[1] = static_cast<unsigned char>(out[1]);
  dst[2] = static_cast<unsigned char>(out[2]);
  dst[3] = static_cast<unsigned char>(out[3]);
}

void renderRowSse2(unsigned char* const line,
                   const int width,
                   const float* const vertLine,
                   const float* const xPowers,
                   const size_t xStride,
                   const int hDeg,
                   const int vDeg) {
  const __m128 bias = _mm_set1_ps(kRenderBias);
  const __m128d zero = _mm_setzero_pd();
  const __m128d scale = _mm_set1_pd(255.0);
  int x = 0;
  const int vecEnd = width & ~3;

  if (hDeg <= 6) {
    for (; x < vecEnd; x += 4) {
      __m128 vx[7];
      for (int j = 0; j <= hDeg; ++j) {
        vx[j] = _mm_loadu_ps(xPowers + static_cast<size_t>(j) * xStride + x);
      }
      __m128 sum = bias;
      int pos = 0;
      for (int i = 0; i <= vDeg; ++i) {
        for (int j = 0; j <= hDeg; ++j, ++pos) {
          sum = _mm_add_ps(sum, _mm_mul_ps(vx[j], _mm_set1_ps(vertLine[pos])));
        }
      }
      storeSse2Sum(line + x, sum, zero, scale);
    }
  } else {
    for (; x < vecEnd; x += 4) {
      __m128 sum = bias;
      int pos = 0;
      for (int i = 0; i <= vDeg; ++i) {
        for (int j = 0; j <= hDeg; ++j, ++pos) {
          const __m128 xVal = _mm_loadu_ps(xPowers + static_cast<size_t>(j) * xStride + x);
          sum = _mm_add_ps(sum, _mm_mul_ps(xVal, _mm_set1_ps(vertLine[pos])));
        }
      }
      storeSse2Sum(line + x, sum, zero, scale);
    }
  }

  if (x < width) {
    renderRowScalar(line, x, width, vertLine, xPowers, xStride, hDeg, vDeg);
  }
}

SCANTAILOR_TARGET_AVX2 inline void store8Avx2(unsigned char* const dst,
                                              const __m256 sum,
                                              const __m256d zero,
                                              const __m256d scale) {
  const __m256d lo = _mm256_cvtps_pd(_mm256_castps256_ps128(sum));
  const __m256d hi = _mm256_cvtps_pd(_mm256_extractf128_ps(sum, 1));
  const __m256d loScaled = _mm256_min_pd(_mm256_max_pd(_mm256_mul_pd(lo, scale), zero), scale);
  const __m256d hiScaled = _mm256_min_pd(_mm256_max_pd(_mm256_mul_pd(hi, scale), zero), scale);
  const __m128i iLo = _mm256_cvttpd_epi32(loScaled);
  const __m128i iHi = _mm256_cvttpd_epi32(hiScaled);
  const __m128i packed16 = _mm_packus_epi32(iLo, iHi);
  const __m128i packed8 = _mm_packus_epi16(packed16, packed16);
  _mm_storel_epi64(reinterpret_cast<__m128i*>(dst), packed8);
}

SCANTAILOR_NOINLINE SCANTAILOR_TARGET_AVX2 void renderRowAvx2(unsigned char* const line,
                                                              const int width,
                                                              const float* const vertLine,
                                                              const float* const xPowers,
                                                              const size_t xStride,
                                                              const int hDeg,
                                                              const int vDeg) {
  const __m256 bias = _mm256_set1_ps(kRenderBias);
  const __m256d zero = _mm256_setzero_pd();
  const __m256d scale = _mm256_set1_pd(255.0);
  int x = 0;
  const int vecEnd = width & ~7;

  if (hDeg <= 6) {
    for (; x < vecEnd; x += 8) {
      __m256 vx[7];
      for (int j = 0; j <= hDeg; ++j) {
        vx[j] = _mm256_loadu_ps(xPowers + static_cast<size_t>(j) * xStride + x);
      }
      __m256 sum = bias;
      int pos = 0;
      for (int i = 0; i <= vDeg; ++i) {
        for (int j = 0; j <= hDeg; ++j, ++pos) {
          sum = _mm256_add_ps(sum, _mm256_mul_ps(vx[j], _mm256_set1_ps(vertLine[pos])));
        }
      }
      store8Avx2(line + x, sum, zero, scale);
    }
  } else {
    for (; x < vecEnd; x += 8) {
      __m256 sum = bias;
      int pos = 0;
      for (int i = 0; i <= vDeg; ++i) {
        for (int j = 0; j <= hDeg; ++j, ++pos) {
          const __m256 xVal = _mm256_loadu_ps(xPowers + static_cast<size_t>(j) * xStride + x);
          sum = _mm256_add_ps(sum, _mm256_mul_ps(xVal, _mm256_set1_ps(vertLine[pos])));
        }
      }
      store8Avx2(line + x, sum, zero, scale);
    }
  }

  if (x < width) {
    renderRowScalar(line, x, width, vertLine, xPowers, xStride, hDeg, vDeg);
  }
}
#endif
}  // namespace

PolynomialSurface::PolynomialSurface(const int horDegree, const int vertDegree, const GrayImage& src)
    : PolynomialSurface(horDegree, vertDegree, src, nullptr) {}

PolynomialSurface::PolynomialSurface(int horDegree, int vertDegree, const GrayImage& src, const BinaryImage& mask)
    : PolynomialSurface(horDegree, vertDegree, src, &mask) {}

PolynomialSurface::PolynomialSurface(int horDegree, int vertDegree, const GrayImage& src, const BinaryImage* mask)
    : m_horDegree(horDegree), m_vertDegree(vertDegree) {
  if (horDegree < 0) {
    throw std::invalid_argument("PolynomialSurface: horizontal degree is invalid");
  }
  if (vertDegree < 0) {
    throw std::invalid_argument("PolynomialSurface: vertical degree is invalid");
  }

  if (mask && src.size() != mask->size()) {
    throw std::invalid_argument("PolynomialSurface: image and mask have different sizes");
  }

  const int64_t numDataPoints = mask ? mask->countBlackPixels() : static_cast<int64_t>(src.width()) * src.height();
  if (numDataPoints == 0) {
    m_horDegree = 0;
    m_vertDegree = 0;
    VecT<double>(1, 0.0).swap(m_coeffs);
    return;
  }

  maybeReduceDegrees(numDataPoints);

  const int numTerms = calcNumTerms();
  VecT<double>(numTerms, 0.0).swap(m_coeffs);

  // The least squares equation is A^T*A*x = A^T*b
  // We will be building A^T*A and A^T*b incrementally.
  // This allows us not to build matrix A at all.
  MatT<double> AtA(numTerms, numTerms);
  VecT<double> Atb(numTerms);
  if (mask) {
    prepareDataForLeastSquares<true>(src, mask, AtA, Atb);
  } else {
    prepareDataForLeastSquares<false>(src, nullptr, AtA, Atb);
  }

  fixSquareMatrixRankDeficiency(AtA);

  try {
    DynamicMatrixCalc<double> mc;
    mc(AtA).solve(mc(Atb)).write(m_coeffs.data());
  } catch (const std::runtime_error& e) {
    qWarning("PolynomialSurface least squares failed: %s", e.what());
    for (size_t i = 0; i < m_coeffs.size(); ++i) {
      m_coeffs[i] = 0.0;
    }
    if ((m_coeffs.size() > 0) && std::isfinite(Atb[0])) {
      m_coeffs[0] = Atb[0] / static_cast<double>(numDataPoints);
    }
  }
}

GrayImage PolynomialSurface::render(const QSize& size) const {
  if (size.isEmpty()) {
    return GrayImage();
  }

  GrayImage image(size);
  const int width = size.width();
  const int height = size.height();
  unsigned char* const data = image.data();
  const int bpl = image.stride();
  const auto numCoeffs = static_cast<int>(m_coeffs.size());

  // Pretend that both x and y positions of pixels
  // lie in range of [0, 1].
  const double xscale = calcScale(width);
  const double yscale = calcScale(height);

  std::vector<float> vertMatrix(static_cast<size_t>(numCoeffs) * height);
  float* out = vertMatrix.data();
  for (int y = 0; y < height; ++y) {
    const double yAdjusted = y * yscale;
    double pow = 1.0;
    int pos = 0;
    for (int i = 0; i <= m_vertDegree; ++i) {
      for (int j = 0; j <= m_horDegree; ++j, ++pos, ++out) {
        *out = static_cast<float>(m_coeffs[pos] * pow);
      }
      pow *= yAdjusted;
    }
  }

  const size_t xStride = static_cast<size_t>((width + 7) & ~7);
  std::vector<float> xPowers(static_cast<size_t>(m_horDegree + 1) * xStride, 0.0f);
  for (int x = 0; x < width; ++x) {
    const double xAdjusted = x * xscale;
    double pow = 1.0;
    for (int j = 0; j <= m_horDegree; ++j) {
      xPowers[static_cast<size_t>(j) * xStride + x] = static_cast<float>(pow);
      pow *= xAdjusted;
    }
  }

  // Each slice writes disjoint rows using read-only precomputed basis matrices;
  // image is freshly allocated and its data pointer is obtained before parallelFor().
  const float* const vertData = vertMatrix.data();
  const float* const xPowerData = xPowers.data();
  const int hDeg = m_horDegree;
  const int vDeg = m_vertDegree;
#if SCANTAILOR_X86_64
  const bool useAvx2 = hasAvx2();
#endif
  parallelFor(height, [&](const int yBegin, const int yEnd) {
    unsigned char* line = data + static_cast<std::ptrdiff_t>(yBegin) * bpl;
    const float* vertLine = vertData + static_cast<std::ptrdiff_t>(yBegin) * numCoeffs;
    for (int y = yBegin; y < yEnd; ++y, line += bpl, vertLine += numCoeffs) {
      bool rowSafe = true;
      for (int i = 0; i < numCoeffs; ++i) {
        if (!std::isfinite(vertLine[i]) || (std::abs(vertLine[i]) > kMaxSafeRowCoeff)) {
          rowSafe = false;
          break;
        }
      }
      if (!rowSafe) {
        renderRowScalar(line, 0, width, vertLine, xPowerData, xStride, hDeg, vDeg);
        continue;
      }
#if SCANTAILOR_X86_64
      if (useAvx2) {
        renderRowAvx2(line, width, vertLine, xPowerData, xStride, hDeg, vDeg);
      } else {
        renderRowSse2(line, width, vertLine, xPowerData, xStride, hDeg, vDeg);
      }
#else
      renderRowScalar(line, 0, width, vertLine, xPowerData, xStride, hDeg, vDeg);
#endif
    }
  });
  return image;
}  // PolynomialSurface::render

void PolynomialSurface::maybeReduceDegrees(const int64_t numDataPoints) {
  assert(numDataPoints > 0);

  while (numDataPoints < calcNumTerms()) {
    if (m_horDegree > m_vertDegree) {
      --m_horDegree;
    } else {
      --m_vertDegree;
    }
  }
}

int PolynomialSurface::calcNumTerms() const {
  return (m_horDegree + 1) * (m_vertDegree + 1);
}

double PolynomialSurface::calcScale(const int dimension) {
  if (dimension <= 1) {
    return 0.0;
  } else {
    return 1.0 / (dimension - 1);
  }
}

template <bool Masked>
void PolynomialSurface::prepareDataForLeastSquares(const GrayImage& image,
                                                   const BinaryImage* mask,
                                                   MatT<double>& AtA,
                                                   VecT<double>& Atb) const {
  const int hDegree = m_horDegree;
  const int vDegree = m_vertDegree;
  double* const AtA_data = AtA.data();
  double* const Atb_data = Atb.data();

  const int width = image.width();
  const int height = image.height();
  const auto numTerms = static_cast<int>(Atb.size());

  const uint8_t* line = image.data();
  const int stride = image.stride();

  // Pretend that both x and y positions of pixels
  // lie in range of [0, 1].
  const double xscale = calcScale(width);
  const double yscale = calcScale(height);

  // To force data samples into [0, 1] range.
  const double dataScale = 1.0 / 255.0;

  // 1, y, y^2, y^3, ...
  VecT<double> yPowers(vDegree + 1);  // Initialized to 0.

  // Same as yPowers, except yPowers correspond to a given y,
  // while xPowers are computed for all possible x values.
  MatT<double> xPowers(hDegree + 1, width);  // Initialized to 0.
  for (int x = 0; x < width; ++x) {
    const double xAdjusted = xscale * x;
    double xPower = 1.0;
    for (int i = 0; i <= hDegree; ++i) {
      xPowers(i, x) = xPower;
      xPower *= xAdjusted;
    }
  }

  VecT<double> fullPowers(numTerms);

  for (int y = 0; y < height; ++y, line += stride) {
    const auto* bits = Masked ? mask->data() + static_cast<size_t>(y) * mask->wordsPerLine() : nullptr;
    const double yAdjusted = yscale * y;

    double yPower = 1.0;
    for (int i = 0; i <= vDegree; ++i) {
      yPowers[i] = yPower;
      yPower *= yAdjusted;
    }

    for (int x = 0; x < width; ++x) {
      if constexpr (Masked) {
        if (!(bits[x >> 5] & (0x80000000u >> (x & 31)))) {
          continue;
        }
      }
      const double dataPoint = dataScale * line[x];

      int pos = 0;
      for (int i = 0; i <= vDegree; ++i) {
        for (int j = 0; j <= hDegree; ++j, ++pos) {
          fullPowers[pos] = yPowers[i] * xPowers(j, x);
        }
      }

      double* p_AtA = AtA_data;
      for (int i = 0; i < numTerms; ++i) {
        const double iVal = fullPowers[i];
        Atb_data[i] += iVal * dataPoint;

        for (int j = 0; j < numTerms; ++j) {
          const double jVal = fullPowers[j];
          *p_AtA += iVal * jVal;
          ++p_AtA;
        }
      }
    }
  }
}  // PolynomialSurface::prepareDataForLeastSquares

void PolynomialSurface::fixSquareMatrixRankDeficiency(MatT<double>& mat) {
  assert(mat.cols() == mat.rows());

  const auto dim = static_cast<int>(mat.cols());
  for (int i = 0; i < dim; ++i) {
    mat(i, i) += 1e-5;  // Add a small value to the diagonal.
  }
}
}  // namespace imageproc
