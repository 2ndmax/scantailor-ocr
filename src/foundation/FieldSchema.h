// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_FOUNDATION_FIELDSCHEMA_H_
#define SCANTAILOR_FOUNDATION_FIELDSCHEMA_H_

#include <QDomElement>
#include <QString>
#include <algorithm>
#include <concepts>
#include <functional>
#include <type_traits>

#include "XmlUnmarshaller.h"

namespace field_schema {
/**
 * A field descriptor backed by either a getter/setter pair or a pointer-to-member.
 * Lets one schema visitor drive JSON parsing/writing, XML serialization, and equality checks.
 */
template <typename Getter, typename Setter>
struct Property {
  Getter get;
  Setter set;

  template <typename T>
  decltype(auto) operator()(const T& object) const {
    return std::invoke(get, object);
  }
};

template <typename Getter, typename Setter>
auto property(Getter get, Setter set) {
  return Property<Getter, Setter>{get, set};
}

namespace detail {
template <typename T>
inline constexpr bool isProperty = false;

template <typename Getter, typename Setter>
inline constexpr bool isProperty<Property<Getter, Setter>> = true;

template <typename T>
concept PropertyAccessor = isProperty<std::decay_t<T>>;

template <typename Target, typename Access>
decltype(auto) getValue(const Target& target, const Access& access) {
  return std::invoke(access, target);
}

template <typename Target, typename Access, typename Value>
void setValue(Target& target, const Access& access, const Value& value) {
  if constexpr (PropertyAccessor<Access>) {
    std::invoke(access.set, target, value);
  } else {
    std::invoke(access, target) = value;
  }
}

template <typename Target>
struct EqualVisitor {
  const Target& lhs;
  const Target& rhs;
  bool equal = true;

  template <typename Access, typename... Rules>
  void operator()(const char*, Access access, Rules...) {
    if (equal) {
      // Compare stored settings exactly. Even adjacent representable values are distinct edits.
      equal = (getValue(lhs, access) == getValue(rhs, access));
    }
  }
};

template <typename Target>
struct XmlWriterVisitor {
  const Target& source;
  QDomElement& el;

  template <typename Access, typename... Rules>
  void operator()(const char* key, Access access, Rules...) {
    const auto value = getValue(source, access);
    using ValueT = std::decay_t<decltype(value)>;
    if constexpr (std::same_as<ValueT, bool>) {
      el.setAttribute(QLatin1String(key), value ? QStringLiteral("1") : QStringLiteral("0"));
    } else {
      el.setAttribute(QLatin1String(key), value);
    }
  }
};

template <typename Target>
struct XmlReaderVisitor {
  Target& target;
  const QDomElement& el;
  bool clampInt = true;
  bool boolNonZero = false;

  template <typename Access>
  void operator()(const char* key, Access access) {
    const auto current = getValue(target, access);
    using ValueT = std::decay_t<decltype(current)>;
    if constexpr (std::same_as<ValueT, bool>) {
      const QString raw = el.attribute(QLatin1String(key), QStringLiteral("0"));
      setValue(target, access, boolNonZero ? (raw != QLatin1String("0")) : (raw == QLatin1String("1")));
    } else if constexpr (std::integral<ValueT>) {
      bool ok = false;
      const int value = el.attribute(QLatin1String(key)).toInt(&ok);
      if (ok) {
        setValue(target, access, static_cast<ValueT>(value));
      }
    } else if constexpr (std::floating_point<ValueT>) {
      setValue(target, access, static_cast<ValueT>(XmlUnmarshaller::number(el, QLatin1String(key), current)));
    }
  }

  template <typename Access, typename MinT>
  void operator()(const char* key, Access access, MinT minVal) {
    const auto current = getValue(target, access);
    using ValueT = std::decay_t<decltype(current)>;
    if constexpr (std::integral<ValueT>) {
      bool ok = false;
      const int value = el.attribute(QLatin1String(key)).toInt(&ok);
      if (ok) {
        setValue(target, access, static_cast<ValueT>(clampInt ? std::max<int>(minVal, value) : value));
      }
    }
  }

  template <typename Access, typename MinT, typename MaxT>
  void operator()(const char* key, Access access, MinT minVal, MaxT maxVal) {
    const auto current = getValue(target, access);
    using ValueT = std::decay_t<decltype(current)>;
    if constexpr (std::integral<ValueT>) {
      bool ok = false;
      const int value = el.attribute(QLatin1String(key)).toInt(&ok);
      if (ok) {
        setValue(target, access, static_cast<ValueT>(clampInt ? std::clamp<int>(value, minVal, maxVal) : value));
      }
    } else if constexpr (std::floating_point<ValueT>) {
      setValue(target, access,
               static_cast<ValueT>(XmlUnmarshaller::numberInRange(el, QLatin1String(key), minVal, maxVal, current)));
    }
  }
};
}  // namespace detail

template <typename Target, typename Describe>
bool equal(const Target& lhs, const Target& rhs, Describe describe) {
  detail::EqualVisitor<Target> visitor{lhs, rhs, true};
  describe(visitor);
  return visitor.equal;
}

template <typename Target, typename Describe>
void writeXml(const Target& source, QDomElement& el, Describe describe) {
  detail::XmlWriterVisitor<Target> visitor{source, el};
  describe(visitor);
}

template <typename Target, typename Describe>
void readXml(Target& target,
             const QDomElement& el,
             Describe describe,
             const bool clampInt = true,
             const bool boolNonZero = false) {
  detail::XmlReaderVisitor<Target> visitor{target, el, clampInt, boolNonZero};
  describe(visitor);
}
}  // namespace field_schema

#endif  // ifndef SCANTAILOR_FOUNDATION_FIELDSCHEMA_H_
