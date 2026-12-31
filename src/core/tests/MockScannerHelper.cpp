// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <thread>

#ifndef MOCK_ARCH
#define MOCK_ARCH "x64"
#endif

namespace {

void sendRaw(const std::string& data) {
  std::fwrite(data.data(), 1, data.size(), stdout);
  std::fflush(stdout);
}

void sendLine(const std::string& line) {
  sendRaw(line + "\n");
}

bool extractInt(const std::string& line, const std::string& key, long long& out) {
  const std::string needle = "\"" + key + "\":";
  const size_t pos = line.find(needle);
  if (pos == std::string::npos) {
    return false;
  }
  const size_t start = pos + needle.size();
  out = std::strtoll(line.c_str() + start, nullptr, 10);
  return true;
}

std::string extractString(const std::string& line, const std::string& key) {
  const std::string needle = "\"" + key + "\":\"";
  const size_t pos = line.find(needle);
  if (pos == std::string::npos) {
    return {};
  }
  const size_t start = pos + needle.size();
  const size_t end = line.find('"', start);
  if (end == std::string::npos) {
    return {};
  }
  return line.substr(start, end - start);
}

std::string readEnvVar(const char* name) {
#ifdef _WIN32
  char* raw = nullptr;
  size_t length = 0;
  if (_dupenv_s(&raw, &length, name) != 0) {
    return {};
  }
  const std::unique_ptr<char, decltype(&std::free)> value(raw, &std::free);
  return value ? std::string(value.get()) : std::string();
#else
  const char* value = std::getenv(name);
  return value ? std::string(value) : std::string();
#endif
}

}  // namespace

int main() {
#ifdef _WIN32
  if (_setmode(_fileno(stdin), _O_BINARY) == -1 || _setmode(_fileno(stdout), _O_BINARY) == -1) {
    return 1;
  }
#endif

  std::string line;
  while (std::getline(std::cin, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (line.empty()) {
      continue;
    }

    long long id = -1;
    extractInt(line, "id", id);
    const std::string cmd = extractString(line, "cmd");

    if (cmd == "list") {
      const std::string mode = readEnvVar("MOCK_SCANNER_LIST_MODE");
      const std::string listResponse
          = (std::string(MOCK_ARCH) == "x86")
                ? ("{\"id\":" + std::to_string(id)
                   + ",\"ok\":true,\"arch\":\"x86\",\"sources\":["
                     "{\"name\":\"Shared Scanner\",\"manufacturer\":\"MockCorp\"},"
                     "{\"name\":\"Legacy 32bit Scanner\",\"manufacturer\":\"OldCorp\"}"
                     "]}")
                : ("{\"id\":" + std::to_string(id)
                   + ",\"ok\":true,\"arch\":\"x64\",\"sources\":["
                     "{\"name\":\"Shared Scanner\",\"manufacturer\":\"MockCorp\"},"
                     "{\"name\":\"Modern 64bit Scanner\",\"manufacturer\":\"MockCorp\"}"
                     "]}");
      if (mode == "burst_exit") {
        sendRaw(listResponse + "\n{\"id\":" + std::to_string(id + 1) + ",\"ok\":true}\n");
        return 0;
      }
      if (mode == "no_newline_exit") {
        sendRaw(listResponse);
        return 0;
      }
      if (mode == "slow") {
        std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        sendLine(listResponse);
      } else {
        sendLine(listResponse);
      }
    } else if (cmd == "open") {
      const std::string src = extractString(line, "source");
      if (src == "ERR_SOURCE") {
        sendLine("{\"id\":" + std::to_string(id) + ",\"ok\":false,\"error\":\"Mock open error\",\"code\":42}");
      } else if (src == "CRASH_SOURCE") {
        return 3;
      } else if (src == "FAST_REPLY_EXIT") {
        sendRaw("{\"id\":" + std::to_string(id)
                + ",\"ok\":true,\"physicalWidthMm\":304.8,\"physicalHeightMm\":431.8,"
                  "\"uiControllable\":true,\"feeder\":false,\"duplex\":false,"
                  "\"pixelTypes\":[\"bw\",\"gray\",\"rgb\"],"
                  "\"dpiMin\":100,\"dpiMax\":1200,\"dpiStep\":100,\"dpiList\":[100,200,300,600,1200]}\n");
        return 0;
      } else if (src == "MULTI_LINE_OPEN") {
        sendRaw("{\"event\":\"progress\",\"id\":" + std::to_string(id) + ",\"stage\":\"opening\"}\n"
                "{\"id\":" + std::to_string(id)
                + ",\"ok\":true,\"physicalWidthMm\":304.8,\"physicalHeightMm\":431.8,"
                  "\"uiControllable\":true,\"feeder\":false,\"duplex\":false,"
                  "\"pixelTypes\":[\"bw\",\"gray\",\"rgb\"],"
                  "\"dpiMin\":100,\"dpiMax\":1200,\"dpiStep\":100,\"dpiList\":[100,200,300,600,1200]}\n"
                "{\"event\":\"progress\",\"id\":" + std::to_string(id) + ",\"stage\":\"after_open\"}\n");
      } else {
        sendLine("{\"id\":" + std::to_string(id)
                 + ",\"ok\":true,\"physicalWidthMm\":304.8,\"physicalHeightMm\":431.8,"
                   "\"uiControllable\":true,\"feeder\":false,\"duplex\":false,"
                   "\"pixelTypes\":[\"bw\",\"gray\",\"rgb\"],"
                   "\"dpiMin\":100,\"dpiMax\":1200,\"dpiStep\":100,\"dpiList\":[100,200,300,600,1200]}");
      }
    } else if (cmd == "preview") {
      const std::string out = extractString(line, "output");
      {
        std::ofstream f(out, std::ios::binary);
        f << "MOCK";
      }
      if (out.size() >= 6 && out.compare(out.size() - 6, 6, "_burst") == 0) {
        sendRaw("{\"event\":\"progress\",\"id\":" + std::to_string(id) + ",\"stage\":\"started\"}\n"
                "{\"event\":\"progress\",\"id\":" + std::to_string(id) + ",\"stage\":\"transferring\"}\n"
                "{\"id\":" + std::to_string(id) + ",\"ok\":true,\"path\":\"" + out
                + "\",\"widthPx\":1200,\"heightPx\":1700}\n");
      } else {
        sendLine("{\"event\":\"progress\",\"id\":" + std::to_string(id) + ",\"stage\":\"started\"}");
        sendLine("{\"event\":\"progress\",\"id\":" + std::to_string(id) + ",\"stage\":\"transferring\"}");
        sendLine("{\"event\":\"progress\",\"id\":" + std::to_string(id) + ",\"stage\":\"saved\"}");
        sendLine("{\"id\":" + std::to_string(id) + ",\"ok\":true,\"path\":\"" + out
                 + "\",\"widthPx\":1200,\"heightPx\":1700}");
      }
    } else if (cmd == "scan") {
      const std::string out = extractString(line, "output");
      {
        std::ofstream f(out, std::ios::binary);
        f << "MOCK";
      }
      sendLine("{\"event\":\"progress\",\"id\":" + std::to_string(id) + ",\"stage\":\"started\"}");
      sendLine("{\"event\":\"progress\",\"id\":" + std::to_string(id) + ",\"stage\":\"saved\"}");
      sendLine("{\"id\":" + std::to_string(id) + ",\"ok\":true,\"path\":\"" + out
               + "\",\"acceptedAreaMm\":[0,0,148,210]}");
    } else if (cmd == "close") {
      sendLine("{\"id\":" + std::to_string(id) + ",\"ok\":true}");
    } else if (cmd == "quit") {
      sendLine("{\"id\":" + std::to_string(id) + ",\"ok\":true}");
      break;
    } else {
      sendLine("{\"id\":" + std::to_string(id) + ",\"ok\":false,\"error\":\"Unknown cmd\"}");
    }
  }
  return 0;
}
