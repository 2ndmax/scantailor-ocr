// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>

#ifndef MOCK_ARCH
#define MOCK_ARCH "x64"
#endif

namespace {

void sendLine(const std::string& line) {
  std::fwrite(line.data(), 1, line.size(), stdout);
  std::fwrite("\n", 1, 1, stdout);
  std::fflush(stdout);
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
      if (std::string(MOCK_ARCH) == "x86") {
        sendLine("{\"id\":" + std::to_string(id)
                 + ",\"ok\":true,\"arch\":\"x86\",\"sources\":["
                   "{\"name\":\"Shared Scanner\",\"manufacturer\":\"MockCorp\"},"
                   "{\"name\":\"Legacy 32bit Scanner\",\"manufacturer\":\"OldCorp\"}"
                   "]}");
      } else {
        sendLine("{\"id\":" + std::to_string(id)
                 + ",\"ok\":true,\"arch\":\"x64\",\"sources\":["
                   "{\"name\":\"Shared Scanner\",\"manufacturer\":\"MockCorp\"},"
                   "{\"name\":\"Modern 64bit Scanner\",\"manufacturer\":\"MockCorp\"}"
                   "]}");
      }
    } else if (cmd == "open") {
      const std::string src = extractString(line, "source");
      if (src == "ERR_SOURCE") {
        sendLine("{\"id\":" + std::to_string(id) + ",\"ok\":false,\"error\":\"Mock open error\",\"code\":42}");
      } else if (src == "CRASH_SOURCE") {
        return 3;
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
      sendLine("{\"event\":\"progress\",\"id\":" + std::to_string(id) + ",\"stage\":\"started\"}");
      sendLine("{\"event\":\"progress\",\"id\":" + std::to_string(id) + ",\"stage\":\"transferring\"}");
      sendLine("{\"event\":\"progress\",\"id\":" + std::to_string(id) + ",\"stage\":\"saved\"}");
      sendLine("{\"id\":" + std::to_string(id) + ",\"ok\":true,\"path\":\"" + out
               + "\",\"widthPx\":1200,\"heightPx\":1700}");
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
