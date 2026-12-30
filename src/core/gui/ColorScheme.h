// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_COLORSCHEME_H_
#define SCANTAILOR_CORE_COLORSCHEME_H_

#include <QColor>
#include <QHashFunctions>
#include <QString>
#include <unordered_map>

#include "NonCopyable.h"

class QStyle;
class QPalette;

class ColorScheme {
  DECLARE_NON_COPYABLE(ColorScheme)

 public:
  ColorScheme() = default;

  virtual ~ColorScheme() = default;

  virtual QStyle* getStyle() const = 0;

  virtual const QPalette* getPalette() const = 0;

  virtual const QString* getStyleSheet() const = 0;

  using ColorParams = std::unordered_map<QString, QColor>;

  /**
   * List of colors for elements that don't support styling.
   *
   * @return the list of colors to override the default values by the color scheme
   */
  virtual const ColorParams* getColorParams() const = 0;

  virtual bool hasRoundedCorners() const { return false; }
};

#endif  // SCANTAILOR_CORE_COLORSCHEME_H_
