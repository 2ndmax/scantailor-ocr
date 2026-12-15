// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_PROJECTPROFILE_H_
#define SCANTAILOR_CORE_PROJECTPROFILE_H_

#include <QDomDocument>

#include "DefaultParams.h"
#include "ProcessingOptions.h"

/** A profile initializes two independent parts of a project. Only .stp files nest them. */
struct ProjectProfile {
  DefaultParams defaults;
  ProcessingOptions processingOptions;

  ProjectProfile() = default;

  explicit ProjectProfile(const QDomElement& el)
      : defaults(el), processingOptions(el.namedItem("processing-options").toElement(), ProcessingOptions()) {}

  QDomElement toXml(QDomDocument& doc, const QString& name) const {
    QDomElement el = defaults.toXml(doc, name);
    el.appendChild(processingOptions.toXml(doc, "processing-options"));
    return el;
  }
};

#endif  // SCANTAILOR_CORE_PROJECTPROFILE_H_
