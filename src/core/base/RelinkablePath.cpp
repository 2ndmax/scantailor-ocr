// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "RelinkablePath.h"

#include <QStringList>

RelinkablePath::RelinkablePath(const QString& path, Type type) : m_normalizedPath(normalize(path)), m_type(type) {}

QString RelinkablePath::normalize(const QString& path) {
  if (path.isEmpty()) {
    return QString();
  }

  QString frontSlashes(path);
  frontSlashes.replace(QChar('\\'), QLatin1String("/"));

  QStringList newComponents;
  auto opt = Qt::KeepEmptyParts;
  const auto components = frontSlashes.split(QChar('/'), opt);
  for (const QString& comp : components) {
    if (comp.isEmpty()) {
      if (newComponents.isEmpty()
#if _WIN32
          || (newComponents.size() == 1 && newComponents.front().isEmpty())
#endif
      ) {
        newComponents.push_back(comp);
      } else {
        // This will get rid of redundant slashes, including the trailing slash.
        continue;
      }
    } else if (comp == ".") {
      continue;
    } else if (comp == "..") {
      if (newComponents.isEmpty()) {
        return QString();  // Error.
      }
#if _WIN32
      if ((newComponents.size() >= 2) && newComponents[0].isEmpty() && newComponents[1].isEmpty()
          && (newComponents.size() <= 4)) {
        return QString();  // Error: cannot navigate above a UNC share root.
      }
#endif
      const QString& lastComp = newComponents.back();
      if (lastComp.isEmpty() || lastComp.endsWith(QChar(':'))) {
        return QString();  // Error.
      }
      newComponents.pop_back();
    } else {
      newComponents.push_back(comp);
    }
  }

  // Preserve root paths ("/" and drive roots like "C:/").
  if (newComponents.size() == 1) {
    const QString& only = newComponents.front();
    if (only.isEmpty()) {
      return QStringLiteral("/");
    }
    if (only.endsWith(QChar(':')) && frontSlashes.contains(QChar('/'))) {
      return only + QChar('/');
    }
  }
  return newComponents.join(QChar('/'));
}  // RelinkablePath::normalize
