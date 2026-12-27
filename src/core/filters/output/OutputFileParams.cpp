// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OutputFileParams.h"

#include <QDateTime>
#include <QDomDocument>
#include <QFileInfo>
#include <QTimeZone>

namespace output {
QDateTime fileModificationTime(const QFileInfo& info) {
  // Epoch timestamps need no local time conversion on parallel output workers.
  return info.lastModified(QTimeZone::UTC);
}

OutputFileParams::OutputFileParams() : m_size(-1), m_modifiedTime(0) {}

OutputFileParams::OutputFileParams(const QFileInfo& fileInfo) : m_size(-1), m_modifiedTime(0) {
  if (fileInfo.exists()) {
    m_size = fileInfo.size();
    m_modifiedTime = fileModificationTime(fileInfo).toSecsSinceEpoch();
  }
}

OutputFileParams::OutputFileParams(const QDomElement& el) : m_size(-1), m_modifiedTime(0) {
  if (el.hasAttribute("size")) {
    bool ok = false;
    const qint64 size = el.attribute("size").toLongLong(&ok);
    if (ok && (size >= 0)) {
      m_size = size;
    }
  }
  if (el.hasAttribute("mtime")) {
    bool ok = false;
    const auto mtime = static_cast<time_t>(el.attribute("mtime").toLongLong(&ok));
    if (ok) {
      m_modifiedTime = mtime;
    }
  }
}

QDomElement OutputFileParams::toXml(QDomDocument& doc, const QString& name) const {
  if (isValid()) {
    QDomElement el(doc.createElement(name));
    el.setAttribute("size", QString::number(m_size));
    el.setAttribute("mtime", QString::number(m_modifiedTime));
    return el;
  } else {
    return QDomElement();
  }
}
}  // namespace output
