// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_DEVIATIONPROVIDER_H_
#define SCANTAILOR_CORE_DEVIATIONPROVIDER_H_

#include <foundation/NonCopyable.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <mutex>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

/**
 * Keeps a value per key and tells how far a single value is off the mean of all of them.
 *
 * Values are written from the worker threads (through the filter settings) and read from the
 * GUI thread while sorting thumbnails, so every public member function is guarded by m_mutex.
 */
template <typename K, typename Hash = std::hash<K>>
class DeviationProvider {
  DECLARE_NON_COPYABLE(DeviationProvider)
 public:
  DeviationProvider() = default;

  /**
   * A value is deviant if it is farther off the mean than \p coefficient standard deviations and
   * than \p threshold. The threshold is a percentage of the mean, or with setAbsoluteThreshold()
   * in the unit of the values.
   */
  bool isDeviant(const K& key, double coefficient = 1.0, double threshold = 0.0, bool defaultVal = false) const;

  /**
   * How far the value of \p key is off the mean; 0 while there are too few values for the
   * statistics, and -1 for an unknown key or a key without a value.
   */
  double getDeviationValue(const K& key) const;

  /**
   * Returns the deviation values of \p lhs and \p rhs evaluated against the same mean under a
   * single lock, so concurrent updates cannot mix old and new statistics in one comparison.
   */
  std::pair<double, double> getDeviationValues(const K& lhs, const K& rhs) const;

  /**
   * Returns a consistent snapshot of the deviation values for all \p keys under a single lock,
   * suitable for sorting without violating strict weak ordering during concurrent updates.
   */
  std::unordered_map<K, double, Hash> snapshotDeviationValues(std::span<const K> keys) const;

  void addOrUpdate(const K& key, double value);

  void remove(const K& key);

  void clear();

  /**
   * For values around zero, like angles, a percentage of the mean would be no threshold at all.
   */
  void setAbsoluteThreshold(bool absolute);

 protected:
  /** Recomputes the cached statistics. Must be called with m_mutex held. */
  void update() const;

  bool needsUpdate() const {
    const std::lock_guard<std::mutex> locker(m_mutex);
    return m_needUpdate;
  }

 private:
  double getDeviationValueLocked(const K& key) const;
  /**
   * Mean and standard deviation don't say anything useful below this many known values, and
   * the standard deviation isn't even defined for less than two of them.
   */
  static constexpr std::size_t MIN_VALUES_FOR_STATISTICS = 3;

  mutable std::mutex m_mutex;
  std::unordered_map<K, double, Hash> m_keyValueMap;
  bool m_absoluteThreshold = false;

  // Cached values.
  mutable bool m_needUpdate = false;
  mutable bool m_statisticsValid = false;
  mutable double m_meanValue = 0.0;
  mutable double m_standardDeviation = 0.0;
};

template <typename K, typename Hash>
bool DeviationProvider<K, Hash>::isDeviant(const K& key, double coefficient, double threshold, bool defaultVal) const {
  const std::lock_guard<std::mutex> locker(m_mutex);

  const auto it = m_keyValueMap.find(key);
  if (it == m_keyValueMap.end()) {
    return false;
  }

  const double value = it->second;
  if (std::isnan(value)) {
    return defaultVal;
  }

  update();
  if (!m_statisticsValid) {
    // Too few pages have been processed to tell a deviant one from the rest.
    return false;
  }
  const double minDeviation = m_absoluteThreshold ? threshold : (threshold / 100) * m_meanValue;
  return (std::abs(value - m_meanValue) > std::max((coefficient * m_standardDeviation), minDeviation));
}

template <typename K, typename Hash>
double DeviationProvider<K, Hash>::getDeviationValueLocked(const K& key) const {
  const auto it = m_keyValueMap.find(key);
  if (it == m_keyValueMap.end()) {
    return -1.0;
  }

  const double value = it->second;
  if (std::isnan(value)) {
    return -1.0;
  }

  update();
  if (!m_statisticsValid) {
    return .0;
  }
  return std::abs(value - m_meanValue);
}

template <typename K, typename Hash>
double DeviationProvider<K, Hash>::getDeviationValue(const K& key) const {
  const std::lock_guard<std::mutex> locker(m_mutex);
  return getDeviationValueLocked(key);
}

template <typename K, typename Hash>
std::pair<double, double> DeviationProvider<K, Hash>::getDeviationValues(const K& lhs, const K& rhs) const {
  const std::lock_guard<std::mutex> locker(m_mutex);
  return {getDeviationValueLocked(lhs), getDeviationValueLocked(rhs)};
}

template <typename K, typename Hash>
std::unordered_map<K, double, Hash> DeviationProvider<K, Hash>::snapshotDeviationValues(std::span<const K> keys) const {
  const std::lock_guard<std::mutex> locker(m_mutex);
  std::unordered_map<K, double, Hash> result;
  result.reserve(keys.size());
  for (const K& key : keys) {
    result.emplace(key, getDeviationValueLocked(key));
  }
  return result;
}

template <typename K, typename Hash>
void DeviationProvider<K, Hash>::addOrUpdate(const K& key, const double value) {
  const std::lock_guard<std::mutex> locker(m_mutex);
  const auto [it, inserted] = m_keyValueMap.try_emplace(key, value);
  if (!inserted) {
    if ((it->second == value) || (std::isnan(it->second) && std::isnan(value))) {
      return;
    }
    it->second = value;
  }
  m_needUpdate = true;
}

template <typename K, typename Hash>
void DeviationProvider<K, Hash>::remove(const K& key) {
  const std::lock_guard<std::mutex> locker(m_mutex);

  if (m_keyValueMap.erase(key) > 0) {
    m_needUpdate = true;
  }
}

template <typename K, typename Hash>
void DeviationProvider<K, Hash>::update() const {
  if (!m_needUpdate) {
    return;
  }
  // Whatever we work out below (statistics or the lack of them) is valid until the next write.
  m_needUpdate = false;

  std::size_t count = 0;
  {
    double sum = .0;
    for (const auto& [key, value] : m_keyValueMap) {
      if (!std::isnan(value)) {
        sum += value;
        count++;
      }
    }
    // Only known values count here - the map may well be larger and still hold too few of them.
    if (count < MIN_VALUES_FOR_STATISTICS) {
      m_statisticsValid = false;
      m_meanValue = 0.0;
      m_standardDeviation = 0.0;
      return;
    }
    m_meanValue = sum / static_cast<double>(count);
  }

  {
    double differencesSum = .0;
    for (const auto& [key, value] : m_keyValueMap) {
      if (!std::isnan(value)) {
        differencesSum += std::pow(value - m_meanValue, 2);
      }
    }
    m_standardDeviation = std::sqrt(differencesSum / static_cast<double>(count - 1));
  }

  m_statisticsValid = true;
}

template <typename K, typename Hash>
void DeviationProvider<K, Hash>::setAbsoluteThreshold(const bool absolute) {
  const std::lock_guard<std::mutex> locker(m_mutex);

  m_absoluteThreshold = absolute;
}

template <typename K, typename Hash>
void DeviationProvider<K, Hash>::clear() {
  const std::lock_guard<std::mutex> locker(m_mutex);

  m_keyValueMap.clear();

  m_needUpdate = false;
  m_statisticsValid = false;
  m_meanValue = 0.0;
  m_standardDeviation = 0.0;
}

#endif  // SCANTAILOR_CORE_DEVIATIONPROVIDER_H_
