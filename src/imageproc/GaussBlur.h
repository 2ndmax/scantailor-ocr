// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Copyright (C) 1995 Spencer Kimball and Peter Mattis
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_IMAGEPROC_GAUSSBLUR_H_
#define SCANTAILOR_IMAGEPROC_GAUSSBLUR_H_

#include <QSize>
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <iterator>
#include <memory>

#include "ParallelFor.h"

namespace imageproc {
class GrayImage;

/**
 * \brief Applies gaussian blur on a GrayImage.
 *
 * \param src The image to apply gaussian blur to.
 * \param hSigma The standard deviation in horizontal direction.
 * \param vSigma The standard deviation in vertical direction.
 *        A sigma of 0 or below leaves that direction unblurred, one above
 *        gauss_blur_impl::MAX_SIGMA blurs like MAX_SIGMA.
 * \return The blurred image.
 */
GrayImage gaussBlur(const GrayImage& src, float hSigma, float vSigma);

/**
 * \brief Applies a 2D gaussian filter on an arbitrary data grid.
 *
 * \param size Data grid dimensions.
 * \param hSigma The standard deviation in horizontal direction.
 * \param vSigma The standard deviation in vertical direction.
 *        Limits as in gaussBlur().
 * \param input A random access iterator (usually a pointer)
 *        to the beginning of input data.
 * \param inputStride The distance (in terms of iterator difference)
 *        from an input grid cell to the one directly below it.
 * \param floatReader A functor converting *input into a float.
 * \param output A random access iterator (usually a pointer)
 *        to the beginning of output data. Output may point to the same
 *        memory as input.
 * \param outputStride The distance (in terms of iterator difference)
 *        from an output grid cell to the one directly below it.
 * \param floatWriter A functor updating output[x] from a float value.
 */
template <typename SrcIt, typename DstIt, typename FloatReader, typename FloatWriter>
void gaussBlurGeneric(QSize size,
                      float hSigma,
                      float vSigma,
                      SrcIt input,
                      int inputStride,
                      FloatReader floatReader,
                      DstIt output,
                      int outputStride,
                      FloatWriter floatWriter);

namespace gauss_blur_impl {
// The filter is recursive and its coefficients nearly cancel out for a large sigma, so it is
// computed in double: in float it went wrong from a sigma of about 30. Even in double it loses
// precision above this sigma.
// REVIEW-NOTE (2026-11): Robust blurs with half the window size, and the options panel allows windows up to
// 9999 -> every window above 2000 gives the same result as 2000. Not fixed because such windows are far beyond
// any useful setting and the float filter before gave unusable results from sigma 75 on.
constexpr float MAX_SIGMA = 1000.0f;

// A sigma of 0 or below (or NaN) divides by 0 in the coefficients; it means no blur.
inline bool blursWith(const float sigma) {
  return sigma > 0.0f;
}

inline double limitedSigma(const float sigma) {
  return std::min(sigma, MAX_SIGMA);
}

void findIirConstants(double* nP, double* nM, double* dP, double* dM, double* bdP, double* bdM, double stdDev);

template <typename Src1It, typename Src2It, typename DstIt, typename FloatWriter>
void save(int numItems, Src1It src1, Src2It src2, DstIt dst, int dstStride, FloatWriter writer) {
  for (int k = 0; k < numItems; ++k) {
    writer(*dst, static_cast<float>(*src1 + *src2));
    // Avoid stepping past the last element; strided column writes would leave the buffer.
    if (k + 1 < numItems) {
      ++src1;
      ++src2;
      dst += dstStride;
    }
  }
}

class FloatToFloatWriter {
 public:
  void operator()(float& dst, float src) const { dst = src; }
};

template <typename InIt, typename Reader, typename OutIt, typename Writer>
void gaussBlurPass1D(const int numLines,
                     const int lineLen,
                     const float sigma,
                     const InIt inBase,
                     const int inLineStride,
                     const int inStep,
                     const Reader reader,
                     const OutIt outBase,
                     const int outLineStride,
                     const int outStep,
                     const Writer writer) {
  double nP[5], nM[5], dP[5], dM[5], bdP[5], bdM[5];
  findIirConstants(nP, nM, dP, dM, bdP, bdM, limitedSigma(sigma));
  parallelFor(numLines, [&](const int lBegin, const int lEnd) {
    std::unique_ptr<double[]> valP(new double[lineLen]);
    std::unique_ptr<double[]> valM(new double[lineLen]);
    for (int l = lBegin; l < lEnd; ++l) {
      memset(valP.get(), 0, lineLen * sizeof(double));
      memset(valM.get(), 0, lineLen * sizeof(double));

      InIt spP(inBase + static_cast<ptrdiff_t>(l) * inLineStride);
      InIt spM(spP + static_cast<ptrdiff_t>(lineLen - 1) * inStep);
      double* vp = valP.get();
      double* vm = valM.get() + lineLen - 1;
      const double initialP = reader(spP[0]);
      const double initialM = reader(spM[0]);

      for (int k = 0; k < lineLen; ++k) {
        const int terms = k < 4 ? k : 4;
        int i = 0;
        ptrdiff_t spOff = 0;
        for (; i <= terms; ++i, spOff += inStep) {
          *vp += nP[i] * reader(spP[-spOff]) - dP[i] * vp[-i];
          *vm += nM[i] * reader(spM[spOff]) - dM[i] * vm[i];
        }
        for (; i <= 4; ++i) {
          *vp += (nP[i] - bdP[i]) * initialP;
          *vm += (nM[i] - bdM[i]) * initialM;
        }
        // Avoid stepping past either end of the line (strided reads or reverse pass).
        if (k + 1 < lineLen) {
          spP += inStep;
          spM -= inStep;
          ++vp;
          --vm;
        }
      }

      save(lineLen, valP.get(), valM.get(), OutIt(outBase + static_cast<ptrdiff_t>(l) * outLineStride), outStep,
           writer);
    }
  });
}
}  // namespace gauss_blur_impl

template <typename SrcIt, typename DstIt, typename FloatReader, typename FloatWriter>
void gaussBlurGeneric(const QSize size,
                      const float hSigma,
                      const float vSigma,
                      const SrcIt input,
                      const int inputStride,
                      const FloatReader floatReader,
                      const DstIt output,
                      const int outputStride,
                      const FloatWriter floatWriter) {
  if (size.isEmpty()) {
    return;
  }

  const int width = size.width();
  const int height = size.height();
  std::unique_ptr<float[]> intermediateImage(new float[static_cast<size_t>(width) * static_cast<size_t>(height)]);
  const int intermediateStride = width;

  if (!gauss_blur_impl::blursWith(vSigma)) {
    parallelFor(height, [&](const int yBegin, const int yEnd) {
      for (int y = yBegin; y < yEnd; ++y) {
        const SrcIt line(input + static_cast<ptrdiff_t>(y) * inputStride);
        float* const intermediateLine = intermediateImage.get() + static_cast<size_t>(y) * intermediateStride;
        for (int x = 0; x < width; ++x) {
          intermediateLine[x] = floatReader(line[x]);
        }
      }
    });
  } else {
    gauss_blur_impl::gaussBlurPass1D(width, height, vSigma, input, 1, inputStride, floatReader, intermediateImage.get(),
                                     1, intermediateStride, gauss_blur_impl::FloatToFloatWriter());
  }

  if (!gauss_blur_impl::blursWith(hSigma)) {
    parallelFor(height, [&](const int yBegin, const int yEnd) {
      for (int y = yBegin; y < yEnd; ++y) {
        const float* intermediateLine = intermediateImage.get() + static_cast<size_t>(y) * intermediateStride;
        const DstIt line(output + static_cast<ptrdiff_t>(y) * outputStride);
        for (int x = 0; x < width; ++x) {
          floatWriter(line[x], intermediateLine[x]);
        }
      }
    });
    return;
  }

  gauss_blur_impl::gaussBlurPass1D(
      height, width, hSigma, intermediateImage.get(), intermediateStride, 1, [](const float v) { return v; }, output,
      outputStride, 1, floatWriter);
}  // gaussBlurGeneric
}  // namespace imageproc
#endif  // ifndef SCANTAILOR_IMAGEPROC_GAUSSBLUR_H_
