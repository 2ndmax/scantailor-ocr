// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_IMAGEPROC_SOBEL_H_
#define SCANTAILOR_IMAGEPROC_SOBEL_H_

/**
 * \file
 *
 * The Sobel operator treats a 2D grid of data points as a function f(x, y)
 * and approximates its gradient. It computes not the gradient itself,
 * but the gradient multiplied by 8.
 */

namespace imageproc {
/**
 * Computes approximation of the horizontal gradient component, that is
 * the partial derivative with respect to x (multiplied by 8).
 *
 * \tparam T The type used for intermediate calculations. Must be signed.
 * \param width Horizontal size of a grid. Zero or negative value
 *        will cause this function to return without doing anything.
 * \param height Vertical size of a grid. Zero or negative value
 *        will cause this function to return without doing anything.
 * \param src Pointer or a random access iterator to the top-left corner
 *        of the source grid.
 * \param srcStride The distance from a point on the source grid to the
 *        point directly below it, in terms of iterator difference.
 * \param srcReader A functor that gets passed a dereferenced iterator
 *        to the source grid and returns some type convertable to T.
 *        It's called like this:
 *        \code
 *        SrcIt src_it = ...;
 *        const T var(srcReader(*src_it));
 *        \endcode
 *        Consider using a lambda for constructing such a functor,
 *        possibly combined with one of the functors from ValueConf.h
 * \param tmp Pointer or a random access iterator to the top-left corner
 *        of the temporary grid. The temporary grid will have the same
 *        width and height as the source and destination grids.
 *        Having the destination grid also serve as a temporary grid
 *        is supported, provided it's able to store signed values.
 *        Having all 3 to be the same is supported as well, subject
 *        to the same condition.
 * \param tmpStride The distance from a point on the temporary grid to the
 *        point directly below it, in terms of iterator difference.
 * \param tmpWriter A functor that writes a value to the temporary grid.
 *        It's called like this:
 *        \code
 *        TmpIt tmp_it = ...;
 *        T val = ...;
 *        tmpWriter(*tmp_it, val);
 *        \endcode
 * \param tmpReader A functor that gets passed a dereferenced iterator
 *        to the temporary grid and returns some type convertable to T.
 *        See \p srcReader for more info.
 * \param dst Pointer or a random access iterator to the top-left corner
 *        of the destination grid.
 * \param dstStride The distance from a point on the destination grid to the
 *        point directly below it, in terms of iterator difference.
 * \param dstWriter A functor that writes a value to the destination grid.
 *        See \p tmpWriter for more info.
 */
template <typename T,
          typename SrcIt,
          typename TmpIt,
          typename DstIt,
          typename SrcReader,
          typename TmpWriter,
          typename TmpReader,
          typename DstWriter>
void horizontalSobel(int width,
                     int height,
                     SrcIt src,
                     int srcStride,
                     SrcReader srcReader,
                     TmpIt tmp,
                     int tmpStride,
                     TmpWriter tmpWriter,
                     TmpReader tmpReader,
                     DstIt dst,
                     int dstStride,
                     DstWriter dstWriter);


/**
 * \see horizontalSobel()
 */
template <typename T,
          typename SrcIt,
          typename TmpIt,
          typename DstIt,
          typename SrcReader,
          typename TmpWriter,
          typename TmpReader,
          typename DstWriter>
void verticalSobel(int width,
                   int height,
                   SrcIt src,
                   int srcStride,
                   SrcReader srcReader,
                   TmpIt tmp,
                   int tmpStride,
                   TmpWriter tmpWriter,
                   TmpReader tmpReader,
                   DstIt dst,
                   int dstStride,
                   DstWriter dstWriter);


namespace detail {
template <typename T, typename SrcIt, typename TmpIt, typename SrcReader, typename TmpWriter>
void sobelSmooth1D(const int lines,
                   const int lineLen,
                   SrcIt src,
                   const int srcLineStride,
                   const int srcStep,
                   SrcReader srcReader,
                   TmpIt tmp,
                   const int tmpLineStride,
                   const int tmpStep,
                   TmpWriter tmpWriter) {
  for (int l = 0; l < lines; ++l, src += srcLineStride, tmp += tmpLineStride) {
    SrcIt pSrc(src);
    TmpIt pTmp(tmp);
    T prev(srcReader(*pSrc));
    if (lineLen == 1) {
      tmpWriter(*pTmp, prev + prev + prev + prev);
      continue;
    }
    T mid(srcReader(pSrc[srcStep]));
    tmpWriter(*pTmp, prev + prev + prev + mid);
    for (int i = 1; i < lineLen - 1; ++i) {
      pSrc += srcStep;
      pTmp += tmpStep;
      const T next(srcReader(pSrc[srcStep]));
      tmpWriter(*pTmp, prev + mid + mid + next);
      prev = mid;
      mid = next;
    }
    pTmp += tmpStep;
    tmpWriter(*pTmp, prev + mid + mid + mid);
  }
}

template <typename T, typename TmpIt, typename DstIt, typename TmpReader, typename DstWriter>
void sobelDiff1D(const int lines,
                 const int lineLen,
                 TmpIt tmp,
                 const int tmpLineStride,
                 const int tmpStep,
                 TmpReader tmpReader,
                 DstIt dst,
                 const int dstLineStride,
                 const int dstStep,
                 DstWriter dstWriter) {
  for (int l = 0; l < lines; ++l, tmp += tmpLineStride, dst += dstLineStride) {
    TmpIt pTmp(tmp);
    DstIt pDst(dst);
    T prev(tmpReader(*pTmp));
    if (lineLen == 1) {
      dstWriter(*pDst, prev - prev);
      continue;
    }
    T mid(tmpReader(pTmp[tmpStep]));
    dstWriter(*pDst, mid - prev);
    for (int i = 1; i < lineLen - 1; ++i) {
      pTmp += tmpStep;
      pDst += dstStep;
      const T next(tmpReader(pTmp[tmpStep]));
      dstWriter(*pDst, next - prev);
      prev = mid;
      mid = next;
    }
    pDst += dstStep;
    dstWriter(*pDst, mid - prev);
  }
}
}  // namespace detail

template <typename T,
          typename SrcIt,
          typename TmpIt,
          typename DstIt,
          typename SrcReader,
          typename TmpWriter,
          typename TmpReader,
          typename DstWriter>
void horizontalSobel(const int width,
                     const int height,
                     SrcIt src,
                     int srcStride,
                     SrcReader srcReader,
                     TmpIt tmp,
                     const int tmpStride,
                     TmpWriter tmpWriter,
                     TmpReader tmpReader,
                     DstIt dst,
                     const int dstStride,
                     DstWriter dstWriter) {
  if ((width <= 0) || (height <= 0))
    return;
  detail::sobelSmooth1D<T>(width, height, src, 1, srcStride, srcReader, tmp, 1, tmpStride, tmpWriter);
  detail::sobelDiff1D<T>(height, width, tmp, tmpStride, 1, tmpReader, dst, dstStride, 1, dstWriter);
}

template <typename T,
          typename SrcIt,
          typename TmpIt,
          typename DstIt,
          typename SrcReader,
          typename TmpWriter,
          typename TmpReader,
          typename DstWriter>
void verticalSobel(const int width,
                   const int height,
                   SrcIt src,
                   int srcStride,
                   SrcReader srcReader,
                   TmpIt tmp,
                   const int tmpStride,
                   TmpWriter tmpWriter,
                   TmpReader tmpReader,
                   DstIt dst,
                   const int dstStride,
                   DstWriter dstWriter) {
  if ((width <= 0) || (height <= 0))
    return;
  detail::sobelSmooth1D<T>(height, width, src, srcStride, 1, srcReader, tmp, tmpStride, 1, tmpWriter);
  detail::sobelDiff1D<T>(width, height, tmp, 1, tmpStride, tmpReader, dst, 1, dstStride, dstWriter);
}
}  // namespace imageproc
#endif  // ifndef SCANTAILOR_IMAGEPROC_SOBEL_H_
