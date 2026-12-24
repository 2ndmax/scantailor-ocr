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
#include "VecT.h"

namespace imageproc {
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

  std::vector<float> horMatrix(static_cast<size_t>(numCoeffs) * width);
  out = horMatrix.data();
  for (int x = 0; x < width; ++x) {
    const double xAdjusted = x * xscale;
    for (int i = 0; i <= m_vertDegree; ++i) {
      double pow = 1.0;
      for (int j = 0; j <= m_horDegree; ++j, ++out) {
        *out = static_cast<float>(pow);
        pow *= xAdjusted;
      }
    }
  }

  // Each slice writes disjoint rows using read-only precomputed basis matrices;
  // image is freshly allocated and its data pointer is obtained before parallelFor().
  const float* const vertData = vertMatrix.data();
  const float* const horData = horMatrix.data();
  parallelFor(height, [&](const int yBegin, const int yEnd) {
    unsigned char* line = data + static_cast<std::ptrdiff_t>(yBegin) * bpl;
    const float* vertLine = vertData + static_cast<std::ptrdiff_t>(yBegin) * numCoeffs;
    for (int y = yBegin; y < yEnd; ++y, line += bpl, vertLine += numCoeffs) {
      const float* horLine = horData;
      for (int x = 0; x < width; ++x, horLine += numCoeffs) {
        float sum = 0.5f / 255.0f;  // for rounding purposes.
        for (int i = 0; i < numCoeffs; ++i) {
          sum += horLine[i] * vertLine[i];
        }
        const double scaled = std::isfinite(sum) ? (static_cast<double>(sum) * 255.0) : 0.0;
        line[x] = static_cast<unsigned char>(std::clamp(scaled, 0.0, 255.0));
      }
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
