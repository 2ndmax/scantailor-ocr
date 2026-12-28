# Reviewed analysis findings

The merger reads the JSON blocks below. Each decision applies only to the listed
source locations and diagnostics. The CSV keeps all findings, their original
messages, the review ID, date and reason. Filter Status for Review to see open work.

## Adding a decision

1. Reproduce the diagnostic or verify the invariant in the code. Give the decision
   a unique lowercase ID, the review date and a reason. Use "False positive" for
   incorrect diagnoses and "Accepted" for real findings deliberately left in place.
2. Copy the full clean commit ID from the log into Revision. Use the exact tool,
   check, log name and relevant version or configuration lines in Requires.
   Use Watch for additional source files that affect the whole decision.
   The merger checks both the logged revision and the working tree against Revision.
   Missing history, incomplete logs or changed source files reopen the affected sites.
3. In Sites, map each file and line to the exact diagnostic or an array of alternatives. Prefix is optional
   shared text. For UBSan member calls replace only the variable address with
   <address>. Every occurrence in a merged row must match the same review.
4. Check the resulting counts with a fresh merge. Changes to other files, callers
   or unlogged environment settings still need human review.

## Qt overload helpers on Windows

~~~json
{
  "Id": "qt-empty-base",
  "Status": "False positive",
  "Date": "2026-12-28",
  "Reason": "The MSVC ABI places the second empty base at offset 1 in a one-byte object. The Qt operator only returns the supplied pointer. An isolated clang-cl test reproduced the warning with and without Qt.",
  "Revision": "17415c2735bbcaabfccb619da64a8451c0f15873",
  "Tool": "UBSan",
  "Check": "insufficient-object-size",
  "Log": "08-ubsan-tests.log",
  "Watch": [
    "src/app/DefaultParamsDialog.ui",
    "src/app/FixDpiDialog.ui",
    "src/app/OutOfMemoryDialog.ui",
    "src/app/ProjectFilesDialog.ui",
    "src/app/RelinkingDialog.ui",
    "src/app/SettingsDialog.ui",
    "src/core/filters/fix_orientation/ui/OrientationDetectionDialog.ui"
  ],
  "Requires": [
    "# Compiler: clang version 22.1.3 (https://github.com/llvm/llvm-project e9846648fd6183ee6d8cbdb4502213fcf902a211)",
    "# Sanitizer flags (CFLAGS/CXXFLAGS env): -fsanitize=address,undefined -fsanitize-recover=address",
    "Config: Using QtTest library 6.12.1, Qt 6.12.1 (x86_64-little_endian-llp64 shared (dynamic) release build; by MSVC 2026), windows 11"
  ],
  "Prefix": "member call on address <address> with insufficient space for an object of type 'QNonConstOverload",
  "Sites": {
    "src/app/FixDpiDialog.cpp:21": ["<>' (in ui_FixDpiDialog.h:162)", "<>' (in ui_FixDpiDialog.h:163)"],
    "src/app/MainWindow.cpp:302": "<>'",
    "src/app/MainWindow.cpp:424": "<>'",
    "src/app/MainWindow.cpp:425": "<const QString &>'",
    "src/app/MainWindow.cpp:655": "<const PageId &>'",
    "src/app/MainWindow.cpp:656": "<const PageId &>'",
    "src/app/MainWindow.cpp:657": "<const PageInfo &>'",
    "src/app/MainWindow.cpp:658": "<const PageInfo &>'",
    "src/app/OutOfMemoryDialog.cpp:13": "<>' (in ui_OutOfMemoryDialog.h:296)",
    "src/app/ProjectFilesDialog.cpp:35": ["<>' (in ui_ProjectFilesDialog.h:239)", "<>' (in ui_ProjectFilesDialog.h:240)", "<>' (in ui_ProjectFilesDialog.h:241)"],
    "src/app/RelinkingDialog.cpp:47": "<>' (in ui_RelinkingDialog.h:150)",
    "src/app/RelinkingDialog.cpp:73": "<>'",
    "src/app/RelinkingDialog.cpp:74": "<>'",
    "src/app/SettingsDialog.cpp:24": ["<>' (in ui_SettingsDialog.h:495)", "<>' (in ui_SettingsDialog.h:496)"],
    "src/core/filters/fix_orientation/ui/OrientationDetectionDialog.cpp:15": "<>' (in ui_OrientationDetectionDialog.h:65)",
    "src/core/filters/output/ui/FilterUi.cpp:90": "<const PageId &>'",
    "src/core/filters/output/ui/FilterUi.cpp:124": "<const PageId &>'",
    "src/core/filters/page_layout/ui/FilterUi.cpp:47": "<const PageId &>'",
    "src/core/filters/page_layout/ui/OptionsWidget.cpp:39": "<const PageId &>'",
    "src/core/filters/page_split/ui/FilterUi.cpp:41": "<const PageInfo &>'",
    "src/qt_tests/tst_app_ui_qt.cpp:529": ["<>' (in ui_DefaultParamsDialog.h:673)", "<>' (in ui_DefaultParamsDialog.h:674)"],
    "src/qt_tests/tst_core_qt.cpp:336": "<const PageId &>'",
    "src/qt_tests/tst_core_qt.cpp:372": "<const PageId &>'",
    "src/qt_tests/tst_output_qt.cpp:113": "<const PageId &>'",
    "src/qt_tests/tst_output_qt.cpp:134": "<const PageId &>'",
    "src/qt_tests/tst_output_qt.cpp:281": "<const PageId &>'",
    "src/qt_tests/tst_page_layout_qt.cpp:91": "<const PageId &>'",
    "src/qt_tests/tst_page_split_qt.cpp:59": "<const PageInfo &>'"
  }
}
~~~

## Linear solver dimensions

~~~json
{
  "Id": "solver-template-field",
  "Status": "False positive",
  "Date": "2026-12-28",
  "Reason": "The solve templates read m_colsBX to size buffers and bound their column loops.",
  "Revision": "17415c2735bbcaabfccb619da64a8451c0f15873",
  "Tool": "clang-cl",
  "Check": "-Wunused-private-field",
  "Log": "07-clang-cl.log",
  "Requires": [
    "# Compiler: clang version 22.1.3 (https://github.com/llvm/llvm-project e9846648fd6183ee6d8cbdb4502213fcf902a211)"
  ],
  "Sites": {
    "src/math/LinearSolver.h:83": "private field 'm_colsBX' is not used"
  }
}
~~~

## Reference counting in BinaryImage

~~~json
{
  "Id": "binary-image-ref",
  "Watch": ["src/imageproc/BinaryImage.h"],
  "Status": "False positive",
  "Date": "2026-12-28",
  "Reason": "The source image still owns a reference during copy construction. Releasing another holder cannot free the shared data.",
  "Revision": "17415c2735bbcaabfccb619da64a8451c0f15873",
  "Tool": "clang-tidy",
  "Check": "clang-analyzer-unix.Malloc",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/imageproc/BinaryImage.cpp:94": "Use of memory after it is released"
  }
}
~~~

## Initialization in upstream jbig2enc

~~~json
{
  "Id": "jbig2-initialization",
  "Status": "Accepted",
  "Date": "2026-12-28",
  "Reason": "The next assignment overwrites w3 before any read. Keep this harmless initialization to minimize differences from upstream.",
  "Revision": "17415c2735bbcaabfccb619da64a8451c0f15873",
  "Tool": "clang-tidy",
  "Check": "clang-analyzer-deadcode.DeadStores",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/jbig2enc/jbig2arith.cpp:305": "Although the value stored to 'w3' is used in the enclosing expression, the value is never actually read from 'w3'"
  }
}
~~~

## Selected page snapshot

~~~json
{
  "Id": "selected-page-snapshot",
  "Watch": ["src/core/ProcessingTaskQueue.cpp"],
  "Status": "Accepted",
  "Date": "2026-12-28",
  "Reason": "Returning by value preserves the selected page when completing a task changes the selection.",
  "Revision": "17415c2735bbcaabfccb619da64a8451c0f15873",
  "Tool": "cppcheck",
  "Check": "returnByReference",
  "Log": "03-cppcheck.log",
  "Requires": [
    "# Cppcheck 2.23.0"
  ],
  "Sites": {
    "src/core/ProcessingTaskQueue.h:43": "Function 'selectedPage()' should return member 'm_selectedPage' by const reference."
  }
}
~~~
