// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_SELECT_CONTENT_DETECTIONOPTIONS_H_
#define SCANTAILOR_SELECT_CONTENT_DETECTIONOPTIONS_H_

#include "FieldSchema.h"

class QDomDocument;
class QDomElement;
class QString;

namespace select_content {
/**
 * Settings of the automatic content box detection (adopted from ScanTailor Spectre).
 * The defaults reproduce the detection as it was before these settings existed. Each page keeps
 * the ones its content box was detected with (Params); pages without them take the start values
 * of the project (DefaultParams::SelectContentParams).
 */
class DetectionOptions {
 public:
  static constexpr int DEFAULT_FILL_FACTOR = 65;
  static constexpr int MIN_FILL_FACTOR = 30;
  static constexpr int MAX_FILL_FACTOR = 100;
  static constexpr int DEFAULT_BORDER_TOLERANCE = 0;
  static constexpr int MAX_BORDER_TOLERANCE = 100;

  DetectionOptions() = default;

  DetectionOptions(int fillFactor, int borderTolerance, bool ignorePageBox)
      : m_fillFactor(fillFactor), m_borderTolerance(borderTolerance), m_ignorePageBox(ignorePageBox) {}

  /** Missing or invalid attributes take the defaults. */
  explicit DetectionOptions(const QDomElement& el);

  /** Stores the values as attributes of \p el. */
  void toXml(QDomElement& el) const;

  /**
   * In percent. The highest share of black pixels a text line may have. Higher values keep
   * pictures and dark areas as content; from 86 % on, shadows are no longer subtracted, and
   * from 95 % on, the whole page box is taken as content.
   */
  int fillFactor() const { return m_fillFactor; }

  void setFillFactor(int fillFactor) { m_fillFactor = fillFactor; }

  /**
   * In percent. How much of the content touching the image border is kept. 0 removes it as far
   * as before (up to a quarter of the shorter image side), 100 removes only the border itself.
   */
  int borderTolerance() const { return m_borderTolerance; }

  void setBorderTolerance(int borderTolerance) { m_borderTolerance = borderTolerance; }

  /**
   * Search for content in the whole image. Otherwise everything outside the page box is masked
   * first, which removes text touching the page box together with the border. The content box
   * is kept inside the page box either way.
   */
  bool ignorePageBox() const { return m_ignorePageBox; }

  void setIgnorePageBox(bool ignorePageBox) { m_ignorePageBox = ignorePageBox; }

  static constexpr auto fields = [](auto& f) {
    using D = DetectionOptions;
    f("fillFactor", field_schema::property(&D::fillFactor, &D::setFillFactor), D::MIN_FILL_FACTOR, D::MAX_FILL_FACTOR);
    f("borderTolerance", field_schema::property(&D::borderTolerance, &D::setBorderTolerance), 0,
      D::MAX_BORDER_TOLERANCE);
    f("ignorePageBox", field_schema::property(&D::ignorePageBox, &D::setIgnorePageBox));
  };

  bool operator==(const DetectionOptions& other) const { return field_schema::equal(*this, other, fields); }

  bool operator!=(const DetectionOptions& other) const { return !(*this == other); }

 private:
  int m_fillFactor = DEFAULT_FILL_FACTOR;
  int m_borderTolerance = DEFAULT_BORDER_TOLERANCE;
  bool m_ignorePageBox = false;
};
}  // namespace select_content
#endif  // ifndef SCANTAILOR_SELECT_CONTENT_DETECTIONOPTIONS_H_
