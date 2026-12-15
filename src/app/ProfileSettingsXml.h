// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_PROFILESETTINGSXML_H_
#define SCANTAILOR_APP_PROFILESETTINGSXML_H_

#include <QDomDocument>

/** Compare a profile or either of its parts at the precision used for saving. */
template <typename Settings>
QString profileSettingsXml(const Settings& settings) {
  QDomDocument doc;
  doc.appendChild(settings.toXml(doc, "profile"));
  return doc.toString();
}

#endif  // SCANTAILOR_APP_PROFILESETTINGSXML_H_
