// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_IMAGEPROC_MAXWHITESPACEFINDER_H_
#define SCANTAILOR_IMAGEPROC_MAXWHITESPACEFINDER_H_

#include <QRect>
#include <QSize>
#include <algorithm>
#include <cstddef>
#include <functional>
#include <vector>

#include "BinaryImage.h"
#include "IntegralImage.h"
#include "NonCopyable.h"

namespace imageproc {
class BinaryImage;

/**
 * \brief Finds white rectangles in a binary image starting from the largest ones.
 */
class MaxWhitespaceFinder {
  DECLARE_NON_COPYABLE(MaxWhitespaceFinder)

 public:
  /** \see next() */
  enum ObstacleMode { AUTO_OBSTACLES, MANUAL_OBSTACLES };

  /**
   * \brief Constructor.
   *
   * \param img The image to find white regions in.
   * \param minSize The minimum dimensions of regions to find.
   */
  explicit MaxWhitespaceFinder(const BinaryImage& img, QSize minSize = QSize(1, 1));

  /**
   * \brief Constructor with customized rectangle ordering.
   *
   * \param comp A functor used to compare the "quality" of
   *        rectangles. It will be called like this:\n
   * \code
   * QRect lhs, rhs;
   * if (comp(lhs, rhs)) {
   *     // lhs is of less quality than rhs.
   * }
   * \endcode
   * The comparison functor must comply with the following
   * restriction:
   * \code
   * QRect rect, subrect;
   * if (rect.contains(subrect)) {
   *     assert(comp(rect, subrect) == false);
   * }
   * \endcode
   * That is, if one rectangle contains or is equal to another,
   * it can't have lesser quality.
   *
   * \param img The image to find white rectangles in.
   * \param minSize The minimum dimensions of regions to find.
   */
  template <typename QualityCompare>
  MaxWhitespaceFinder(QualityCompare comp, const BinaryImage& img, QSize minSize = QSize(1, 1));

  /**
   * \brief Mark a region as black.
   *
   * This will prevent further rectangles from covering this region.
   *
   * \param rect The rectangle to mark as black. It may exceed
   *        the image area.
   */
  void addObstacle(const QRect& obstacle);

  /**
   * \brief Find the next white rectangle.
   *
   * \param obstacleMode If set to AUTO_OBSTACLES, addObstacle()
   *        will be called automatically to prevent further rectangles
   *        from covering this region. If set to MANUAL_OBSTACLES,
   *        the caller is expected to call addObstacle() himself,
   *        not necessarily with the same rectangle returned by next().
   *        This mode allows finding partially overlapping rectangles
   *        (by adding reduced obstacles). There is no strict
   *        requirement to manually add an obstacle after calling
   *        this function with MANUAL_OBSTACLES.
   * \param maxIterations The maximum number of iterations to spend
   *        searching for the next maximal white rectangle.
   *        Reaching this limit without finding one will cause
   *        a null rectangle to be returned. You generally don't
   *        want to set this limit MAX_INT or similar, because
   *        some patterns (a pixel by pixel checkboard pattern for example)
   *        will take prohibitively long time to process.
   * \return A white rectangle, or a null rectangle, if no white
   *         rectangles confirming to the minimum size were found.
   */
  QRect next(ObstacleMode obstacleMode = AUTO_OBSTACLES, int maxIterations = 1000);

 private:
  class Region {
   public:
    Region(unsigned knownNewObstacles, const QRect& bounds)
        : m_knownNewObstacles(knownNewObstacles), m_bounds(bounds) {}

    Region(Region&&) = default;
    Region& operator=(Region&&) = default;

    const QRect& bounds() const { return m_bounds; }

    const std::vector<QRect>& obstacles() const { return m_obstacles; }

    void addObstacle(const QRect& obstacle) {
      const QRect intersected(obstacle.intersected(m_bounds));
      if (!intersected.isEmpty()) {
        m_obstacles.push_back(intersected);
      }
    }

    void addObstacles(const Region& otherRegion);

    void addNewObstacles(const std::vector<QRect>& newObstacles);

   private:
    unsigned m_knownNewObstacles;
    QRect m_bounds;
    std::vector<QRect> m_obstacles;
  };

  void pushRegion(Region region);

  template <typename Pred>
  QRect narrowRects(QRect& outerRect, QRect innerRect, Pred pred) const;

  void init(const BinaryImage& img);

  void subdivideUsingObstacles(const Region& region);

  void subdivideUsingRaster(const Region& region);

  void subdivide(const Region& region, QRect bounds, QRect pivot);

  void pushSubRegion(const Region& parentRegion, const QRect& bounds);

  QRect findPivotObstacle(const Region& region) const;

  QPoint findBlackPixelCloseToCenter(QRect nonWhiteRect) const;

  void narrowToBlackBoundary(QRect& outerRect, QRect& innerRect) const;

  bool tryResolveEdgeBlackPixel(const QRect& edgeRect,
                                QPoint onHit,
                                QPoint onMiss,
                                bool singlePixelSpan,
                                QPoint& result) const;

  QRect extendBlackPixelToBlackBox(QPoint pixel, QRect bounds) const;

  IntegralImage<unsigned> m_integralImg;
  std::function<bool(const QRect&, const QRect&)> m_qualityLess;
  std::vector<Region> m_queuedRegions;
  std::vector<QRect> m_newObstacles;
  QSize m_minSize;
};

template <typename QualityCompare>
MaxWhitespaceFinder::MaxWhitespaceFinder(const QualityCompare comp, const BinaryImage& img, const QSize minSize)
    : m_integralImg(img.size()),
      m_qualityLess(comp),
      m_minSize(std::max(1, minSize.width()), std::max(1, minSize.height())) {
  init(img);
}
}  // namespace imageproc
#endif  // ifndef SCANTAILOR_IMAGEPROC_MAXWHITESPACEFINDER_H_
