// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_MATH_LINEARSOLVER_H_
#define SCANTAILOR_MATH_LINEARSOLVER_H_

#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <limits>
#include <memory>
#include <stdexcept>

/**
 * \brief Solves Ax = b using LU decomposition.
 *
 * Overdetermined systems are supported. Solving them will succeed
 * provided the system is consistent.
 *
 * \note All matrices are assumed to be in column-major order.
 *
 * \see MatrixCalc
 */
class LinearSolver {
  // Member-wise copying is OK.
 public:
  /*
   * \throw std::runtime_error If rows_AB < cols_A_rows_X.
   */
  LinearSolver(size_t rows_AB, size_t cols_A_rows_X, size_t cols_BX);

  /**
   * \brief Solves Ax = b
   *
   * \param A Matrix A.
   * \param X Matrix (or vector) X. Results will be written here.
   * \param B Matrix (or vector) B. It's allowed to pass the same pointer for X and B.
   * \param tbuffer Temporary buffer of at least "cols(A) * (rows(B) + cols(B))" T elements.
   * \param pbuffer Temporary buffer of at least "rows(B)" size_t elements.
   *
   * \throw std::runtime_error If the system can't be solved.
   */
  template <std::floating_point T>
  void solve(const T* A, T* X, const T* B, T* tbuffer, size_t* pbuffer) const;

  /**
   * \brief A simplified version of the one above.
   *
   * In this version, buffers are allocated internally.
   */
  template <std::floating_point T>
  void solve(const T* A, T* X, const T* B) const;

 private:
  template <std::floating_point T>
  T copyMatrixAndComputePivotThreshold(const T* A, T* luData, size_t* perm) const;

  template <std::floating_point T>
  size_t findPivotRow(const T* pCol, const size_t* perm, size_t startRow) const;

  template <std::floating_point T>
  void eliminateBelowPivot(T* pCol, const size_t* perm, size_t colIdx, const T* pPivot) const;

  template <std::floating_point T>
  void decomposeLU(T* luData, size_t* perm, T pivotThreshold) const;

  template <std::floating_point T>
  void solveForwardColumn(const T* luData, const size_t* perm, const T* pBCol, T* pYCol, T epsilon) const;

  template <std::floating_point T>
  void solveForward(const T* luData, const size_t* perm, const T* B, T* yData, T epsilon) const;

  template <std::floating_point T>
  void solveBackwardColumn(const T* luData, const size_t* perm, const T* pYCol, T* pXCol) const;

  template <std::floating_point T>
  void solveBackward(const T* luData, const size_t* perm, const T* yData, T* X) const;

  size_t m_rowsAB;
  size_t m_colsArowsX;
  // REVIEW-NOTE (2026-10): no non-template member reads m_colsBX -> clang reports an unused private field.
  // Not fixed because the solve() templates in this header read it.
  size_t m_colsBX;
};


template <std::floating_point T>
T LinearSolver::copyMatrixAndComputePivotThreshold(const T* A, T* luData, size_t* perm) const {
  using namespace std;  // To catch different overloads of std::abs()
  const T epsilon(std::sqrt(numeric_limits<T>::epsilon()));
  const size_t num_elements_A = m_rowsAB * m_colsArowsX;

  // Copy this matrix to lu.
  T largestAbsEntry = T();
  for (size_t i = 0; i < num_elements_A; ++i) {
    if (!std::isfinite(A[i])) {
      throw std::runtime_error("LinearSolver: non-finite matrix entry");
    }
    luData[i] = A[i];
    largestAbsEntry = std::max(largestAbsEntry, T(std::abs(A[i])));
  }

  for (size_t i = 0; i < m_rowsAB; ++i) {
    perm[i] = i;
  }

  // A pivot counts as zero below the usual rank tolerance, relative to the largest entry, so that
  // a system with small entries isn't taken for singular. It is never above the former absolute
  // threshold: the least squares fits (PolynomialSurface and others) solve ill-conditioned normal
  // equations and silently keep zero coefficients when the solver gives up.
  return std::min(epsilon, numeric_limits<T>::epsilon() * T(m_rowsAB) * largestAbsEntry);
}

template <std::floating_point T>
size_t LinearSolver::findPivotRow(const T* pCol, const size_t* perm, const size_t startRow) const {
  using namespace std;
  size_t virtPivotRow = startRow;
  T largestAbsPivot(std::abs(pCol[perm[startRow]]));
  for (size_t j = startRow + 1; j < m_rowsAB; ++j) {
    const T absPivot(std::abs(pCol[perm[j]]));
    if (absPivot > largestAbsPivot) {
      largestAbsPivot = absPivot;
      virtPivotRow = j;
    }
  }
  return virtPivotRow;
}

template <std::floating_point T>
void LinearSolver::eliminateBelowPivot(T* pCol, const size_t* perm, const size_t colIdx, const T* pPivot) const {
  const T rPivot(T(1) / *pPivot);
  for (size_t j = colIdx + 1; j < m_rowsAB; ++j) {
    const T* p1 = pPivot;
    T* p2 = pCol + perm[j];
    // Only exact zeros are skipped: what matters is the factor, at most 1 thanks to the
    // pivot choice, not the size of the entry. Skipping small entries gave wrong results.
    if (*p2 == T()) {
      continue;
    }

    const T factor(*p2 * rPivot);
    *p2 = factor;  // Factor goes into L, zero goes into U.
    // Transform the rest of the row.
    // REVIEW-NOTE (2026-10): an element of luData that was never written -> *p1 is garbage
    // (clang-analyzer UndefinedBinaryOperatorResult). Not fixed because all m_rowsAB * m_colsArowsX elements
    // are copied from A above, and p1 stays in the pivot row of the columns below m_colsArowsX.
    for (size_t col = colIdx + 1; col < m_colsArowsX; ++col) {
      p1 += m_rowsAB;
      p2 += m_rowsAB;
      *p2 -= *p1 * factor;
    }
  }
}

template <std::floating_point T>
void LinearSolver::decomposeLU(T* luData, size_t* perm, const T pivotThreshold) const {
  using namespace std;
  T* pCol = luData;
  for (size_t i = 0; i < m_colsArowsX; ++i, pCol += m_rowsAB) {
    const size_t virtPivotRow = findPivotRow(pCol, perm, i);
    const T largestAbsPivot(std::abs(pCol[perm[virtPivotRow]]));

    // Also catches an all-zero or NaN matrix, whose threshold or pivot comparison is false.
    if (!(largestAbsPivot > pivotThreshold)) {
      throw std::runtime_error("LinearSolver: not a full rank matrix");
    }

    const size_t physPivotRow(perm[virtPivotRow]);
    perm[virtPivotRow] = perm[i];
    perm[i] = physPivotRow;

    const T* const pPivot = pCol + physPivotRow;
    eliminateBelowPivot(pCol, perm, i, pPivot);
  }
}

template <std::floating_point T>
void LinearSolver::solveForwardColumn(const T* luData, const size_t* perm, const T* pBCol, T* pYCol, const T epsilon)
    const {
  using namespace std;
  // REVIEW-NOTE (2026-10): a physRow >= m_rowsAB -> pBCol[physRow] reads past the end of B (clang-analyzer
  // ArrayBound, both loops below). Not fixed because perm starts as 0..m_rowsAB-1 and is only permuted by swaps,
  // and B holds m_rowsAB rows per column (the rows of A and B, see the constructor).
  size_t virtRow = 0;
  for (; virtRow < m_colsArowsX; ++virtRow) {
    const int physRow = static_cast<int>(perm[virtRow]);
    T right(pBCol[physRow]);
    if (!std::isfinite(right)) {
      throw std::runtime_error("LinearSolver: non-finite right-hand side");
    }

    // Move already calculated factors to the right side.
    const T* pLu = luData + physRow;
    // Go left to right, stop at diagonal.
    for (size_t luCol = 0; luCol < virtRow; ++luCol) {
      right -= *pLu * pYCol[luCol];
      pLu += m_rowsAB;
    }

    // We assume L has ones on the diagonal, so no division here.
    pYCol[virtRow] = right;
  }

  // Continue below the square part (if any).
  for (; virtRow < m_rowsAB; ++virtRow) {
    const int physRow = static_cast<int>(perm[virtRow]);
    T right(pBCol[physRow]);
    if (!std::isfinite(right)) {
      throw std::runtime_error("LinearSolver: non-finite right-hand side");
    }

    // Move everything to the right side, then verify it's zero, relative to the size
    // of the terms: their rounding errors grow with them. Never stricter than the former
    // absolute threshold.
    T magnitude(std::abs(right));
    const T* pLu = luData + physRow;
    // Go left to right all the way.
    for (size_t luCol = 0; luCol < m_colsArowsX; ++luCol) {
      const T term(*pLu * pYCol[luCol]);
      right -= term;
      magnitude += std::abs(term);
      pLu += m_rowsAB;
    }
    if (!(std::abs(right) <= epsilon * std::max(T(1), magnitude))) {
      throw std::runtime_error("LinearSolver: inconsistent overdetermined system");
    }
  }
}

template <std::floating_point T>
void LinearSolver::solveForward(const T* luData, const size_t* perm, const T* B, T* yData, const T epsilon) const {
  T* pYCol = yData;
  const T* pBCol = B;
  for (size_t yCol = 0; yCol < m_colsBX; ++yCol) {
    solveForwardColumn(luData, perm, pBCol, pYCol, epsilon);
    pYCol += m_colsArowsX;
    pBCol += m_rowsAB;
  }
}

template <std::floating_point T>
void LinearSolver::solveBackwardColumn(const T* luData, const size_t* perm, const T* pYCol, T* pXCol) const {
  const T* pLuLastCol = luData + (m_colsArowsX - 1) * m_rowsAB;
  for (int virtRow = static_cast<int>(m_colsArowsX - 1); virtRow >= 0; --virtRow) {
    T right(pYCol[virtRow]);

    // Move already calculated factors to the right side.
    const T* pLu = pLuLastCol + perm[virtRow];
    // Go right to left, stop at diagonal.
    for (int luCol = static_cast<int>(m_colsArowsX - 1); luCol > virtRow; --luCol) {
      right -= *pLu * pXCol[luCol];
      pLu -= m_rowsAB;
    }
    pXCol[virtRow] = right / *pLu;
  }
}

template <std::floating_point T>
void LinearSolver::solveBackward(const T* luData, const size_t* perm, const T* yData, T* X) const {
  T* pXCol = X;
  const T* pYCol = yData;
  for (size_t xCol = 0; xCol < m_colsBX; ++xCol) {
    solveBackwardColumn(luData, perm, pYCol, pXCol);
    pXCol += m_colsArowsX;
    pYCol += m_colsArowsX;
  }
}

template <std::floating_point T>
void LinearSolver::solve(const T* A, T* X, const T* B, T* tbuffer, size_t* pbuffer) const {
  const T epsilon(std::sqrt(std::numeric_limits<T>::epsilon()));
  const size_t num_elements_A = m_rowsAB * m_colsArowsX;

  T* const luData = tbuffer;                  // Dimensions: m_rowsAB, m_colsArowsX
  T* const yData = tbuffer + num_elements_A;  // Dimensions: m_colsArowsX, m_colsBX
  size_t* const perm = pbuffer;               // Maps virtual row numbers to physical ones.

  const T pivotThreshold = copyMatrixAndComputePivotThreshold(A, luData, perm);
  decomposeLU(luData, perm, pivotThreshold);
  solveForward(luData, perm, B, yData, epsilon);
  solveBackward(luData, perm, yData, X);
}  // LinearSolver::solve

template <std::floating_point T>
void LinearSolver::solve(const T* A, T* X, const T* B) const {
  std::unique_ptr<T[]> tbuffer(new T[m_colsArowsX * (m_rowsAB + m_colsBX)]);
  std::unique_ptr<size_t[]> pbuffer(new size_t[m_rowsAB]);

  solve(A, X, B, tbuffer.get(), pbuffer.get());
}

#endif  // ifndef SCANTAILOR_MATH_LINEARSOLVER_H_
