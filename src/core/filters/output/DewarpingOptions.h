// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_DEWARPINGOPTIONS_H_
#define SCANTAILOR_OUTPUT_DEWARPINGOPTIONS_H_

#include <QString>
#include <QtXml/QDomElement>

namespace output {
enum DewarpingMode { OFF, AUTO, MANUAL, MARGINAL, TRAPEZOID };

class DewarpingOptions {
 public:
  explicit DewarpingOptions(DewarpingMode mode = OFF, bool needPostDeskew = true);

  explicit DewarpingOptions(const QDomElement& el);

  QDomElement toXml(QDomDocument& doc, const QString& name, bool includeResults = true) const;

  bool operator==(const DewarpingOptions& other) const;

  bool operator!=(const DewarpingOptions& other) const;

  DewarpingMode dewarpingMode() const;

  void setDewarpingMode(DewarpingMode mode);

  /** Whether the method finds the curves itself, each time the page is processed. */
  bool findsCurvesItself() const { return (m_mode == AUTO) || (m_mode == MARGINAL) || (m_mode == TRAPEZOID); }

  /**
   * Set while processing: the text lines of this page were too few for the method, so it stays undewarped.
   * It is a result of the processing and, like the post deskew angle, not compared as one of the options.
   */
  bool noModelFound() const { return m_noModelFound; }

  void setNoModelFound(bool found) { m_noModelFound = found; }

  bool needPostDeskew() const;

  void setPostDeskew(bool postDeskew);

  double getPostDeskewAngle() const;

  void setPostDeskewAngle(double postDeskewAngle);

  // "Even out letter widths": measure the letter widths on the dewarped page and correct them.
  bool evenOutLetterWidths() const { return m_evenOutLetterWidths; }

  void setEvenOutLetterWidths(bool on) { m_evenOutLetterWidths = on; }

  static DewarpingMode parseDewarpingMode(const QString& str);

  static QString formatDewarpingMode(DewarpingMode mode);

 private:
  DewarpingMode m_mode;
  bool m_needPostDeskew;
  double m_postDeskewAngle;
  bool m_evenOutLetterWidths;
  bool m_noModelFound;
};


inline void DewarpingOptions::setDewarpingMode(DewarpingMode mode) {
  DewarpingOptions::m_mode = mode;
}

inline void DewarpingOptions::setPostDeskew(bool postDeskew) {
  DewarpingOptions::m_needPostDeskew = postDeskew;
}

inline bool DewarpingOptions::needPostDeskew() const {
  return m_needPostDeskew;
}

inline double DewarpingOptions::getPostDeskewAngle() const {
  return m_postDeskewAngle;
}

inline void DewarpingOptions::setPostDeskewAngle(double postDeskewAngle) {
  m_postDeskewAngle = postDeskewAngle;
}

inline DewarpingMode DewarpingOptions::dewarpingMode() const {
  return m_mode;
}
}  // namespace output
#endif
