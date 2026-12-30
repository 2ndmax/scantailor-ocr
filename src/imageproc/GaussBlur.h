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
  if ((numLines <= 0) || (lineLen <= 0)) {
    return;
  }
  double nP[5], nM[5], dP[5], dM[5], bdP[5], bdM[5];
  findIirConstants(nP, nM, dP, dM, bdP, bdM, limitedSigma(sigma));
  const int peelCount = std::min(4, lineLen);
  parallelFor(numLines, [&](const int lBegin, const int lEnd) {
    std::unique_ptr<double[]> valP(new double[static_cast<size_t>(lineLen)]);
    std::unique_ptr<double[]> valM(new double[static_cast<size_t>(lineLen)]);
    for (int l = lBegin; l < lEnd; ++l) {
      InIt spP(inBase + static_cast<ptrdiff_t>(l) * inLineStride);
      InIt spM(spP + static_cast<ptrdiff_t>(lineLen - 1) * inStep);
      double* vp = valP.get();
      double* vm = valM.get() + lineLen - 1;
      const double initialP = reader(spP[0]);
      const double initialM = reader(spM[0]);

      // Peel boundary samples (k < 4) so the steady-state loop has no branch or memset.
      for (int k = 0; k < peelCount; ++k) {
        double accP = 0.0;
        double accM = 0.0;
        int i = 0;
        ptrdiff_t spOff = 0;
        for (; i <= k; ++i, spOff += inStep) {
          const double prevP = (i == 0) ? 0.0 : vp[-i];
          const double prevM = (i == 0) ? 0.0 : vm[i];
          accP += nP[i] * reader(spP[-spOff]) - dP[i] * prevP;
          accM += nM[i] * reader(spM[spOff]) - dM[i] * prevM;
        }
        for (; i <= 4; ++i) {
          accP += (nP[i] - bdP[i]) * initialP;
          accM += (nM[i] - bdM[i]) * initialM;
        }
        *vp = accP;
        *vm = accM;
        // Avoid stepping past either end of the line (strided reads or reverse pass).
        if (k + 1 < lineLen) {
          spP += inStep;
          spM -= inStep;
          ++vp;
          --vm;
        }
      }

      const ptrdiff_t s1 = inStep;
      const ptrdiff_t s2 = s1 * 2;
      const ptrdiff_t s3 = s1 * 3;
      const ptrdiff_t s4 = s1 * 4;
      for (int k = peelCount; k < lineLen; ++k) {
        double accP = nP[0] * reader(spP[0]);
        accP += nP[1] * reader(spP[-s1]) - dP[1] * vp[-1];
        accP += nP[2] * reader(spP[-s2]) - dP[2] * vp[-2];
        accP += nP[3] * reader(spP[-s3]) - dP[3] * vp[-3];
        accP += nP[4] * reader(spP[-s4]) - dP[4] * vp[-4];
        *vp = accP;

        double accM = nM[0] * reader(spM[0]);
        accM += nM[1] * reader(spM[s1]) - dM[1] * vm[1];
        accM += nM[2] * reader(spM[s2]) - dM[2] * vm[2];
        accM += nM[3] * reader(spM[s3]) - dM[3] * vm[3];
        accM += nM[4] * reader(spM[s4]) - dM[4] * vm[4];
        *vm = accM;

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

// Processes vertical strips of contiguous columns in lockstep so reads and writes hit
// adjacent cache lines rather than striding across the full image width on every pixel.
template <typename InIt, typename Reader>
void gaussBlurVerticalPassTiled(const int width,
                                const int height,
                                const float sigma,
                                const InIt inBase,
                                const int inputStride,
                                const Reader reader,
                                float* const outBase,
                                const int outputStride) {
  double nP[5], nM[5], dP[5], dM[5], bdP[5], bdM[5];
  findIirConstants(nP, nM, dP, dM, bdP, bdM, limitedSigma(sigma));
  const int peelCount = std::min(4, height);
  constexpr int kTileWidth = 16;

  parallelFor(
      width,
      [&](const int xBegin, const int xEnd) {
        std::unique_ptr<double[]> valP(new double[static_cast<size_t>(height) * kTileWidth]);
        double mRing[5][kTileWidth];
        double initP[kTileWidth];
        double initM[kTileWidth];

        for (int tileX = xBegin; tileX < xEnd; tileX += kTileWidth) {
          const int tileW = std::min(kTileWidth, xEnd - tileX);
          const InIt firstRow(inBase + tileX);
          const InIt lastRow(inBase + static_cast<ptrdiff_t>(height - 1) * inputStride + tileX);
          for (int c = 0; c < tileW; ++c) {
            initP[c] = reader(firstRow[c]);
            initM[c] = reader(lastRow[c]);
          }

          // Forward sweep (top to bottom), peeling y < 4. Fixed kTileWidth stride keeps the
          // vertical recurrence vectorizable across adjacent columns.
          for (int y = 0; y < peelCount; ++y) {
            double* const vp = valP.get() + static_cast<size_t>(y) * kTileWidth;
            for (int c = 0; c < tileW; ++c) {
              double acc = 0.0;
              int i = 0;
              for (; i <= y; ++i) {
                const double prev = (i == 0) ? 0.0 : vp[-i * kTileWidth + c];
                const InIt srcRow(inBase + static_cast<ptrdiff_t>(y - i) * inputStride + tileX);
                acc += nP[i] * reader(srcRow[c]) - dP[i] * prev;
              }
              for (; i <= 4; ++i) {
                acc += (nP[i] - bdP[i]) * initP[c];
              }
              vp[c] = acc;
            }
          }
          const auto forwardRow = [&](const int y, const int cols) {
            double* const vp = valP.get() + static_cast<size_t>(y) * kTileWidth;
            const InIt r0(inBase + static_cast<ptrdiff_t>(y) * inputStride + tileX);
            const InIt r1(inBase + static_cast<ptrdiff_t>(y - 1) * inputStride + tileX);
            const InIt r2(inBase + static_cast<ptrdiff_t>(y - 2) * inputStride + tileX);
            const InIt r3(inBase + static_cast<ptrdiff_t>(y - 3) * inputStride + tileX);
            const InIt r4(inBase + static_cast<ptrdiff_t>(y - 4) * inputStride + tileX);
            for (int c = 0; c < cols; ++c) {
              double acc = nP[0] * reader(r0[c]);
              acc += nP[1] * reader(r1[c]) - dP[1] * vp[-kTileWidth + c];
              acc += nP[2] * reader(r2[c]) - dP[2] * vp[-2 * kTileWidth + c];
              acc += nP[3] * reader(r3[c]) - dP[3] * vp[-3 * kTileWidth + c];
              acc += nP[4] * reader(r4[c]) - dP[4] * vp[-4 * kTileWidth + c];
              vp[c] = acc;
            }
          };
          if (tileW == kTileWidth) {
            for (int y = peelCount; y < height; ++y) {
              forwardRow(y, kTileWidth);
            }
          } else {
            for (int y = peelCount; y < height; ++y) {
              forwardRow(y, tileW);
            }
          }

          // Backward sweep (bottom to top) using a 5-row L1 ring buffer for valM, fusing the
          // final write to intermediateImage.
          for (int k = 0; k < peelCount; ++k) {
            const int y = height - 1 - k;
            const int slot = k % 5;
            const double* const vp = valP.get() + static_cast<size_t>(y) * kTileWidth;
            float* const outRow = outBase + static_cast<size_t>(y) * static_cast<size_t>(outputStride) + tileX;
            for (int c = 0; c < tileW; ++c) {
              double acc = 0.0;
              int i = 0;
              for (; i <= k; ++i) {
                const double prev = (i == 0) ? 0.0 : mRing[(k - i) % 5][c];
                const InIt srcRow(inBase + static_cast<ptrdiff_t>(y + i) * inputStride + tileX);
                acc += nM[i] * reader(srcRow[c]) - dM[i] * prev;
              }
              for (; i <= 4; ++i) {
                acc += (nM[i] - bdM[i]) * initM[c];
              }
              mRing[slot][c] = acc;
              outRow[c] = static_cast<float>(vp[c] + acc);
            }
          }
          const auto backwardRow = [&](const int k, const int cols) {
            const int y = height - 1 - k;
            double* const cur = mRing[k % 5];
            const double* const m1 = mRing[(k + 4) % 5];
            const double* const m2 = mRing[(k + 3) % 5];
            const double* const m3 = mRing[(k + 2) % 5];
            const double* const m4 = mRing[(k + 1) % 5];
            const double* const vp = valP.get() + static_cast<size_t>(y) * kTileWidth;
            float* const outRow = outBase + static_cast<size_t>(y) * static_cast<size_t>(outputStride) + tileX;
            const InIt r0(inBase + static_cast<ptrdiff_t>(y) * inputStride + tileX);
            const InIt r1(inBase + static_cast<ptrdiff_t>(y + 1) * inputStride + tileX);
            const InIt r2(inBase + static_cast<ptrdiff_t>(y + 2) * inputStride + tileX);
            const InIt r3(inBase + static_cast<ptrdiff_t>(y + 3) * inputStride + tileX);
            const InIt r4(inBase + static_cast<ptrdiff_t>(y + 4) * inputStride + tileX);
            for (int c = 0; c < cols; ++c) {
              double acc = nM[0] * reader(r0[c]);
              acc += nM[1] * reader(r1[c]) - dM[1] * m1[c];
              acc += nM[2] * reader(r2[c]) - dM[2] * m2[c];
              acc += nM[3] * reader(r3[c]) - dM[3] * m3[c];
              acc += nM[4] * reader(r4[c]) - dM[4] * m4[c];
              cur[c] = acc;
              outRow[c] = static_cast<float>(vp[c] + acc);
            }
          };
          if (tileW == kTileWidth) {
            for (int k = peelCount; k < height; ++k) {
              backwardRow(k, kTileWidth);
            }
          } else {
            for (int k = peelCount; k < height; ++k) {
              backwardRow(k, tileW);
            }
          }
        }
      },
      kTileWidth);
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
    gauss_blur_impl::gaussBlurVerticalPassTiled(width, height, vSigma, input, inputStride, floatReader,
                                                intermediateImage.get(), intermediateStride);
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
