// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_TWAIN_HELPER_REQUESTJSON_H_
#define SCANTAILOR_TWAIN_HELPER_REQUESTJSON_H_

#include <cmath>
#include <cstdint>
#include <limits>
#include <nlohmann/json.hpp>
#include <string>

namespace twain_helper {

using JsonObject = nlohmann::json;

struct PreviewParams {
  std::string output;
  double dpi = 100.0;
};

struct ScanParams {
  std::string output;
  double dpi = 300.0;
  std::string color = "rgb";
  bool showUI = false;
  bool hasArea = false;
  double areaMm[4] = {0.0, 0.0, 0.0, 0.0};
};

inline bool parseRequestObject(const std::string& line, JsonObject& out) {
  try {
    out = nlohmann::json::parse(line, nullptr, /*allow_exceptions=*/false);
  } catch (const nlohmann::json::exception&) {
    out = JsonObject{};
    return false;
  }
  return !out.is_discarded() && out.is_object();
}

inline std::string getString(const JsonObject& obj, const char* key, const std::string& def = {}) {
  const auto it = obj.find(key);
  if (it == obj.end() || !it->is_string()) {
    return def;
  }
  return it->get_ref<const std::string&>();
}

inline bool getBool(const JsonObject& obj, const char* key, bool def = false) {
  const auto it = obj.find(key);
  if (it == obj.end() || !it->is_boolean()) {
    return def;
  }
  return it->get<bool>();
}

inline double getDouble(const JsonObject& obj, const char* key, double def = 0.0) {
  const auto it = obj.find(key);
  if (it == obj.end() || !it->is_number()) {
    return def;
  }
  const double val = it->get<double>();
  return std::isfinite(val) ? val : def;
}

inline int64_t getInt64(const JsonObject& obj, const char* key, int64_t def = 0) {
  const auto it = obj.find(key);
  if (it == obj.end() || !it->is_number()) {
    return def;
  }
  // Check unsigned before signed because is_number_integer() is also true for uint64_t.
  if (it->is_number_unsigned()) {
    const uint64_t u = it->get<uint64_t>();
    if (u > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
      return def;
    }
    return static_cast<int64_t>(u);
  }
  if (it->is_number_integer()) {
    return it->get<int64_t>();
  }
  const double d = it->get<double>();
  constexpr double kMinInt64 = -9223372036854775808.0;
  constexpr double kMaxInt64Exclusive = 9223372036854775808.0;
  if (!std::isfinite(d) || d < kMinInt64 || d >= kMaxInt64Exclusive) {
    return def;
  }
  return static_cast<int64_t>(std::llround(d));
}

inline std::string parseOpenSource(const JsonObject& req) {
  return getString(req, "source");
}

inline PreviewParams parsePreviewParams(const JsonObject& req) {
  PreviewParams p;
  p.output = getString(req, "output");
  p.dpi = getDouble(req, "dpi", 100.0);
  if (p.dpi <= 0.0) {
    p.dpi = 100.0;
  }
  return p;
}

inline ScanParams parseScanParams(const JsonObject& req, double physWidthMm, double physHeightMm) {
  ScanParams p;
  p.output = getString(req, "output");
  p.dpi = getDouble(req, "dpi", 300.0);
  p.color = getString(req, "color", "rgb");
  p.showUI = getBool(req, "showUI", false);
  p.areaMm[2] = physWidthMm;
  p.areaMm[3] = physHeightMm;

  const auto areaIt = req.find("areaMm");
  if (areaIt != req.end() && areaIt->is_array() && areaIt->size() == 4) {
    // If the driver cannot report the accepted area, handleScan returns these coordinates.
    // Keep the full-page fallback until all four values form a valid rectangle.
    double candidate[4] = {};
    bool valid = true;
    for (size_t i = 0; i < 4; ++i) {
      const auto& elem = (*areaIt)[i];
      if (!elem.is_number()) {
        valid = false;
        break;
      }
      const double v = elem.get<double>();
      if (!std::isfinite(v)) {
        valid = false;
        break;
      }
      candidate[i] = v;
    }
    if (valid && candidate[0] >= 0.0 && candidate[1] >= 0.0 && candidate[2] > candidate[0]
        && candidate[3] > candidate[1]) {
      for (size_t i = 0; i < 4; ++i) {
        p.areaMm[i] = candidate[i];
      }
      p.hasArea = true;
    }
  }
  return p;
}

}  // namespace twain_helper

#endif  // SCANTAILOR_TWAIN_HELPER_REQUESTJSON_H_
