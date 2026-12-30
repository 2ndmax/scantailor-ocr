// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_ZONES_EDITABLEZONESET_H_
#define SCANTAILOR_ZONES_EDITABLEZONESET_H_

#include <QObject>
#include <cstddef>
#include <iterator>
#include <list>
#include <memory>
#include <unordered_map>

#include "EditableSpline.h"
#include "PropertySet.h"

class EditableZoneSet : public QObject {
  Q_OBJECT
 private:
  using ZoneItem = std::pair<EditableSpline::Ptr, std::shared_ptr<PropertySet>>;
  using ZoneItemList = std::list<ZoneItem>;
  using ZoneItemMap = std::unordered_map<EditableSpline::Ptr, ZoneItemList::iterator>;

 public:
  class const_iterator;

  class Zone {
    friend class EditableZoneSet::const_iterator;

   public:
    Zone() = default;

    const EditableSpline::Ptr& spline() const { return m_iter->first; }

    const std::shared_ptr<PropertySet>& properties() const { return m_iter->second; }

   private:
    explicit Zone(ZoneItemList::const_iterator it) : m_iter(it) {}

    ZoneItemList::const_iterator m_iter;
  };

  class const_iterator {
    friend class EditableZoneSet;

   public:
    using iterator_category = std::bidirectional_iterator_tag;
    using value_type = const Zone;
    using difference_type = std::ptrdiff_t;
    using pointer = const Zone*;
    using reference = const Zone&;

    const_iterator() = default;

    reference operator*() const { return m_zone; }

    pointer operator->() const { return &m_zone; }

    const_iterator& operator++() {
      ++m_zone.m_iter;
      return *this;
    }

    const_iterator operator++(int) {
      const_iterator copy(*this);
      ++(*this);
      return copy;
    }

    const_iterator& operator--() {
      --m_zone.m_iter;
      return *this;
    }

    const_iterator operator--(int) {
      const_iterator copy(*this);
      --(*this);
      return copy;
    }

    bool operator==(const const_iterator& other) const { return m_zone.m_iter == other.m_zone.m_iter; }

    bool operator!=(const const_iterator& other) const { return m_zone.m_iter != other.m_zone.m_iter; }

   private:
    explicit const_iterator(ZoneItemList::const_iterator it) : m_zone(it) {}

    Zone m_zone;
  };

  using iterator = const_iterator;

  EditableZoneSet();

  const_iterator begin() const { return iterator(m_zoneItems.begin()); }

  const_iterator end() const { return iterator(m_zoneItems.end()); }

  const PropertySet& defaultProperties() const { return m_defaultProps; }

  void setDefaultProperties(const PropertySet& props);

  void addZone(const EditableSpline::Ptr& spline);

  void addZone(const EditableSpline::Ptr& spline, const PropertySet& props);

  void removeZone(const EditableSpline::Ptr& spline);

  void commit();

  std::shared_ptr<PropertySet> propertiesFor(const EditableSpline::Ptr& spline);

  std::shared_ptr<const PropertySet> propertiesFor(const EditableSpline::Ptr& spline) const;

 signals:

  void committed();

 private:
  ZoneItemList m_zoneItems;
  ZoneItemMap m_zoneIndex;
  PropertySet m_defaultProps;
};

#endif  // ifndef SCANTAILOR_ZONES_EDITABLEZONESET_H_
