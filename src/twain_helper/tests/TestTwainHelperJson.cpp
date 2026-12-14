// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string>
#include <vector>

#include "RequestJson.h"

namespace {

int g_failures = 0;

void check(bool cond, const char* expr, int line) {
  if (!cond) {
    std::fprintf(stderr, "FAIL (line %d): %s\n", line, expr);
    ++g_failures;
  }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

void testDirectRequestReaders() {
  using namespace twain_helper;

  // Root validation
  {
    JsonObject obj;
    CHECK(!parseRequestObject("", obj));
    CHECK(!parseRequestObject("   ", obj));
    CHECK(!parseRequestObject("[]", obj));
    CHECK(!parseRequestObject("123", obj));
    CHECK(!parseRequestObject("\"hello\"", obj));
    CHECK(!parseRequestObject("true", obj));
    CHECK(!parseRequestObject("null", obj));
    CHECK(!parseRequestObject("{", obj));
    CHECK(!parseRequestObject("{\"id\":1} trailing", obj));
    CHECK(parseRequestObject("{}", obj));
  }

  // Exact int64 IDs, out-of-range ints/floats, half-value rounding, and strict types
  {
    struct IntCase {
      const char* json;
      int64_t expected;
    };
    const IntCase cases[] = {
        {"{}", -1},
        {"{\"id\":0}", 0},
        {"{\"id\":-1}", -1},
        {"{\"id\":42}", 42},
        {"{\"id\":9007199254740993}", 9007199254740993LL},
        {"{\"id\":9223372036854775807}", std::numeric_limits<int64_t>::max()},
        {"{\"id\":-9223372036854775808}", std::numeric_limits<int64_t>::min()},
        {"{\"id\":9223372036854775808}", -1},
        {"{\"id\":18446744073709551614}", -1},
        {"{\"id\":18446744073709551615}", -1},
        {"{\"id\":1e30}", -1},
        {"{\"id\":-1e30}", -1},
        {"{\"id\":0.5}", 1},
        {"{\"id\":-0.5}", -1},
        {"{\"id\":1.5}", 2},
        {"{\"id\":-1.5}", -2},
        {"{\"id\":2.5}", 3},
        {"{\"id\":-2.5}", -3},
        {"{\"id\":1e3}", 1000},
        {"{\"id\":-0.0}", 0},
        {"{\"id\":true}", -1},
        {"{\"id\":false}", -1},
        {"{\"id\":\"5\"}", -1},
        {"{\"id\":null}", -1},
        {"{\"id\":[5]}", -1},
        {"{\"id\":{\"v\":5}}", -1},
    };
    for (const auto& c : cases) {
      JsonObject obj;
      CHECK(parseRequestObject(c.json, obj));
      CHECK(getInt64(obj, "id", -1) == c.expected);
    }
  }

  // Duplicate keys: last value wins
  {
    JsonObject obj;
    CHECK(parseRequestObject("{\"id\":1,\"id\":2,\"cmd\":\"open\",\"cmd\":\"close\"}", obj));
    CHECK(getInt64(obj, "id", -1) == 2);
    CHECK(getString(obj, "cmd") == "close");
  }

  // Strict scalar readers (no bool <-> number or string <-> number coercion)
  {
    JsonObject obj;
    CHECK(parseRequestObject(
        "{\"bTrue\":true,\"bInt\":1,\"bStr\":\"true\",\"dBool\":true,\"dStr\":\"100\",\"sNum\":123}", obj));
    CHECK(getBool(obj, "bTrue", false) == true);
    CHECK(getBool(obj, "bInt", false) == false);
    CHECK(getBool(obj, "bStr", false) == false);
    CHECK(getDouble(obj, "dBool", 99.0) == 99.0);
    CHECK(getDouble(obj, "dStr", 99.0) == 99.0);
    CHECK(getString(obj, "sNum", "fallback") == "fallback");
  }

  // parseOpenSource with Unicode, escapes, surrogate pairs, Windows paths, and wrong types
  {
    JsonObject obj;
    CHECK(
        parseRequestObject("{\"source\":\"Plustek \\u00c4\\u00d6\\u00dc\\u00df \\uD83D\\uDE00 \\\\ \\\"A\\\"\"}", obj));
    CHECK(parseOpenSource(obj) == "Plustek \xC3\x84\xC3\x96\xC3\x9C\xC3\x9F \xF0\x9F\x98\x80 \\ \"A\"");

    CHECK(parseRequestObject("{\"source\":\"C:\\\\scans\\\\\xD0\xA1\xD0\xBA\xD0\xB0\xD0\xBD\xE6\x89\xAB\"}", obj));
    CHECK(parseOpenSource(obj) == "C:\\scans\\\xD0\xA1\xD0\xBA\xD0\xB0\xD0\xBD\xE6\x89\xAB");

    CHECK(parseRequestObject("{\"source\":123}", obj));
    CHECK(parseOpenSource(obj).empty());
  }

  // parsePreviewParams
  {
    JsonObject obj;
    CHECK(parseRequestObject("{\"output\":\"C:\\\\tmp\\\\p.tif\"}", obj));
    PreviewParams p = parsePreviewParams(obj);
    CHECK(p.output == "C:\\tmp\\p.tif");
    CHECK(p.dpi == 100.0);

    CHECK(parseRequestObject("{\"output\":\"p.tif\",\"dpi\":150.5}", obj));
    p = parsePreviewParams(obj);
    CHECK(p.dpi == 150.5);

    CHECK(parseRequestObject("{\"output\":\"p.tif\",\"dpi\":0}", obj));
    p = parsePreviewParams(obj);
    CHECK(p.dpi == 100.0);

    CHECK(parseRequestObject("{\"output\":\"p.tif\",\"dpi\":-50}", obj));
    p = parsePreviewParams(obj);
    CHECK(p.dpi == 100.0);

    CHECK(parseRequestObject("{\"output\":\"p.tif\",\"dpi\":true}", obj));
    p = parsePreviewParams(obj);
    CHECK(p.dpi == 100.0);
  }

  // parseScanParams
  {
    JsonObject obj;
    CHECK(parseRequestObject("{\"output\":\"scan.tif\"}", obj));
    ScanParams s = parseScanParams(obj, 210.0, 297.0);
    CHECK(s.output == "scan.tif");
    CHECK(s.dpi == 300.0);
    CHECK(s.color == "rgb");
    CHECK(s.showUI == false);
    CHECK(s.hasArea == false);
    CHECK(s.areaMm[0] == 0.0 && s.areaMm[1] == 0.0 && s.areaMm[2] == 210.0 && s.areaMm[3] == 297.0);

    // dpi <= 0 is preserved in ScanParams (handleScan checks dpi > 0.0 before DTWAIN_SetResolution).
    CHECK(parseRequestObject(
        "{\"output\":\"s.tif\",\"dpi\":-10,\"color\":\"bw\",\"showUI\":true,\"areaMm\":[10,20.5,150,230.25]}", obj));
    s = parseScanParams(obj, 210.0, 297.0);
    CHECK(s.dpi == -10.0);
    CHECK(s.color == "bw");
    CHECK(s.showUI == true);
    CHECK(s.hasArea == true);
    CHECK(s.areaMm[0] == 10.0 && s.areaMm[1] == 20.5 && s.areaMm[2] == 150.0 && s.areaMm[3] == 230.25);

    // Invalid areaMm variants must leave hasArea == false and fallback areaMm untouched.
    const char* badAreas[] = {
        "{\"output\":\"s.tif\",\"showUI\":1,\"areaMm\":[]}", "{\"output\":\"s.tif\",\"areaMm\":[1,2,3]}",
        "{\"output\":\"s.tif\",\"areaMm\":[1,2,3,4,5]}",     "{\"output\":\"s.tif\",\"areaMm\":[0,0,\"10\",20]}",
        "{\"output\":\"s.tif\",\"areaMm\":[0,0,true,20]}",   "{\"output\":\"s.tif\",\"areaMm\":[-1,0,10,10]}",
        "{\"output\":\"s.tif\",\"areaMm\":[10,0,10,20]}",    "{\"output\":\"s.tif\",\"areaMm\":[10,20,30,10]}",
        "{\"output\":\"s.tif\",\"areaMm\":\"0,0,10,10\"}",
    };
    for (const char* json : badAreas) {
      CHECK(parseRequestObject(json, obj));
      s = parseScanParams(obj, 210.0, 297.0);
      CHECK(s.showUI == false);
      CHECK(s.hasArea == false);
      CHECK(s.areaMm[0] == 0.0 && s.areaMm[1] == 0.0 && s.areaMm[2] == 210.0 && s.areaMm[3] == 297.0);
    }
  }
}

bool runHelperProcess(const std::wstring& exePath,
                      const std::string& stdinBytes,
                      std::string& stdoutBytes,
                      DWORD& exitCode) {
  stdoutBytes.clear();
  exitCode = 1;

  SECURITY_ATTRIBUTES sa{};
  sa.nLength = sizeof(sa);
  sa.bInheritHandle = TRUE;

  HANDLE inRead = nullptr;
  HANDLE inWrite = nullptr;
  HANDLE outRead = nullptr;
  HANDLE outWrite = nullptr;
  if (!CreatePipe(&inRead, &inWrite, &sa, 0) || !CreatePipe(&outRead, &outWrite, &sa, 0)) {
    if (inRead)
      CloseHandle(inRead);
    if (inWrite)
      CloseHandle(inWrite);
    if (outRead)
      CloseHandle(outRead);
    if (outWrite)
      CloseHandle(outWrite);
    return false;
  }
  SetHandleInformation(inWrite, HANDLE_FLAG_INHERIT, 0);
  SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);

  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdInput = inRead;
  si.hStdOutput = outWrite;
  si.hStdError = GetStdHandle(STD_ERROR_HANDLE);

  PROCESS_INFORMATION pi{};
  std::wstring cmdLine = L"\"" + exePath + L"\"";
  const size_t slashPos = exePath.find_last_of(L"\\/");
  const std::wstring workDir = (slashPos != std::wstring::npos) ? exePath.substr(0, slashPos) : std::wstring();
  const wchar_t* workDirPtr = workDir.empty() ? nullptr : workDir.c_str();
  const BOOL created = CreateProcessW(exePath.c_str(), cmdLine.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                                      nullptr, workDirPtr, &si, &pi);
  CloseHandle(inRead);
  CloseHandle(outWrite);

  if (!created) {
    CloseHandle(inWrite);
    CloseHandle(outRead);
    return false;
  }

  size_t written = 0;
  while (written < stdinBytes.size()) {
    DWORD chunk = 0;
    const DWORD toWrite = static_cast<DWORD>(stdinBytes.size() - written);
    if (!WriteFile(inWrite, stdinBytes.data() + written, toWrite, &chunk, nullptr)) {
      break;
    }
    written += chunk;
  }
  CloseHandle(inWrite);

  char buf[4096];
  DWORD readBytes = 0;
  while (ReadFile(outRead, buf, sizeof(buf), &readBytes, nullptr) && readBytes > 0) {
    stdoutBytes.append(buf, buf + readBytes);
  }
  CloseHandle(outRead);

  const DWORD waitRes = WaitForSingleObject(pi.hProcess, 10000);
  if (waitRes != WAIT_OBJECT_0) {
    TerminateProcess(pi.hProcess, 1);
    WaitForSingleObject(pi.hProcess, 2000);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return false;
  }
  GetExitCodeProcess(pi.hProcess, &exitCode);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return true;
}

std::vector<std::string> splitLines(const std::string& text) {
  std::vector<std::string> lines;
  size_t start = 0;
  while (start < text.size()) {
    const size_t nl = text.find('\n', start);
    if (nl == std::string::npos) {
      lines.push_back(text.substr(start));
      break;
    }
    std::string line = text.substr(start, nl - start);
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    lines.push_back(std::move(line));
    start = nl + 1;
  }
  return lines;
}

void testRealHelperProcess(const std::wstring& exePath) {
  struct Step {
    std::string request;
    std::string expected;
  };
  const std::vector<Step> session = {
      {"\n", ""},
      {"\r\n", ""},
      {"   \r\n", "{\"id\":-1,\"ok\":false,\"error\":\"Invalid JSON request\"}"},
      {"not json\n", "{\"id\":-1,\"ok\":false,\"error\":\"Invalid JSON request\"}"},
      {"{\"id\":1,\"cmd\":\"close\"}\r\n", "{\"id\":1,\"ok\":true}"},
      {"{\"id\":9007199254740993,\"cmd\":\"unknown_\\u00c4\"}\n",
       "{\"id\":9007199254740993,\"ok\":false,\"error\":\"Unknown command: unknown_\xC3\x84\"}"},
      {"{\"id\":2,\"cmd\":\"open\"}\n", "{\"id\":2,\"ok\":false,\"error\":\"Missing 'source' parameter\"}"},
      {"{\"id\":3,\"cmd\":\"preview\",\"output\":\"C:\\\\tmp\\\\p.tif\",\"dpi\":150}\n",
       "{\"id\":3,\"ok\":false,\"error\":\"No scanner source is open\"}"},
      {"{\"id\":4,\"cmd\":\"scan\",\"output\":\"C:\\\\tmp\\\\s.tif\",\"dpi\":300,\"color\":\"rgb\",\"showUI\":false,"
       "\"areaMm\":[0,0,100,150]}\n",
       "{\"id\":4,\"ok\":false,\"error\":\"No scanner source is open\"}"},
      {"{\"id\":5}\n", "{\"id\":5,\"ok\":false,\"error\":\"Missing 'cmd' field\"}"},
      {"{\"id\":6,\"cmd\":\"quit\"}\n", "{\"id\":6,\"ok\":true}"},
  };

  std::string input;
  std::vector<std::string> expectedLines;
  for (const auto& step : session) {
    input += step.request;
    if (!step.expected.empty()) {
      expectedLines.push_back(step.expected);
    }
  }

  std::string output;
  DWORD exitCode = 1;
  CHECK(runHelperProcess(exePath, input, output, exitCode));
  CHECK(exitCode == 0);
  const std::vector<std::string> actualLines = splitLines(output);
  CHECK(actualLines.size() == expectedLines.size());
  for (size_t i = 0; i < expectedLines.size() && i < actualLines.size(); ++i) {
    if (actualLines[i] != expectedLines[i]) {
      std::fprintf(stderr, "Line %zu mismatch:\n  expected: %s\n  actual:   %s\n", i, expectedLines[i].c_str(),
                   actualLines[i].c_str());
      ++g_failures;
    }
  }

  // Last line at EOF without trailing newline
  {
    std::string eofOut;
    DWORD eofExit = 1;
    CHECK(runHelperProcess(exePath, "{\"id\":99,\"cmd\":\"close\"}", eofOut, eofExit));
    CHECK(eofExit == 0);
    const std::vector<std::string> eofLines = splitLines(eofOut);
    CHECK(eofLines.size() == 1);
    if (!eofLines.empty()) {
      CHECK(eofLines[0] == "{\"id\":99,\"ok\":true}");
    }
  }
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
  testDirectRequestReaders();
  if (argc >= 2 && argv[1] && *argv[1]) {
    testRealHelperProcess(argv[1]);
  }
  if (g_failures != 0) {
    std::fprintf(stderr, "Total failures: %d\n", g_failures);
    return 1;
  }
  std::printf("All TWAIN helper JSON tests passed.\n");
  return 0;
}
