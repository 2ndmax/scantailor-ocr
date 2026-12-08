// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef DTWAIN_NOIMPORTLIB
#define DTWAIN_NOIMPORTLIB
#endif

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <fcntl.h>
#include <io.h>
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "dtwain.h"

#ifndef TWAIN_HELPER_ARCH
#ifdef _WIN64
#define TWAIN_HELPER_ARCH "x64"
#else
#define TWAIN_HELPER_ARCH "x86"
#endif
#endif

namespace {

constexpr double kMmPerInch = 25.4;

std::string wideToUtf8(const wchar_t* ws) {
  if (!ws || !*ws) {
    return {};
  }
  const int len = WideCharToMultiByte(CP_UTF8, 0, ws, -1, nullptr, 0, nullptr, nullptr);
  if (len <= 1) {
    return {};
  }
  std::string out(static_cast<size_t>(len - 1), '\0');
  WideCharToMultiByte(CP_UTF8, 0, ws, -1, out.data(), len, nullptr, nullptr);
  return out;
}

std::wstring utf8ToWide(const std::string& s) {
  if (s.empty()) {
    return {};
  }
  const int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  if (len <= 0) {
    return {};
  }
  std::wstring out(static_cast<size_t>(len), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
  return out;
}

// ---------------------------------------------------------------------------
// Minimal UTF-8 JSON parser & emitter

std::string jsonEscape(const std::string& s) {
  std::string out;
  out.reserve(s.size() + 8);
  out.push_back('"');
  for (unsigned char c : s) {
    switch (c) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\b':
        out += "\\b";
        break;
      case '\f':
        out += "\\f";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        if (c < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
          out += buf;
        } else {
          out.push_back(static_cast<char>(c));
        }
        break;
    }
  }
  out.push_back('"');
  return out;
}

std::string formatDouble(double val) {
  if (!std::isfinite(val)) {
    return "0";
  }
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.4f", val);
  // Trim trailing zeros while leaving at least one digit after '.' or integer cleanly.
  std::string s(buf);
  const size_t dot = s.find('.');
  if (dot != std::string::npos) {
    while (s.size() > dot + 2 && s.back() == '0') {
      s.pop_back();
    }
    if (s.size() == dot + 2 && s.back() == '0') {
      s.resize(dot);
    }
  }
  if (s == "-0") {
    s = "0";
  }
  return s;
}

struct JsonValue {
  enum class Type { Null, Bool, Number, String, Array, Object };

  Type type = Type::Null;
  bool boolVal = false;
  double numVal = 0.0;
  int64_t intVal = 0;
  bool isInt = false;
  std::string strVal;
  std::vector<JsonValue> arrayVal;
  std::map<std::string, JsonValue> objectVal;

  const JsonValue* get(const std::string& key) const {
    if (type != Type::Object) {
      return nullptr;
    }
    const auto it = objectVal.find(key);
    return (it == objectVal.end()) ? nullptr : &it->second;
  }

  std::string getString(const std::string& key, const std::string& def = {}) const {
    const JsonValue* v = get(key);
    return (v && v->type == Type::String) ? v->strVal : def;
  }

  double getDouble(const std::string& key, double def = 0.0) const {
    const JsonValue* v = get(key);
    return (v && v->type == Type::Number) ? v->numVal : def;
  }

  int64_t getInt64(const std::string& key, int64_t def = 0) const {
    const JsonValue* v = get(key);
    if (!v || v->type != Type::Number) {
      return def;
    }
    return v->isInt ? v->intVal : static_cast<int64_t>(std::llround(v->numVal));
  }

  bool getBool(const std::string& key, bool def = false) const {
    const JsonValue* v = get(key);
    return (v && v->type == Type::Bool) ? v->boolVal : def;
  }
};

class JsonParser {
 public:
  explicit JsonParser(const std::string& src) : m_src(src) {}

  bool parse(JsonValue& out) {
    skipWs();
    if (!parseValue(out)) {
      return false;
    }
    skipWs();
    return m_pos == m_src.size();
  }

 private:
  void skipWs() {
    while (m_pos < m_src.size() && std::isspace(static_cast<unsigned char>(m_src[m_pos]))) {
      ++m_pos;
    }
  }

  bool parseValue(JsonValue& out) {
    skipWs();
    if (m_pos >= m_src.size()) {
      return false;
    }
    const char c = m_src[m_pos];
    if (c == '{') {
      return parseObject(out);
    }
    if (c == '[') {
      return parseArray(out);
    }
    if (c == '"') {
      out = JsonValue{};
      out.type = JsonValue::Type::String;
      return parseString(out.strVal);
    }
    if (c == 't' && m_src.compare(m_pos, 4, "true") == 0) {
      m_pos += 4;
      out = JsonValue{};
      out.type = JsonValue::Type::Bool;
      out.boolVal = true;
      return true;
    }
    if (c == 'f' && m_src.compare(m_pos, 5, "false") == 0) {
      m_pos += 5;
      out = JsonValue{};
      out.type = JsonValue::Type::Bool;
      out.boolVal = false;
      return true;
    }
    if (c == 'n' && m_src.compare(m_pos, 4, "null") == 0) {
      m_pos += 4;
      out = JsonValue{};
      out.type = JsonValue::Type::Null;
      return true;
    }
    if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
      return parseNumber(out);
    }
    return false;
  }

  static void appendCodePointUtf8(uint32_t cp, std::string& out) {
    if (cp <= 0x7F) {
      out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
      out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
      out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
      out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
  }

  bool parseHex4(uint32_t& val) {
    if (m_pos + 4 > m_src.size()) {
      return false;
    }
    val = 0;
    for (int i = 0; i < 4; ++i) {
      const char c = m_src[m_pos++];
      val <<= 4;
      if (c >= '0' && c <= '9') {
        val |= static_cast<uint32_t>(c - '0');
      } else if (c >= 'a' && c <= 'f') {
        val |= static_cast<uint32_t>(10 + (c - 'a'));
      } else if (c >= 'A' && c <= 'F') {
        val |= static_cast<uint32_t>(10 + (c - 'A'));
      } else {
        return false;
      }
    }
    return true;
  }

  bool parseString(std::string& out) {
    if (m_pos >= m_src.size() || m_src[m_pos] != '"') {
      return false;
    }
    ++m_pos;
    out.clear();
    while (m_pos < m_src.size()) {
      const char c = m_src[m_pos++];
      if (c == '"') {
        return true;
      }
      if (c == '\\') {
        if (m_pos >= m_src.size()) {
          return false;
        }
        const char esc = m_src[m_pos++];
        switch (esc) {
          case '"':
          case '\\':
          case '/':
            out.push_back(esc);
            break;
          case 'b':
            out.push_back('\b');
            break;
          case 'f':
            out.push_back('\f');
            break;
          case 'n':
            out.push_back('\n');
            break;
          case 'r':
            out.push_back('\r');
            break;
          case 't':
            out.push_back('\t');
            break;
          case 'u': {
            uint32_t cp = 0;
            if (!parseHex4(cp)) {
              return false;
            }
            if (cp >= 0xD800 && cp <= 0xDBFF && m_pos + 2 <= m_src.size() && m_src[m_pos] == '\\'
                && m_src[m_pos + 1] == 'u') {
              m_pos += 2;
              uint32_t low = 0;
              if (!parseHex4(low) || low < 0xDC00 || low > 0xDFFF) {
                return false;
              }
              cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
            }
            appendCodePointUtf8(cp, out);
            break;
          }
          default:
            return false;
        }
      } else {
        out.push_back(c);
      }
    }
    return false;
  }

  bool parseNumber(JsonValue& out) {
    const size_t start = m_pos;
    if (m_src[m_pos] == '-') {
      ++m_pos;
    }
    if (m_pos >= m_src.size() || !std::isdigit(static_cast<unsigned char>(m_src[m_pos]))) {
      return false;
    }
    while (m_pos < m_src.size() && std::isdigit(static_cast<unsigned char>(m_src[m_pos]))) {
      ++m_pos;
    }
    bool isFloat = false;
    if (m_pos < m_src.size() && m_src[m_pos] == '.') {
      isFloat = true;
      ++m_pos;
      if (m_pos >= m_src.size() || !std::isdigit(static_cast<unsigned char>(m_src[m_pos]))) {
        return false;
      }
      while (m_pos < m_src.size() && std::isdigit(static_cast<unsigned char>(m_src[m_pos]))) {
        ++m_pos;
      }
    }
    if (m_pos < m_src.size() && (m_src[m_pos] == 'e' || m_src[m_pos] == 'E')) {
      isFloat = true;
      ++m_pos;
      if (m_pos < m_src.size() && (m_src[m_pos] == '+' || m_src[m_pos] == '-')) {
        ++m_pos;
      }
      if (m_pos >= m_src.size() || !std::isdigit(static_cast<unsigned char>(m_src[m_pos]))) {
        return false;
      }
      while (m_pos < m_src.size() && std::isdigit(static_cast<unsigned char>(m_src[m_pos]))) {
        ++m_pos;
      }
    }

    const std::string token = m_src.substr(start, m_pos - start);
    char* end = nullptr;
    const double d = std::strtod(token.c_str(), &end);
    if (end != token.c_str() + token.size()) {
      return false;
    }
    out = JsonValue{};
    out.type = JsonValue::Type::Number;
    out.numVal = d;
    if (!isFloat) {
      char* endInt = nullptr;
      const long long iv = std::strtoll(token.c_str(), &endInt, 10);
      if (endInt == token.c_str() + token.size()) {
        out.isInt = true;
        out.intVal = iv;
      }
    }
    return true;
  }

  bool parseArray(JsonValue& out) {
    if (m_pos >= m_src.size() || m_src[m_pos] != '[') {
      return false;
    }
    ++m_pos;
    out = JsonValue{};
    out.type = JsonValue::Type::Array;
    skipWs();
    if (m_pos < m_src.size() && m_src[m_pos] == ']') {
      ++m_pos;
      return true;
    }
    for (;;) {
      JsonValue elem;
      if (!parseValue(elem)) {
        return false;
      }
      out.arrayVal.push_back(std::move(elem));
      skipWs();
      if (m_pos >= m_src.size()) {
        return false;
      }
      if (m_src[m_pos] == ']') {
        ++m_pos;
        return true;
      }
      if (m_src[m_pos] != ',') {
        return false;
      }
      ++m_pos;
    }
  }

  bool parseObject(JsonValue& out) {
    if (m_pos >= m_src.size() || m_src[m_pos] != '{') {
      return false;
    }
    ++m_pos;
    out = JsonValue{};
    out.type = JsonValue::Type::Object;
    skipWs();
    if (m_pos < m_src.size() && m_src[m_pos] == '}') {
      ++m_pos;
      return true;
    }
    for (;;) {
      skipWs();
      std::string key;
      if (!parseString(key)) {
        return false;
      }
      skipWs();
      if (m_pos >= m_src.size() || m_src[m_pos] != ':') {
        return false;
      }
      ++m_pos;
      JsonValue val;
      if (!parseValue(val)) {
        return false;
      }
      out.objectVal[std::move(key)] = std::move(val);
      skipWs();
      if (m_pos >= m_src.size()) {
        return false;
      }
      if (m_src[m_pos] == '}') {
        ++m_pos;
        return true;
      }
      if (m_src[m_pos] != ',') {
        return false;
      }
      ++m_pos;
    }
  }

  const std::string& m_src;
  size_t m_pos = 0;
};

void sendJsonLine(const std::string& json) {
  std::fwrite(json.data(), 1, json.size(), stdout);
  std::fwrite("\n", 1, 1, stdout);
  std::fflush(stdout);
}

void sendError(int64_t id, const std::string& message, LONG code = 0) {
  std::ostringstream os;
  os << "{\"id\":" << id << ",\"ok\":false,\"error\":" << jsonEscape(message);
  if (code != 0) {
    os << ",\"code\":" << code;
  }
  os << "}";
  sendJsonLine(os.str());
}

// ---------------------------------------------------------------------------
// Minimal TIFF IFD reader for ImageWidth (256) and ImageLength (257)

bool readTiffDimensions(const std::wstring& path, int& width, int& height) {
  width = 0;
  height = 0;
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return false;
  }
  uint8_t hdr[8] = {};
  if (!in.read(reinterpret_cast<char*>(hdr), 8)) {
    return false;
  }
  const bool littleEndian = (hdr[0] == 'I' && hdr[1] == 'I');
  const bool bigEndian = (hdr[0] == 'M' && hdr[1] == 'M');
  if (!littleEndian && !bigEndian) {
    return false;
  }

  auto u16 = [littleEndian](const uint8_t* p) -> uint16_t {
    return littleEndian ? static_cast<uint16_t>(p[0] | (p[1] << 8)) : static_cast<uint16_t>((p[0] << 8) | p[1]);
  };
  auto u32 = [littleEndian](const uint8_t* p) -> uint32_t {
    return littleEndian ? (static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8)
                           | (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24))
                        : ((static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16)
                           | (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]));
  };

  if (u16(hdr + 2) != 42) {
    return false;
  }
  const uint32_t ifdOffset = u32(hdr + 4);
  in.seekg(ifdOffset, std::ios::beg);
  uint8_t countBuf[2] = {};
  if (!in.read(reinterpret_cast<char*>(countBuf), 2)) {
    return false;
  }
  const uint16_t entryCount = u16(countBuf);
  for (uint16_t i = 0; i < entryCount; ++i) {
    uint8_t entry[12] = {};
    if (!in.read(reinterpret_cast<char*>(entry), 12)) {
      return false;
    }
    const uint16_t tag = u16(entry);
    const uint16_t fieldType = u16(entry + 2);
    const uint32_t count = u32(entry + 4);
    if ((tag == 256 || tag == 257) && count >= 1) {
      int value = 0;
      if (fieldType == 3) {  // SHORT
        value = static_cast<int>(u16(entry + 8));
      } else if (fieldType == 4) {  // LONG
        value = static_cast<int>(u32(entry + 8));
      }
      if (tag == 256) {
        width = value;
      } else {
        height = value;
      }
      if (width > 0 && height > 0) {
        return true;
      }
    }
  }
  return width > 0 && height > 0;
}

// ---------------------------------------------------------------------------
// File helpers

bool fileExistsAndNonEmpty(const std::wstring& path) {
  WIN32_FILE_ATTRIBUTE_DATA fad{};
  if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) {
    return false;
  }
  if (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
    return false;
  }
  const uint64_t size = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
  return size > 0;
}

bool ensureParentDirExists(const std::wstring& filePath) {
  const size_t pos = filePath.find_last_of(L"\\/");
  if (pos == std::wstring::npos || pos == 0) {
    return true;
  }
  const std::wstring dir = filePath.substr(0, pos);
  std::wstring cur;
  for (size_t i = 0; i < dir.size(); ++i) {
    const wchar_t ch = dir[i];
    cur.push_back(ch);
    if ((ch == L'\\' || ch == L'/') && cur.size() > 3) {
      CreateDirectoryW(cur.c_str(), nullptr);
    }
  }
  CreateDirectoryW(dir.c_str(), nullptr);
  const DWORD attrs = GetFileAttributesW(dir.c_str());
  return (attrs != INVALID_FILE_ATTRIBUTES) && ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0);
}

std::wstring makeTempSiblingPath(const std::wstring& outPath) {
  // Append ".tmp": DTWAIN uses explicit TIFF constants (e.g. DTWAIN_TIFFLZW / DTWAIN_TIFFNONE),
  // so DTWAIN_AcquireFile writes TIFF regardless of the ".tmp" suffix when DTWAIN_USELONGNAME is set.
  return outPath + L".tmp";
}

// ---------------------------------------------------------------------------
// DTWAIN session state

bool g_dtwainInitialized = false;
DTWAIN_SOURCE g_activeSource = nullptr;
int64_t g_activeRequestId = -1;
bool g_fileSaveOk = false;
bool g_acquireFailed = false;
double g_physWidthMm = 0.0;
double g_physHeightMm = 0.0;

std::string dtwainLastErrorString(LONG* outCode = nullptr) {
  const LONG err = DTWAIN_GetLastError();
  if (outCode) {
    *outCode = err;
  }
  wchar_t buf[512] = {};
  DTWAIN_GetErrorString(err, buf, static_cast<LONG>(std::size(buf)));
  std::string msg = wideToUtf8(buf);
  if (msg.empty()) {
    char fallback[64];
    std::snprintf(fallback, sizeof(fallback), "DTWAIN error %ld", err);
    msg = fallback;
  }
  return msg;
}

void sendProgress(int64_t reqId, const char* stage) {
  if (reqId < 0) {
    return;
  }
  std::ostringstream os;
  os << "{\"event\":\"progress\",\"id\":" << reqId << ",\"stage\":" << jsonEscape(stage) << "}";
  sendJsonLine(os.str());
}

LRESULT CALLBACK dtwainCallback(WPARAM wParam, LPARAM /*lParam*/, DTWAIN_LONG64 /*userData*/) {
  switch (wParam) {
    case DTWAIN_TN_ACQUIRESTARTED:
      sendProgress(g_activeRequestId, "started");
      break;
    case DTWAIN_TN_TRANSFERREADY:
      sendProgress(g_activeRequestId, "transferring");
      break;
    case DTWAIN_TN_FILESAVEOK:
      g_fileSaveOk = true;
      sendProgress(g_activeRequestId, "saved");
      break;
    case DTWAIN_TN_FILESAVEERROR:
    case DTWAIN_TN_ACQUIREFAILED:
      g_acquireFailed = true;
      break;
    default:
      break;
  }
  // Must always return 1; returning 0 tells DTWAIN to cancel the transfer.
  return 1;
}

bool ensureDtwainInitialized(int64_t reqId) {
  if (g_dtwainInitialized) {
    return true;
  }
  DTWAIN_HANDLE handle = DTWAIN_SysInitialize();
  if (!handle) {
    LONG code = 0;
    const std::string err = dtwainLastErrorString(&code);
    sendError(reqId, "DTWAIN initialization failed: " + err, code);
    return false;
  }
  DTWAIN_EnableMsgNotify(TRUE);
  DTWAIN_SetCallback64(dtwainCallback, 0);
  g_dtwainInitialized = true;
  return true;
}

void closeActiveSource() {
  if (g_activeSource) {
    DTWAIN_CloseSource(g_activeSource);
    g_activeSource = nullptr;
  }
  g_physWidthMm = 0.0;
  g_physHeightMm = 0.0;
}

double unitToMm(double val, LONG unit) {
  switch (unit) {
    case DTWAIN_INCHES:
      return val * kMmPerInch;
    case DTWAIN_CENTIMETERS:
      return val * 10.0;
    case DTWAIN_MILLIMETERS:
      return val;
    default:
      return val * kMmPerInch;
  }
}

bool queryCapFloatCurrent(DTWAIN_SOURCE src, LONG cap, double& outVal) {
  DTWAIN_ARRAY arr = nullptr;
  if (!DTWAIN_GetCapValues(src, cap, DTWAIN_CAPGETCURRENT, &arr) || !arr) {
    return false;
  }
  DTWAIN_FLOAT v = 0.0;
  const bool ok = (DTWAIN_ArrayGetCount(arr) > 0) && DTWAIN_ArrayGetAtFloat(arr, 0, &v);
  DTWAIN_ArrayDestroy(arr);
  if (ok) {
    outVal = v;
  }
  return ok;
}

bool queryPhysicalSizeMm(DTWAIN_SOURCE src, double& wMm, double& hMm) {
  LONG unit = DTWAIN_INCHES;
  DTWAIN_GetSourceUnit(src, &unit);
  double w = 0.0;
  double h = 0.0;
  if (!queryCapFloatCurrent(src, DTWAIN_CV_ICAPPHYSICALWIDTH, w)
      || !queryCapFloatCurrent(src, DTWAIN_CV_ICAPPHYSICALHEIGHT, h)) {
    return false;
  }
  wMm = unitToMm(w, unit);
  hMm = unitToMm(h, unit);
  return wMm > 0.0 && hMm > 0.0;
}

void handleList(int64_t reqId) {
  if (!ensureDtwainInitialized(reqId)) {
    return;
  }
  std::ostringstream os;
  os << "{\"id\":" << reqId << ",\"ok\":true,\"arch\":" << jsonEscape(TWAIN_HELPER_ARCH) << ",\"sources\":[";

  DTWAIN_ARRAY sources = nullptr;
  if (DTWAIN_EnumSources(&sources) && sources) {
    const LONG count = DTWAIN_ArrayGetCount(sources);
    bool first = true;
    for (LONG i = 0; i < count; ++i) {
      DTWAIN_SOURCE src = nullptr;
      if (!DTWAIN_ArrayGetAtSource(sources, i, &src) || !src) {
        continue;
      }
      wchar_t prod[256] = {};
      wchar_t mfg[256] = {};
      DTWAIN_GetSourceProductName(src, prod, static_cast<LONG>(std::size(prod)));
      DTWAIN_GetSourceManufacturer(src, mfg, static_cast<LONG>(std::size(mfg)));
      const std::string name = wideToUtf8(prod);
      if (name.empty()) {
        continue;
      }
      if (!first) {
        os << ",";
      }
      first = false;
      os << "{\"name\":" << jsonEscape(name) << ",\"manufacturer\":" << jsonEscape(wideToUtf8(mfg)) << "}";
    }
    DTWAIN_ArrayDestroy(sources);
  }
  os << "]}";
  sendJsonLine(os.str());
}

void handleOpen(int64_t reqId, const JsonValue& req) {
  const std::string sourceNameUtf8 = req.getString("source");
  if (sourceNameUtf8.empty()) {
    sendError(reqId, "Missing 'source' parameter");
    return;
  }
  if (!ensureDtwainInitialized(reqId)) {
    return;
  }

  closeActiveSource();

  const std::wstring sourceNameW = utf8ToWide(sourceNameUtf8);
  DTWAIN_SOURCE src = DTWAIN_SelectSourceByName(sourceNameW.c_str());
  if (!src) {
    LONG code = 0;
    const std::string err = dtwainLastErrorString(&code);
    sendError(reqId, "Failed to select TWAIN source: " + err, code);
    return;
  }
  if (!DTWAIN_OpenSource(src)) {
    LONG code = 0;
    const std::string err = dtwainLastErrorString(&code);
    sendError(reqId, "Failed to open TWAIN source: " + err, code);
    return;
  }

  g_activeSource = src;

  double physW = 0.0;
  double physH = 0.0;
  if (!queryPhysicalSizeMm(src, physW, physH)) {
    // Fallback to A4 if driver doesn't report ICAP_PHYSICALWIDTH/HEIGHT.
    physW = 210.0;
    physH = 297.0;
  }
  g_physWidthMm = physW;
  g_physHeightMm = physH;

  const bool uiControllable = DTWAIN_IsUIControllable(src) != FALSE;
  const bool feeder = DTWAIN_IsFeederSupported(src) != FALSE;
  const bool duplex = DTWAIN_IsDuplexSupported(src) != FALSE;

  std::vector<std::string> pixelTypes;
  std::set<std::string> seenPt;
  DTWAIN_ARRAY ptArr = nullptr;
  if (DTWAIN_EnumPixelTypes(src, &ptArr) && ptArr) {
    const LONG n = DTWAIN_ArrayGetCount(ptArr);
    for (LONG i = 0; i < n; ++i) {
      LONG pt = 0;
      if (!DTWAIN_ArrayGetAtLong(ptArr, i, &pt)) {
        continue;
      }
      const char* tag = nullptr;
      if (pt == DTWAIN_PT_BW) {
        tag = "bw";
      } else if (pt == DTWAIN_PT_GRAY) {
        tag = "gray";
      } else if (pt == DTWAIN_PT_RGB) {
        tag = "rgb";
      }
      if (tag && seenPt.insert(tag).second) {
        pixelTypes.emplace_back(tag);
      }
    }
    DTWAIN_ArrayDestroy(ptArr);
  }
  if (pixelTypes.empty()) {
    pixelTypes = {"bw", "gray", "rgb"};
  }

  std::set<int> dpiSet;
  DTWAIN_ARRAY resArr = nullptr;
  if (DTWAIN_EnumResolutionValues(src, &resArr, TRUE) > 0 && resArr) {
    const LONG n = DTWAIN_ArrayGetCount(resArr);
    for (LONG i = 0; i < n; ++i) {
      DTWAIN_FLOAT dpi = 0.0;
      if (DTWAIN_ArrayGetAtFloat(resArr, i, &dpi) && dpi > 0.0) {
        dpiSet.insert(static_cast<int>(std::lround(dpi)));
      }
    }
    DTWAIN_ArrayDestroy(resArr);
  }
  if (dpiSet.empty()) {
    dpiSet = {100, 150, 200, 300, 400, 600};
  }

  const int dpiMin = *dpiSet.begin();
  const int dpiMax = *dpiSet.rbegin();
  int dpiStep = 0;
  int prevDpi = -1;
  for (int d : dpiSet) {
    if (prevDpi > 0) {
      const int diff = d - prevDpi;
      if (diff > 0 && (dpiStep == 0 || diff < dpiStep)) {
        dpiStep = diff;
      }
    }
    prevDpi = d;
  }
  if (dpiStep <= 0) {
    dpiStep = 1;
  }

  std::ostringstream os;
  os << "{\"id\":" << reqId << ",\"ok\":true"
     << ",\"physicalWidthMm\":" << formatDouble(physW) << ",\"physicalHeightMm\":" << formatDouble(physH)
     << ",\"uiControllable\":" << (uiControllable ? "true" : "false") << ",\"feeder\":" << (feeder ? "true" : "false")
     << ",\"duplex\":" << (duplex ? "true" : "false") << ",\"pixelTypes\":[";
  for (size_t i = 0; i < pixelTypes.size(); ++i) {
    if (i > 0) {
      os << ",";
    }
    os << jsonEscape(pixelTypes[i]);
  }
  os << "],\"dpiMin\":" << dpiMin << ",\"dpiMax\":" << dpiMax << ",\"dpiStep\":" << dpiStep << ",\"dpiList\":[";
  bool firstDpi = true;
  for (int d : dpiSet) {
    if (!firstDpi) {
      os << ",";
    }
    firstDpi = false;
    os << d;
  }
  os << "]}";
  sendJsonLine(os.str());
}

void handlePreview(int64_t reqId, const JsonValue& req) {
  if (!g_activeSource) {
    sendError(reqId, "No scanner source is open");
    return;
  }
  const std::string outputUtf8 = req.getString("output");
  if (outputUtf8.empty()) {
    sendError(reqId, "Missing 'output' path");
    return;
  }
  double dpi = req.getDouble("dpi", 100.0);
  if (dpi <= 0.0) {
    dpi = 100.0;
  }

  const std::wstring outW = utf8ToWide(outputUtf8);
  if (!ensureParentDirExists(outW)) {
    sendError(reqId, "Failed to create output directory");
    return;
  }
  const std::wstring tmpW = makeTempSiblingPath(outW);
  DeleteFileW(tmpW.c_str());

  DTWAIN_SetResolution(g_activeSource, dpi);
  LONG pixelType = DTWAIN_PT_RGB;
  if (!DTWAIN_SetPixelType(g_activeSource, DTWAIN_PT_RGB, DTWAIN_DEFAULT, TRUE)) {
    if (!DTWAIN_SetPixelType(g_activeSource, DTWAIN_PT_GRAY, DTWAIN_DEFAULT, TRUE)) {
      pixelType = DTWAIN_PT_DEFAULT;
    } else {
      pixelType = DTWAIN_PT_GRAY;
    }
  }

  // Always set area AFTER resolution/pixel-type (some drivers reset area on DPI change).
  DTWAIN_SetSourceUnit(g_activeSource, DTWAIN_INCHES);
  if (!DTWAIN_SetAcquireArea2(g_activeSource, 0.0, 0.0, 0.0, 0.0, DTWAIN_INCHES, DTWAIN_AREARESET)) {
    if (g_physWidthMm > 0.0 && g_physHeightMm > 0.0) {
      DTWAIN_SetAcquireArea2(g_activeSource, 0.0, 0.0, g_physWidthMm / kMmPerInch, g_physHeightMm / kMmPerInch,
                             DTWAIN_INCHES, DTWAIN_AREASET);
    }
  }

  LONG status = 0;
  g_activeRequestId = reqId;
  g_fileSaveOk = false;
  g_acquireFailed = false;
  const DTWAIN_BOOL ok = DTWAIN_AcquireFile(g_activeSource, tmpW.c_str(), DTWAIN_TIFFNONE, DTWAIN_USELONGNAME,
                                            pixelType, 1, FALSE, FALSE /* keep source open */, &status);
  g_activeRequestId = -1;

  // Judge success via AcquireFile return or FILESAVEOK (ACQUIRECANCELLED normally follows maxPages=1).
  if ((!ok && !g_fileSaveOk) || g_acquireFailed || !fileExistsAndNonEmpty(tmpW)) {
    LONG code = status;
    const std::string err = dtwainLastErrorString(&code);
    DeleteFileW(tmpW.c_str());
    sendError(reqId, "Preview scan failed: " + err, code);
    return;
  }

  if (!MoveFileExW(tmpW.c_str(), outW.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    const DWORD winErr = GetLastError();
    DeleteFileW(tmpW.c_str());
    sendError(reqId, "Failed to finalize preview TIFF file", static_cast<LONG>(winErr));
    return;
  }

  int widthPx = 0;
  int heightPx = 0;
  readTiffDimensions(outW, widthPx, heightPx);

  std::ostringstream os;
  os << "{\"id\":" << reqId << ",\"ok\":true,\"path\":" << jsonEscape(outputUtf8) << ",\"widthPx\":" << widthPx
     << ",\"heightPx\":" << heightPx << "}";
  sendJsonLine(os.str());
}

void handleScan(int64_t reqId, const JsonValue& req) {
  if (!g_activeSource) {
    sendError(reqId, "No scanner source is open");
    return;
  }
  const std::string outputUtf8 = req.getString("output");
  if (outputUtf8.empty()) {
    sendError(reqId, "Missing 'output' path");
    return;
  }
  const double dpi = req.getDouble("dpi", 300.0);
  const std::string color = req.getString("color", "rgb");
  const bool showUI = req.getBool("showUI", false);

  LONG pixelType = DTWAIN_PT_RGB;
  if (color == "bw") {
    pixelType = DTWAIN_PT_BW;
  } else if (color == "gray") {
    pixelType = DTWAIN_PT_GRAY;
  }

  bool hasArea = false;
  double reqArea[4] = {0.0, 0.0, g_physWidthMm, g_physHeightMm};
  if (const JsonValue* areaArr = req.get("areaMm")) {
    if (areaArr->type == JsonValue::Type::Array && areaArr->arrayVal.size() == 4) {
      bool valid = true;
      for (size_t i = 0; i < 4; ++i) {
        if (areaArr->arrayVal[i].type != JsonValue::Type::Number) {
          valid = false;
          break;
        }
        reqArea[i] = areaArr->arrayVal[i].numVal;
      }
      if (valid && reqArea[0] >= 0.0 && reqArea[1] >= 0.0 && reqArea[2] > reqArea[0] && reqArea[3] > reqArea[1]) {
        hasArea = true;
      }
    }
  }

  const std::wstring outW = utf8ToWide(outputUtf8);
  if (!ensureParentDirExists(outW)) {
    sendError(reqId, "Failed to create output directory");
    return;
  }
  const std::wstring tmpW = makeTempSiblingPath(outW);
  DeleteFileW(tmpW.c_str());

  if (dpi > 0.0) {
    DTWAIN_SetResolution(g_activeSource, dpi);
  }
  DTWAIN_SetPixelType(g_activeSource, pixelType, DTWAIN_DEFAULT, TRUE);

  // Area MUST be set in DTWAIN_INCHES after DPI and pixel type.
  DTWAIN_SetSourceUnit(g_activeSource, DTWAIN_INCHES);
  if (hasArea) {
    DTWAIN_SetAcquireArea2(g_activeSource, reqArea[0] / kMmPerInch, reqArea[1] / kMmPerInch, reqArea[2] / kMmPerInch,
                           reqArea[3] / kMmPerInch, DTWAIN_INCHES, DTWAIN_AREASET);
  } else {
    DTWAIN_SetAcquireArea2(g_activeSource, 0.0, 0.0, 0.0, 0.0, DTWAIN_INCHES, DTWAIN_AREARESET);
  }

  double acceptedArea[4] = {reqArea[0], reqArea[1], reqArea[2], reqArea[3]};
  DTWAIN_FLOAT l = 0.0;
  DTWAIN_FLOAT t = 0.0;
  DTWAIN_FLOAT r = 0.0;
  DTWAIN_FLOAT b = 0.0;
  LONG unit = DTWAIN_INCHES;
  if (DTWAIN_GetAcquireArea2(g_activeSource, &l, &t, &r, &b, &unit)) {
    const double lMm = unitToMm(l, unit);
    const double tMm = unitToMm(t, unit);
    const double rMm = unitToMm(r, unit);
    const double bMm = unitToMm(b, unit);
    if (lMm >= 0.0 && tMm >= 0.0 && rMm > lMm && bMm > tMm) {
      acceptedArea[0] = lMm;
      acceptedArea[1] = tMm;
      acceptedArea[2] = rMm;
      acceptedArea[3] = bMm;
    }
  }

  LONG status = 0;
  g_activeRequestId = reqId;
  g_fileSaveOk = false;
  g_acquireFailed = false;
  const DTWAIN_BOOL ok = DTWAIN_AcquireFile(g_activeSource, tmpW.c_str(), DTWAIN_TIFFLZW, DTWAIN_USELONGNAME, pixelType,
                                            1, showUI ? TRUE : FALSE, FALSE /* keep source open */, &status);
  g_activeRequestId = -1;

  if ((!ok && !g_fileSaveOk) || g_acquireFailed || !fileExistsAndNonEmpty(tmpW)) {
    LONG code = status;
    const std::string err = dtwainLastErrorString(&code);
    DeleteFileW(tmpW.c_str());
    sendError(reqId, "Scan failed: " + err, code);
    return;
  }

  if (!MoveFileExW(tmpW.c_str(), outW.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    const DWORD winErr = GetLastError();
    DeleteFileW(tmpW.c_str());
    sendError(reqId, "Failed to finalize scanned TIFF file", static_cast<LONG>(winErr));
    return;
  }

  std::ostringstream os;
  os << "{\"id\":" << reqId << ",\"ok\":true,\"path\":" << jsonEscape(outputUtf8) << ",\"acceptedAreaMm\":["
     << formatDouble(acceptedArea[0]) << "," << formatDouble(acceptedArea[1]) << "," << formatDouble(acceptedArea[2])
     << "," << formatDouble(acceptedArea[3]) << "]}";
  sendJsonLine(os.str());
}

void handleClose(int64_t reqId) {
  closeActiveSource();
  std::ostringstream os;
  os << "{\"id\":" << reqId << ",\"ok\":true}";
  sendJsonLine(os.str());
}

void handleQuit(int64_t reqId) {
  closeActiveSource();
  if (g_dtwainInitialized) {
    DTWAIN_SysDestroy();
    g_dtwainInitialized = false;
  }
  std::ostringstream os;
  os << "{\"id\":" << reqId << ",\"ok\":true}";
  sendJsonLine(os.str());
}

}  // namespace

int wmain() {
  _setmode(_fileno(stdin), _O_BINARY);
  _setmode(_fileno(stdout), _O_BINARY);

  std::string line;
  while (std::getline(std::cin, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (line.empty()) {
      continue;
    }

    JsonValue req;
    JsonParser parser(line);
    if (!parser.parse(req) || req.type != JsonValue::Type::Object) {
      sendError(-1, "Invalid JSON request");
      continue;
    }

    const int64_t reqId = req.getInt64("id", -1);
    const std::string cmd = req.getString("cmd");
    if (cmd.empty()) {
      sendError(reqId, "Missing 'cmd' field");
      continue;
    }

    if (cmd == "list") {
      handleList(reqId);
    } else if (cmd == "open") {
      handleOpen(reqId, req);
    } else if (cmd == "preview") {
      handlePreview(reqId, req);
    } else if (cmd == "scan") {
      handleScan(reqId, req);
    } else if (cmd == "close") {
      handleClose(reqId);
    } else if (cmd == "quit") {
      handleQuit(reqId);
      break;
    } else {
      sendError(reqId, "Unknown command: " + cmd);
    }
  }

  closeActiveSource();
  if (g_dtwainInitialized) {
    DTWAIN_SysDestroy();
    g_dtwainInitialized = false;
  }
  return 0;
}
