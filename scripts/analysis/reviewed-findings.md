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
   For multiple runs, list every log in Log. All must satisfy Requires.
   Use Watch for additional source files that affect the whole decision.
   The merger checks both the logged revision and the working tree against Revision.
   Missing history, incomplete logs or changed source files reopen the affected sites.
3. In Sites, map each file and line to the exact diagnostic or an array of alternatives. Prefix is optional
   shared text. For UBSan member calls replace only the variable address with
   `<address>`. Every occurrence in a merged row must match the same review.
4. For an inlined GCC null warning, use one site per decision and list each
   verified path from the CSV in Callers. Only complete paths within src/
   qualify. All files in those paths are watched automatically.
5. Check the resulting counts with a fresh merge. Changes to other files, callers
   or unlogged environment settings still need human review.

## Qt overload helpers on Windows

Run `pwsh -File scripts/analysis/tests/qt-empty-base.ps1 -VcpkgRoot <vcpkg>`
in an x64 MSVC developer shell with clang-cl on PATH. The probe checks the
layout, the returned pointer and the UBSan diagnostic in both variants.
Each generated dialog watches its own UI file so unrelated edits stay local.

~~~json
{
  "Id": "qt-empty-base-fix-dpi-dialog",
  "Status": "False positive",
  "Date": "2026-12-31",
  "Reason": "The MSVC ABI puts the second empty base at offset 1 in a one-byte selector. Its operator only returns the supplied member pointer. The standalone probe reproduces this diagnostic with and without Qt.",
  "Revision": "f1b481e1ea35213ea0ef98d8ba7a4020711018c2",
  "Tool": "UBSan",
  "Check": "insufficient-object-size",
  "Log": "07-ubsan-tests.log",
  "Watch": ["src/app/FixDpiDialog.ui"],
  "Requires": ["# Compiler: clang version 22.1.3 (https://github.com/llvm/llvm-project e9846648fd6183ee6d8cbdb4502213fcf902a211)", "# Sanitizer flags (CFLAGS/CXXFLAGS env): -fsanitize=address,undefined -fsanitize-recover=address", "Config: Using QtTest library 6.12.1, Qt 6.12.1 (x86_64-little_endian-llp64 shared (dynamic) release build; by MSVC 2026), windows 11"],
  "Prefix": "member call on address <address> with insufficient space for an object of type 'QNonConstOverload",
  "Sites": {
    "src/app/FixDpiDialog.cpp:21": ["<>' (in ui_FixDpiDialog.h:162)", "<>' (in ui_FixDpiDialog.h:163)"]
  }
}
~~~

~~~json
{
  "Id": "qt-empty-base-main",
  "Status": "False positive",
  "Date": "2026-12-31",
  "Reason": "The MSVC ABI puts the second empty base at offset 1 in a one-byte selector. Its operator only returns the supplied member pointer. The standalone probe reproduces this diagnostic with and without Qt.",
  "Revision": "f1b481e1ea35213ea0ef98d8ba7a4020711018c2",
  "Tool": "UBSan",
  "Check": "insufficient-object-size",
  "Log": "07-ubsan-tests.log",
  "Watch": ["src/app/MainWindow.h", "src/core/gui/FilterOptionsWidget.h"],
  "Requires": ["# Compiler: clang version 22.1.3 (https://github.com/llvm/llvm-project e9846648fd6183ee6d8cbdb4502213fcf902a211)", "# Sanitizer flags (CFLAGS/CXXFLAGS env): -fsanitize=address,undefined -fsanitize-recover=address", "Config: Using QtTest library 6.12.1, Qt 6.12.1 (x86_64-little_endian-llp64 shared (dynamic) release build; by MSVC 2026), windows 11"],
  "Prefix": "member call on address <address> with insufficient space for an object of type 'QNonConstOverload",
  "Sites": {
    "src/app/MainWindow.cpp:402": "<const QString &>'",
    "src/app/MainWindow.cpp:636": "<const PageId &>'",
    "src/app/MainWindow.cpp:637": "<const PageId &>'",
    "src/app/MainWindow.cpp:638": "<const PageInfo &>'",
    "src/app/MainWindow.cpp:639": "<const PageInfo &>'"
  }
}
~~~

~~~json
{
  "Id": "qt-empty-base-out-of-memory-dialog",
  "Status": "False positive",
  "Date": "2026-12-31",
  "Reason": "The MSVC ABI puts the second empty base at offset 1 in a one-byte selector. Its operator only returns the supplied member pointer. The standalone probe reproduces this diagnostic with and without Qt.",
  "Revision": "f1b481e1ea35213ea0ef98d8ba7a4020711018c2",
  "Tool": "UBSan",
  "Check": "insufficient-object-size",
  "Log": "07-ubsan-tests.log",
  "Watch": ["src/app/OutOfMemoryDialog.ui"],
  "Requires": ["# Compiler: clang version 22.1.3 (https://github.com/llvm/llvm-project e9846648fd6183ee6d8cbdb4502213fcf902a211)", "# Sanitizer flags (CFLAGS/CXXFLAGS env): -fsanitize=address,undefined -fsanitize-recover=address", "Config: Using QtTest library 6.12.1, Qt 6.12.1 (x86_64-little_endian-llp64 shared (dynamic) release build; by MSVC 2026), windows 11"],
  "Prefix": "member call on address <address> with insufficient space for an object of type 'QNonConstOverload",
  "Sites": {
    "src/app/OutOfMemoryDialog.cpp:13": "<>' (in ui_OutOfMemoryDialog.h:296)"
  }
}
~~~

~~~json
{
  "Id": "qt-empty-base-project-files-dialog",
  "Status": "False positive",
  "Date": "2026-12-31",
  "Reason": "The MSVC ABI puts the second empty base at offset 1 in a one-byte selector. Its operator only returns the supplied member pointer. The standalone probe reproduces this diagnostic with and without Qt.",
  "Revision": "f1b481e1ea35213ea0ef98d8ba7a4020711018c2",
  "Tool": "UBSan",
  "Check": "insufficient-object-size",
  "Log": "07-ubsan-tests.log",
  "Watch": ["src/app/ProjectFilesDialog.ui"],
  "Requires": ["# Compiler: clang version 22.1.3 (https://github.com/llvm/llvm-project e9846648fd6183ee6d8cbdb4502213fcf902a211)", "# Sanitizer flags (CFLAGS/CXXFLAGS env): -fsanitize=address,undefined -fsanitize-recover=address", "Config: Using QtTest library 6.12.1, Qt 6.12.1 (x86_64-little_endian-llp64 shared (dynamic) release build; by MSVC 2026), windows 11"],
  "Prefix": "member call on address <address> with insufficient space for an object of type 'QNonConstOverload",
  "Sites": {
    "src/app/ProjectFilesDialog.cpp:36": ["<>' (in ui_ProjectFilesDialog.h:239)", "<>' (in ui_ProjectFilesDialog.h:240)", "<>' (in ui_ProjectFilesDialog.h:241)"]
  }
}
~~~

~~~json
{
  "Id": "qt-empty-base-relinking-dialog",
  "Status": "False positive",
  "Date": "2026-12-31",
  "Reason": "The MSVC ABI puts the second empty base at offset 1 in a one-byte selector. Its operator only returns the supplied member pointer. The standalone probe reproduces this diagnostic with and without Qt.",
  "Revision": "f1b481e1ea35213ea0ef98d8ba7a4020711018c2",
  "Tool": "UBSan",
  "Check": "insufficient-object-size",
  "Log": "07-ubsan-tests.log",
  "Watch": ["src/app/RelinkingDialog.ui", "src/app/RelinkingDialog.h"],
  "Requires": ["# Compiler: clang version 22.1.3 (https://github.com/llvm/llvm-project e9846648fd6183ee6d8cbdb4502213fcf902a211)", "# Sanitizer flags (CFLAGS/CXXFLAGS env): -fsanitize=address,undefined -fsanitize-recover=address", "Config: Using QtTest library 6.12.1, Qt 6.12.1 (x86_64-little_endian-llp64 shared (dynamic) release build; by MSVC 2026), windows 11"],
  "Prefix": "member call on address <address> with insufficient space for an object of type 'QNonConstOverload",
  "Sites": {
    "src/app/RelinkingDialog.cpp:47": "<>' (in ui_RelinkingDialog.h:150)",
    "src/app/RelinkingDialog.cpp:73": "<>'",
    "src/app/RelinkingDialog.cpp:74": "<>'"
  }
}
~~~

~~~json
{
  "Id": "qt-empty-base-settings-dialog",
  "Status": "False positive",
  "Date": "2026-12-31",
  "Reason": "The MSVC ABI puts the second empty base at offset 1 in a one-byte selector. Its operator only returns the supplied member pointer. The standalone probe reproduces this diagnostic with and without Qt.",
  "Revision": "f1b481e1ea35213ea0ef98d8ba7a4020711018c2",
  "Tool": "UBSan",
  "Check": "insufficient-object-size",
  "Log": "07-ubsan-tests.log",
  "Watch": ["src/app/SettingsDialog.ui"],
  "Requires": ["# Compiler: clang version 22.1.3 (https://github.com/llvm/llvm-project e9846648fd6183ee6d8cbdb4502213fcf902a211)", "# Sanitizer flags (CFLAGS/CXXFLAGS env): -fsanitize=address,undefined -fsanitize-recover=address", "Config: Using QtTest library 6.12.1, Qt 6.12.1 (x86_64-little_endian-llp64 shared (dynamic) release build; by MSVC 2026), windows 11"],
  "Prefix": "member call on address <address> with insufficient space for an object of type 'QNonConstOverload",
  "Sites": {
    "src/app/SettingsDialog.cpp:24": ["<>' (in ui_SettingsDialog.h:495)", "<>' (in ui_SettingsDialog.h:496)"]
  }
}
~~~

~~~json
{
  "Id": "qt-empty-base-orientation-detection-dialog",
  "Status": "False positive",
  "Date": "2026-12-31",
  "Reason": "The MSVC ABI puts the second empty base at offset 1 in a one-byte selector. Its operator only returns the supplied member pointer. The standalone probe reproduces this diagnostic with and without Qt.",
  "Revision": "f1b481e1ea35213ea0ef98d8ba7a4020711018c2",
  "Tool": "UBSan",
  "Check": "insufficient-object-size",
  "Log": "07-ubsan-tests.log",
  "Watch": ["src/core/filters/fix_orientation/ui/OrientationDetectionDialog.ui"],
  "Requires": ["# Compiler: clang version 22.1.3 (https://github.com/llvm/llvm-project e9846648fd6183ee6d8cbdb4502213fcf902a211)", "# Sanitizer flags (CFLAGS/CXXFLAGS env): -fsanitize=address,undefined -fsanitize-recover=address", "Config: Using QtTest library 6.12.1, Qt 6.12.1 (x86_64-little_endian-llp64 shared (dynamic) release build; by MSVC 2026), windows 11"],
  "Prefix": "member call on address <address> with insufficient space for an object of type 'QNonConstOverload",
  "Sites": {
    "src/core/filters/fix_orientation/ui/OrientationDetectionDialog.cpp:15": "<>' (in ui_OrientationDetectionDialog.h:65)"
  }
}
~~~

~~~json
{
  "Id": "qt-empty-base",
  "Status": "False positive",
  "Date": "2026-12-31",
  "Reason": "The MSVC ABI puts the second empty base at offset 1 in a one-byte selector. Its operator only returns the supplied member pointer. The standalone probe reproduces this diagnostic with and without Qt.",
  "Revision": "f1b481e1ea35213ea0ef98d8ba7a4020711018c2",
  "Tool": "UBSan",
  "Check": "insufficient-object-size",
  "Log": "07-ubsan-tests.log",
  "Watch": ["src/core/gui/FilterOptionsWidget.h"],
  "Requires": ["# Compiler: clang version 22.1.3 (https://github.com/llvm/llvm-project e9846648fd6183ee6d8cbdb4502213fcf902a211)", "# Sanitizer flags (CFLAGS/CXXFLAGS env): -fsanitize=address,undefined -fsanitize-recover=address", "Config: Using QtTest library 6.12.1, Qt 6.12.1 (x86_64-little_endian-llp64 shared (dynamic) release build; by MSVC 2026), windows 11"],
  "Prefix": "member call on address <address> with insufficient space for an object of type 'QNonConstOverload",
  "Sites": {
    "src/core/filters/output/ui/FilterUi.cpp:90": "<const PageId &>'",
    "src/core/filters/output/ui/FilterUi.cpp:122": "<const PageId &>'",
    "src/core/filters/page_layout/ui/FilterUi.cpp:47": "<const PageId &>'",
    "src/core/filters/page_layout/ui/OptionsWidget.cpp:39": "<const PageId &>'",
    "src/core/filters/page_split/ui/FilterUi.cpp:41": "<const PageInfo &>'",
    "src/qt_tests/tst_core_qt.cpp:336": "<const PageId &>'",
    "src/qt_tests/tst_core_qt.cpp:372": "<const PageId &>'",
    "src/qt_tests/tst_output_qt.cpp:113": "<const PageId &>'",
    "src/qt_tests/tst_output_qt.cpp:134": "<const PageId &>'",
    "src/qt_tests/tst_output_qt.cpp:281": "<const PageId &>'",
    "src/qt_tests/tst_page_layout_qt.cpp:91": "<const PageId &>'",
    "src/qt_tests/tst_page_split_qt.cpp:60": "<const PageInfo &>'"
  }
}
~~~

~~~json
{
  "Id": "qt-empty-base-default-params-dialog",
  "Status": "False positive",
  "Date": "2027-01-01",
  "Reason": "The MSVC ABI puts the second empty base at offset 1 in a one-byte selector. Its operator only returns the supplied member pointer. The standalone probe reproduces this diagnostic with and without Qt.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "UBSan",
  "Check": "insufficient-object-size",
  "Log": "07-ubsan-tests.log",
  "Watch": ["src/app/DefaultParamsDialog.ui"],
  "Requires": ["# Compiler: clang version 22.1.3 (https://github.com/llvm/llvm-project e9846648fd6183ee6d8cbdb4502213fcf902a211)", "# Sanitizer flags (CFLAGS/CXXFLAGS env): -fsanitize=address,undefined -fsanitize-recover=address", "Config: Using QtTest library 6.12.1, Qt 6.12.1 (x86_64-little_endian-llp64 shared (dynamic) release build; by MSVC 2026), windows 11"],
  "Prefix": "member call on address <address> with insufficient space for an object of type 'QNonConstOverload",
  "Sites": {
    "src/qt_tests/tst_app_ui_dialogs_qt.cpp:120": ["<>' (in ui_DefaultParamsDialog.h:673)", "<>' (in ui_DefaultParamsDialog.h:674)"]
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
  "Log": "06-clang-cl.log",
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
  "Date": "2026-12-30",
  "Reason": "The source image still owns a reference during copy construction. Releasing another holder cannot free the shared data.",
  "Revision": "78bfd9ee0b3ce5a5977e291ac40d40314713d613",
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

## Navigation snapshots

~~~json
{
  "Id": "page-navigation",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "Navigating to a different page can invalidate the incoming PageInfo. The copy preserves it across navigation.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "performance-unnecessary-copy-initialization",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/app/PageOperationsController.cpp:75": "local copy 'pageInfo' of the variable 'pageInfo_' of type 'const PageInfo' is never modified; consider avoiding the copy"
  }
}
~~~

## Relinking snapshots

~~~json
{
  "Id": "relink-prefixes",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The file change signal can clear both caller strings before the model updates folder prefixes. The snapshots preserve the original paths across synchronous callbacks.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "performance-unnecessary-copy-initialization",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/app/RelinkingDialog.cpp"
  ],
  "Sites": {
    "src/app/RelinkingModel.cpp:276": "local copy 'prefixCopy' of the variable 'prefix' of type 'const QString' is never modified; consider avoiding the copy",
    "src/app/RelinkingModel.cpp:277": "local copy 'replacementCopy' of the variable 'replacement' of type 'const QString' is never modified; consider avoiding the copy"
  }
}
~~~

## Selection after confirmation

~~~json
{
  "Id": "selection-dialog",
  "Status": "Accepted",
  "Date": "2026-12-28",
  "Reason": "The confirmation dialog can process events that destroy the item. Keep its page ID by value across the dialog.",
  "Revision": "17415c2735bbcaabfccb619da64a8451c0f15873",
  "Tool": "clang-tidy",
  "Check": "performance-unnecessary-copy-initialization",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/app/ThumbnailSequence.cpp:631": "local copy 'target' of the variable 'pageId' of type 'const PageId' is never modified; consider avoiding the copy",
    "src/app/ThumbnailSequence.cpp:689": "the const qualified variable 'target' of type 'const PageId' is copy-constructed from a const reference; consider making it a const reference"
  }
}
~~~

## IDs during selection changes

~~~json
{
  "Id": "selection-ids",
  "Status": "Accepted",
  "Date": "2026-12-28",
  "Reason": "Clearing or erasing selected IDs can invalidate a reference into the set before the change list is complete.",
  "Revision": "17415c2735bbcaabfccb619da64a8451c0f15873",
  "Tool": "clang-tidy",
  "Check": "performance-unnecessary-value-param",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/core/PageSelectionModel.h"
  ],
  "Sites": {
    "src/core/PageSelectionModel.cpp:229": "the parameter 'id' of type 'PageId' is copied for each invocation but only used as a const reference; consider making it a const reference",
    "src/core/PageSelectionModel.cpp:270": "the parameter 'id' of type 'PageId' is copied for each invocation but only used as a const reference; consider making it a const reference"
  }
}
~~~

## Bitwise combinations of flags

~~~json
{
  "Id": "flags",
  "Status": "False positive",
  "Date": "2027-01-01",
  "Reason": "The flag operators require a fixed unsigned underlying type. Combined bits are valid even without a named enumerator.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "clang-analyzer-optin.core.EnumCastOutOfRange",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/foundation/FlagOps.h"
  ],
  "Sites": {
    "src/app/ThumbnailSequence.h:279": [
      "The value '3' provided to the cast expression is not in the valid range of values for 'SelectionFlags'",
      "The value '5' provided to the cast expression is not in the valid range of values for 'SelectionFlags'",
      "The value '6' provided to the cast expression is not in the valid range of values for 'SelectionFlags'",
      "The value '9' provided to the cast expression is not in the valid range of values for 'SelectionFlags'",
      "The value '11' provided to the cast expression is not in the valid range of values for 'SelectionFlags'",
      "The value '13' provided to the cast expression is not in the valid range of values for 'SelectionFlags'"
    ],
    "src/math/spfit/FittableSpline.h:100": "The value '3' provided to the cast expression is not in the valid range of values for 'SampleFlags'",
    "src/math/spfit/PolylineModelShape.h:39": "The value '3' provided to the cast expression is not in the valid range of values for 'Flags'"
  }
}
~~~

## Page mode button IDs

~~~json
{
  "Id": "page-mode",
  "Status": "False positive",
  "Date": "2026-12-28",
  "Reason": "The group registers only disabled, automatic and manual enum values. Only checked buttons emit the change.",
  "Revision": "17415c2735bbcaabfccb619da64a8451c0f15873",
  "Tool": "clang-tidy",
  "Check": "clang-analyzer-optin.core.EnumCastOutOfRange",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/core/base/AutoManualMode.h"
  ],
  "Sites": {
    "src/core/filters/select_content/ui/DetectionPanel.cpp:33": "The value provided to the cast expression is not in the valid range of values for 'AutoManualMode'"
  }
}
~~~

## Apply dialog layout ownership

~~~json
{
  "Id": "scope-layout",
  "Status": "False positive",
  "Date": "2026-12-28",
  "Reason": "Both layout constructors take optionsBox as their parent. The dialog owns that group box.",
  "Revision": "17415c2735bbcaabfccb619da64a8451c0f15873",
  "Tool": "clang-tidy",
  "Check": "clang-analyzer-cplusplus.NewDeleteLeaks",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/gui/ApplyScopeDialog.cpp:53": "Potential leak of memory pointed to by 'optionsLayout'"
  }
}
~~~

## Binary run lengths

~~~json
{
  "Id": "run-width",
  "Status": "False positive",
  "Date": "2026-12-28",
  "Reason": "Each inclusive run lies within a row. Its positive length is bounded by the int image width before conversion to size_t.",
  "Revision": "17415c2735bbcaabfccb619da64a8451c0f15873",
  "Tool": "clang-tidy",
  "Check": "bugprone-misplaced-widening-cast",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/imageproc/ConnectivityMap.cpp:429": "either cast from 'int' to 'size_t' (aka 'unsigned long long') is ineffective, or there is loss of precision before the conversion",
    "src/imageproc/ConnectivityMap.cpp:447": "either cast from 'int' to 'size_t' (aka 'unsigned long long') is ineffective, or there is loss of precision before the conversion",
    "src/imageproc/ConnectivityMap.cpp:508": "either cast from 'int' to 'size_t' (aka 'unsigned long long') is ineffective, or there is loss of precision before the conversion"
  }
}
~~~

## Alternative gray sum storage

~~~json
{
  "Id": "gray-sums",
  "Status": "False positive",
  "Date": "2026-12-28",
  "Reason": "Construction engages exactly one private sum buffer. Neither is reset, so the 32-bit buffer exists when the 64-bit one does not.",
  "Revision": "17415c2735bbcaabfccb619da64a8451c0f15873",
  "Tool": "clang-tidy",
  "Check": "bugprone-unchecked-optional-access",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/imageproc/LocalWindow.h:121": "unchecked access to optional value"
  }
}
~~~

## Bit masks in the destination rectangle

~~~json
{
  "Id": "raster-offset",
  "Status": "False positive",
  "Date": "2026-12-28",
  "Reason": "The caller rejects empty rectangles and requires containment in the destination image. The nonnegative x coordinate modulo 32 gives a shift of 0 through 31.",
  "Revision": "17415c2735bbcaabfccb619da64a8451c0f15873",
  "Tool": "clang-tidy",
  "Check": "clang-analyzer-core.BitwiseShift",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/imageproc/RasterOp.h:305": "Right operand is negative in right shift"
  }
}
~~~

## Repeated cancellation checks

~~~json
{
  "Id": "cancel-token",
  "Status": "False positive",
  "Date": "2026-12-30",
  "Reason": "Another thread can change the atomic cancellation flag during image processing. The second check can therefore succeed.",
  "Revision": "ae8f1c16f08a5228e50fc8235976847cc1e8445c",
  "Tool": "cppcheck",
  "Check": "identicalConditionAfterEarlyExit",
  "Log": "03-cppcheck.log",
  "Requires": [
    "# Cppcheck 2.23.0"
  ],
  "Watch": [
    "src/foundation/TaskStatus.h"
  ],
  "Sites": {
    "src/core/filters/output/ui/PictureZoneEditor.cpp:165": "Identical condition 'cancelHandle->isCancelled()', second condition is always false",
    "src/core/filters/output/ui/TabbedImageView.cpp:115": "Identical condition 'cancel->isCancelled()', second condition is always false"
  }
}
~~~

## Binarization method constants

~~~json
{
  "Id": "method-table",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "Every entry in the private constexpr table supplies both the method and coefficient. There are no other constructions.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "cppcheck",
  "Check": "uninitMemberVarNoCtor",
  "Log": "03-cppcheck.log",
  "Requires": [
    "# Cppcheck 2.23.0"
  ],
  "Sites": {
    "src/core/filters/output/BlackWhiteOptions.cpp:56": "Member variable 'MethodSpec::method' has no initializer.",
    "src/core/filters/output/BlackWhiteOptions.cpp:58": "Member variable 'MethodSpec::coefficient' has no initializer."
  }
}
~~~

## View host copy construction

~~~json
{
  "Id": "host-copy",
  "Status": "False positive",
  "Date": "2026-12-28",
  "Reason": "The unique_ptr member already deletes implicit copy construction. The layout belongs to its parent widget.",
  "Revision": "17415c2735bbcaabfccb619da64a8451c0f15873",
  "Tool": "cppcheck",
  "Check": "noCopyConstructor",
  "Log": "03-cppcheck.log",
  "Requires": [
    "# Cppcheck 2.23.0"
  ],
  "Watch": [
    "src/app/MainAreaViewHost.h"
  ],
  "Sites": {
    "src/app/MainAreaViewHost.cpp:22": "Class 'MainAreaViewHost' does not have a copy constructor which is recommended since it has dynamic memory/resource management."
  }
}
~~~

## View host copy assignment

~~~json
{
  "Id": "host-assignment",
  "Status": "False positive",
  "Date": "2026-12-28",
  "Reason": "The unique_ptr member already deletes implicit copy assignment.",
  "Revision": "17415c2735bbcaabfccb619da64a8451c0f15873",
  "Tool": "cppcheck",
  "Check": "noOperatorEq",
  "Log": "03-cppcheck.log",
  "Requires": [
    "# Cppcheck 2.23.0"
  ],
  "Watch": [
    "src/app/MainAreaViewHost.h"
  ],
  "Sites": {
    "src/app/MainAreaViewHost.cpp:22": "Class 'MainAreaViewHost' does not have a operator= which is recommended since it has dynamic memory/resource management."
  }
}
~~~

## Matrix scratch storage

~~~json
{
  "Id": "matrix-storage",
  "Status": "Accepted",
  "Date": "2026-12-28",
  "Reason": "The backing array is uninitialized scratch space. Allocation advances the cursor without reading elements. Callers must write before reading.",
  "Revision": "17415c2735bbcaabfccb619da64a8451c0f15873",
  "Tool": "cppcheck",
  "Check": "uninitMemberVar",
  "Log": "03-cppcheck.log",
  "Requires": [
    "# Cppcheck 2.23.0"
  ],
  "Sites": {
    "src/math/MatrixCalc.h:29": [
      "Member variable 'StaticPool < double , 128 >::m_buf' is not initialized in the constructor.",
      "Member variable 'StaticPool < double , 3 >::m_buf' is not initialized in the constructor.",
      "Member variable 'StaticPool < double , 36 >::m_buf' is not initialized in the constructor.",
      "Member variable 'StaticPool < double , 4 >::m_buf' is not initialized in the constructor.",
      "Member variable 'StaticPool < double , 8 >::m_buf' is not initialized in the constructor.",
      "Member variable 'StaticPool < unsigned long long , 1 >::m_buf' is not initialized in the constructor.",
      "Member variable 'StaticPool < unsigned long long , 3 >::m_buf' is not initialized in the constructor.",
      "Member variable 'StaticPool < unsigned long long , 9 >::m_buf' is not initialized in the constructor."
    ]
  }
}
~~~

## PNG error handling

~~~json
{
  "Id": "png-jump",
  "Status": "Accepted",
  "Date": "2026-12-28",
  "Reason": "The PNG handle predates setjmp. The read callback has no objects requiring destruction across the jump, and later objects are created after png_read_info.",
  "Revision": "17415c2735bbcaabfccb619da64a8451c0f15873",
  "Tool": "MSVC",
  "Check": "C4611",
  "Log": [
    "01-msvc-analyze.log",
    "05-msvc-zc-preprocessor.log"
  ],
  "Requires": [
    "# Compiler: Microsoft (R) C/C++ Optimizing Compiler Version 19.52.37032 for x64"
  ],
  "Sites": {
    "src/core/base/PngMetadataLoader.cpp:89": "Interaktion zwischen \"_setjmp\" und C++-Objektlöschung ist nicht portierbar."
  }
}
~~~

## JPEG error manager alignment

~~~json
{
  "Id": "jpeg-alignment",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The jump buffer requires alignment. The shared JPEG error manager is never serialized. Padding keeps its jump buffer correctly aligned.",
  "Revision": "78bfd9ee0b3ce5a5977e291ac40d40314713d613",
  "Tool": "MSVC",
  "Check": "C4324",
  "Log": "05-msvc-zc-preprocessor.log",
  "Requires": [
    "# Compiler: Microsoft (R) C/C++ Optimizing Compiler Version 19.52.37032 for x64"
  ],
  "Sites": {
    "src/core/base/JpegErrorManager.h:50": "\"JpegErrorManager\": Die Struktur wurde aufgrund des Ausrichtungsspezifizierers aufgefüllt."
  }
}
~~~

## Despeckle benchmark levels

~~~json
{
  "Id": "bench-levels",
  "Status": "False positive",
  "Date": "2026-12-30",
  "Reason": "The summary loop uses indices 0 through 2 for both the three-element byLevel array and the three level names.",
  "Revision": "78bfd9ee0b3ce5a5977e291ac40d40314713d613",
  "Tool": "MSVC",
  "Check": "C28020",
  "Log": "01-msvc-analyze.log",
  "Requires": [
    "# Compiler: Microsoft (R) C/C++ Optimizing Compiler Version 19.52.37032 for x64"
  ],
  "Watch": [
    "src/tools/despeckle_compare/SpotSheet.h"
  ],
  "Sites": {
    "src/tools/despeckle_compare/Bench.cpp:956": "Der Ausdruck \"_Param_(1)<3\" ist bei diesem Aufruf nicht \"True\".: Lines: 943, 944, 945, 946, 945, 946, 945, 948, 949, 950, 951, 952, 953, 951, 952, 953, 951, 956"
  }
}
~~~

## Integral image storage lifetime

~~~json
{
  "Id": "integral-storage",
  "Status": "False positive",
  "Date": "2026-12-28",
  "Reason": "Both constructors call init, which sets m_data to null or an allocation. An unengaged optional never destroys its payload.",
  "Revision": "17415c2735bbcaabfccb619da64a8451c0f15873",
  "Tool": "GCC",
  "Check": "-Wmaybe-uninitialized",
  "Log": "11-gcc-sanitizers-build.log",
  "Requires": [
    "# Compiler: g++ (Ubuntu 15.2.0-16ubuntu1) 15.2.0"
  ],
  "Watch": [
    "src/imageproc/LocalWindow.h"
  ],
  "Sites": {
    "src/imageproc/IntegralImage.h:107": [
      "‘((imageproc::IntegralImage<long unsigned int>*)((char*)this + 8))[1].imageproc::IntegralImage<long unsigned int>::m_data’ may be used uninitialized",
      "‘*(imageproc::IntegralImage<unsigned int>*)this.imageproc::IntegralImage<unsigned int>::m_data’ may be used uninitialized"
    ]
  }
}
~~~

## Padded gradient grid

~~~json
{
  "Id": "gradient-padding",
  "Status": "False positive",
  "Date": "2026-12-28",
  "Reason": "The caller allocates the grid for a nonempty image with one padding cell. The derivative routine checks dimensions and padding before filling the border.",
  "Revision": "17415c2735bbcaabfccb619da64a8451c0f15873",
  "Tool": "GCC",
  "Check": "-Wnull-dereference",
  "Log": "11-gcc-warnings.log",
  "Requires": [
    "# Compiler: g++ (Ubuntu 15.2.0-16ubuntu1) 15.2.0"
  ],
  "Watch": [
    "src/foundation/Grid.h"
  ],
  "Sites": {
    "src/dewarping/TopBottomEdgeTracer.cpp:107": "potential null pointer dereference",
    "src/dewarping/TopBottomEdgeTracer.cpp:108": "potential null pointer dereference"
  }
}
~~~

## Network reply lifetime

~~~json
{
  "Id": "reply-guards",
  "Status": "False positive",
  "Date": "2026-12-28",
  "Reason": "The downloader checks the guarded reply on its owning thread before reading or aborting it. Destruction disconnects callbacks before aborting.",
  "Revision": "17415c2735bbcaabfccb619da64a8451c0f15873",
  "Tool": "GCC",
  "Check": "-Wnull-dereference",
  "Log": "11-gcc-warnings.log",
  "Requires": [
    "# Compiler: g++ (Ubuntu 15.2.0-16ubuntu1) 15.2.0"
  ],
  "Watch": [
    "src/core/TessdataDownloader.h"
  ],
  "Sites": {
    "src/core/TessdataDownloader.cpp:64": "potential null pointer dereference",
    "src/core/TessdataDownloader.cpp:206": "potential null pointer dereference",
    "src/core/TessdataDownloader.cpp:411": "potential null pointer dereference",
    "src/core/TessdataDownloader.cpp:473": "potential null pointer dereference"
  }
}
~~~

## Clazy copy operations

These decisions depend on the exact diagnostic and Clazy version. Enabling
additional checks does not change the ownership or signal contracts below.

The test sources TestExportOnly.cpp, TestStageSequence.cpp and
TestFoundationContainers.cpp were rechecked separately with Clazy 1.17
at the source state of `f8662f2c`. Older full logs still require review
for those files until a new run confirms their current locations.

~~~json
{
  "Id": "vector-backed-maps",
  "Status": "Accepted",
  "Date": "2026-12-31",
  "Reason": "The vector owns the storage. The copy constructor rebinds the interior pointer to the copy and assignment swaps both together. The implicit destructor releases the vector exactly once.",
  "Revision": "f1b481e1ea35213ea0ef98d8ba7a4020711018c2",
  "Tool": "clazy",
  "Check": "-Wclazy-rule-of-three",
  "Log": "14-clazy.log",
  "Watch": ["src/imageproc/ConnectivityMap.cpp"],
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/imageproc/ConnectivityMap.h:93": "imageproc::ConnectivityMap has copy-ctor, copy-assignment but not dtor"
  }
}
~~~

~~~json
{
  "Id": "influence-map-storage",
  "Status": "Accepted",
  "Date": "2026-12-31",
  "Reason": "The vector owns the storage. The copy constructor rebinds the interior pointer to the copy and assignment swaps both together. The implicit destructor releases the vector exactly once.",
  "Revision": "f1b481e1ea35213ea0ef98d8ba7a4020711018c2",
  "Tool": "clazy",
  "Check": "-Wclazy-rule-of-three",
  "Log": "14-clazy.log",
  "Watch": ["src/imageproc/InfluenceMap.cpp"],
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/imageproc/InfluenceMap.h:24": "imageproc::InfluenceMap has copy-ctor, copy-assignment but not dtor"
  }
}
~~~

~~~json
{
  "Id": "throwing-copy-assignment",
  "Status": "False positive",
  "Date": "2026-12-31",
  "Reason": "ThrowingCopy explicitly defaults copy assignment. Assignment copies the value of an existing instance and must leave the live instance count unchanged.",
  "Revision": "f8662f2c967f8a6a3452575abe53142a71b07364",
  "Tool": "clazy",
  "Check": "-Wclazy-rule-of-three",
  "Log": "14-clazy.log",
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/foundation/tests/TestFoundationContainers.cpp:29": "(anonymous namespace)::ThrowingCopy has dtor, copy-ctor but not copy-assignment"
  }
}
~~~

## Selection changes and icon ownership

~~~json
{
  "Id": "selection-id-lifetime",
  "Status": "Accepted",
  "Date": "2026-12-29",
  "Reason": "selected() exposes the set by reference. A caller can pass one of its elements. select clears the set and toggle erases the element before using the ID again, so both need a stable copy.",
  "Revision": "ea647de1f59e472ab24ee0ba45363bbccbd9a063",
  "Tool": "clazy",
  "Check": "-Wclazy-function-args-by-ref",
  "Log": "14-clazy.log",
  "Watch": ["src/core/PageSelectionModel.h"],
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/core/PageSelectionModel.cpp:229": "PageSelectionModel::select: Missing reference on non-trivial type (PageId id)",
    "src/core/PageSelectionModel.cpp:270": "PageSelectionModel::toggle: Missing reference on non-trivial type (PageId id)"
  }
}
~~~

~~~json
{
  "Id": "icon-pack-ownership",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "IconPack::mergeWith takes ownership of the supplied pack. The test doubles must match the virtual function's unique_ptr parameter by value.",
  "Revision": "ec8137131a1d743c71f0ead77afea49ceaa10f10",
  "Tool": "clazy",
  "Check": "-Wclazy-function-args-by-ref",
  "Log": "14-clazy.log",
  "Watch": ["src/core/gui/IconPack.h"],
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/qt_tests/tst_core_qt.cpp:770": "TestCoreQt::testColorSchemeManagerAndIconProviderIsolation()::StubIconPack::mergeWith: Missing reference on non-trivial type (std::unique_ptr<IconPack>)",
    "src/qt_tests/tst_page_split_qt.cpp:351": "TestPageSplitQt::testUnremoveButtonDisabledOutsideTwoPages()::StubIconPack::mergeWith: Missing reference on non-trivial type (std::unique_ptr<IconPack>)"
  }
}
~~~

## Thumbnail invalidation signals

~~~json
{
  "Id": "thumbnail-signals",
  "Status": "Accepted",
  "Date": "2026-12-29",
  "Reason": "PageId invalidates the thumbnail. PageInfo also updates the stored page information. MainWindow selects each signal and its matching slot explicitly with qOverload.",
  "Revision": "17415c2735bbcaabfccb619da64a8451c0f15873",
  "Tool": "clazy",
  "Check": "-Wclazy-overloaded-signal",
  "Log": "14-clazy.log",
  "Watch": ["src/app/ThumbnailSequence.cpp"],
  "Requires": [
    "# Compiler: clazy version: 1.17"
  ],
  "Sites": {
    "src/core/gui/FilterOptionsWidget.h:22": "signal invalidateThumbnail is overloaded",
    "src/core/gui/FilterOptionsWidget.h:28": "signal invalidateThumbnail is overloaded"
  }
}
~~~

## Test helpers using virtual callbacks

~~~json
{
  "Id": "qt-test-callbacks",
  "Status": "Accepted",
  "Date": "2026-12-31",
  "Reason": "These test doubles override virtual methods and event filters. Their tests use no subclass signals, properties or meta-object lookup.",
  "Revision": "f8662f2c967f8a6a3452575abe53142a71b07364",
  "Tool": "clazy",
  "Check": "-Wclazy-missing-qobject-macro",
  "Log": "14-clazy.log",
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/core/tests/CommandLineTestHelpers.h:178": "cli_test::CancelOnProgressDevice is missing a Q_OBJECT macro",
    "src/core/tests/TestExportOnly.cpp:223": "(anonymous namespace)::StreamCallbackDevice is missing a Q_OBJECT macro",
    "src/qt_tests/tst_main_window_batch_cli_qt.cpp:77": "(anonymous namespace)::ModalDialogWatchdog is missing a Q_OBJECT macro",
    "src/qt_tests/tst_ux_interactions_qt.cpp:277": "DebugTranslator is missing a Q_OBJECT macro",
    "src/qt_tests/tst_ux_interactions_qt.cpp:358": "PaintCounter is missing a Q_OBJECT macro"
  }
}
~~~

## Models using inherited signals

~~~json
{
  "Id": "qt-inherited-model-signals",
  "Status": "Accepted",
  "Date": "2026-12-31",
  "Reason": "These models and proxies implement virtual methods and use inherited model signals. No caller relies on subclass meta-object identity.",
  "Revision": "8c6df636ec6b85f1ecfb5331bba851179984597e",
  "Tool": "clazy",
  "Check": "-Wclazy-missing-qobject-macro",
  "Log": "14-clazy.log",
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/app/FixDpiTreeModel.h:28": "FixDpiTreeModel is missing a Q_OBJECT macro",
    "src/app/FixDpiTreeModel.h:103": "FixDpiFilterModel is missing a Q_OBJECT macro",
    "src/app/PageOperationsController.cpp:39": "(anonymous namespace)::InsertFileProxyModel is missing a Q_OBJECT macro",
    "src/app/ProjectFilesModel.h:20": "ProjectFilesModel is missing a Q_OBJECT macro",
    "src/app/ProjectFilesModel.h:101": "ProjectFilesSortingModel is missing a Q_OBJECT macro",
    "src/app/RelinkingSortingModel.h:9": "RelinkingSortingModel is missing a Q_OBJECT macro"
  }
}
~~~

~~~json
{
  "Id": "qt-relinking-signals",
  "Status": "Accepted",
  "Date": "2026-12-31",
  "Reason": "RelinkingModel implements virtual methods and emits inherited model signals without subclass metadata.",
  "Revision": "f1b481e1ea35213ea0ef98d8ba7a4020711018c2",
  "Tool": "clazy",
  "Check": "-Wclazy-missing-qobject-macro",
  "Log": "14-clazy.log",
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/app/RelinkingModel.h:27": "RelinkingModel is missing a Q_OBJECT macro"
  },
  "Watch": ["src/app/RelinkingModel.cpp"]
}
~~~

## Style and event overrides

~~~json
{
  "Id": "qt-style-overrides",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "Qt invokes these event filters and style hooks through virtual dispatch. They expose no additional meta-object members.",
  "Revision": "6baf694b22cf2b894b8a064bd2338ac80df563a9",
  "Tool": "clazy",
  "Check": "-Wclazy-missing-qobject-macro",
  "Log": "14-clazy.log",
  "Requires": [
    "# Compiler: clazy version: 1.17"
  ],
  "Sites": {
    "src/core/gui/Application.h:20": "WheelFocusTracker is missing a Q_OBJECT macro",
    "src/core/gui/CollapsibleGroupBox.cpp:21": "(anonymous namespace)::BoldTitlePainter is missing a Q_OBJECT macro",
    "src/core/gui/FocusFrameStyle.h:17": "FocusFrameStyle is missing a Q_OBJECT macro",
    "src/core/gui/NativeColorScheme.cpp:68": "(anonymous namespace)::NativeWindows11Style is missing a Q_OBJECT macro"
  }
}
~~~

## Widgets using inherited Qt metadata

~~~json
{
  "Id": "qt-inherited-widget-metadata",
  "Status": "Accepted",
  "Date": "2026-12-31",
  "Reason": "The widgets use inherited Qt metadata, overrides and ordinary C++ methods. No subclass signals, properties, translation context or runtime Qt casts are required.",
  "Revision": "f1b481e1ea35213ea0ef98d8ba7a4020711018c2",
  "Tool": "clazy",
  "Check": "-Wclazy-missing-qobject-macro",
  "Log": "14-clazy.log",
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/app/DefaultParamsProfileController.cpp:38": "(anonymous namespace)::ReadOnlyCover is missing a Q_OBJECT macro",
    "src/app/ElidedPathLabel.h:20": "ElidedPathLabel is missing a Q_OBJECT macro",
    "src/app/LoadFilesStatusDialog.h:12": "LoadFilesStatusDialog is missing a Q_OBJECT macro",
    "src/app/MainWindow.cpp:426": "LowerPanel is missing a Q_OBJECT macro",
    "src/app/NewOpenProjectPanel.cpp:35": "(anonymous namespace)::RecentProjectEntry is missing a Q_OBJECT macro",
    "src/core/gui/AccentFrameButton.h:17": "AccentFrameButton is missing a Q_OBJECT macro",
    "src/core/gui/NonOwningWidget.h:13": "NonOwningWidget is missing a Q_OBJECT macro",
    "src/core/gui/PageOptionsWidget.h:13": "PageOptionsWidget is missing a Q_OBJECT macro",
    "src/core/gui/ProcessingIndicationWidget.h:18": "ProcessingIndicationWidget is missing a Q_OBJECT macro",
    "src/core/gui/SkinnedButton.h:21": "SkinnedButton is missing a Q_OBJECT macro",
    "src/core/gui/stages/FilterUiSequence.cpp:22": "(anonymous namespace)::ErrWidget is missing a Q_OBJECT macro",
    "src/core/gui/ZoneEditorBase.h:14": "ZoneEditorBase is missing a Q_OBJECT macro"
  }
}
~~~

## Thumbnail queue iterators

~~~json
{
  "Id": "gcc-thumbnail-load-queue",
  "Status": "False positive",
  "Date": "2026-12-30",
  "Reason": "The cache mutex protects the nonempty queue check and the read of the first item. The sequenced index therefore has a valid first image ID.",
  "Revision": "6baf694b22cf2b894b8a064bd2338ac80df563a9",
  "Tool": "GCC",
  "Check": "-Wnull-dereference",
  "Log": "11-gcc-warnings.log",
  "Requires": [
    "# Compiler: g++ (Ubuntu 15.2.0-16ubuntu1) 15.2.0"
  ],
  "Callers": [
    "src/core/base/ThumbnailPixmapCache.cpp:537:25"
  ],
  "Sites": {
    "src/core/base/ImageId.h:13": "potential null pointer dereference"
  }
}
~~~

## Page layout aggregate dimensions

~~~json
{
  "Id": "gcc-layout-aggregate",
  "Status": "False positive",
  "Date": "2026-12-30",
  "Reason": "The aggregate returns early for an empty container. Both sorted indices cover the same items under the settings lock, so each has a valid first element.",
  "Revision": "6baf694b22cf2b894b8a064bd2338ac80df563a9",
  "Tool": "GCC",
  "Check": "-Wnull-dereference",
  "Log": "11-gcc-warnings.log",
  "Requires": [
    "# Compiler: g++ (Ubuntu 15.2.0-16ubuntu1) 15.2.0"
  ],
  "Callers": [
    "src/core/filters/page_layout/Settings.cpp:40:69 > src/core/filters/page_layout/Settings.cpp:53:66 > src/core/filters/page_layout/Settings.cpp:119:78 > src/core/filters/page_layout/Settings.cpp:114:10 > src/core/filters/page_layout/Settings.cpp:326:28",
    "src/core/filters/page_layout/Settings.cpp:40:69 > src/core/filters/page_layout/Settings.cpp:52:65 > src/core/filters/page_layout/Settings.cpp:119:78 > src/core/filters/page_layout/Settings.cpp:114:10 > src/core/filters/page_layout/Settings.cpp:326:28",
    "src/core/filters/page_layout/Settings.cpp:40:69 > src/core/filters/page_layout/Settings.cpp:53:66 > src/core/filters/page_layout/Settings.cpp:119:78 > src/core/filters/page_layout/Settings.cpp:114:10 > src/core/filters/page_layout/Settings.cpp:150:45 > src/core/filters/page_layout/Settings.cpp:309:35",
    "src/core/filters/page_layout/Settings.cpp:40:69 > src/core/filters/page_layout/Settings.cpp:52:65 > src/core/filters/page_layout/Settings.cpp:119:78 > src/core/filters/page_layout/Settings.cpp:114:10 > src/core/filters/page_layout/Settings.cpp:150:45 > src/core/filters/page_layout/Settings.cpp:309:35",
    "src/core/filters/page_layout/Settings.cpp:40:69 > src/core/filters/page_layout/Settings.cpp:53:66 > src/core/filters/page_layout/Settings.cpp:119:78 > src/core/filters/page_layout/Settings.cpp:114:10 > src/core/filters/page_layout/Settings.cpp:153:60 > src/core/filters/page_layout/Settings.cpp:309:35",
    "src/core/filters/page_layout/Settings.cpp:40:69 > src/core/filters/page_layout/Settings.cpp:52:65 > src/core/filters/page_layout/Settings.cpp:119:78 > src/core/filters/page_layout/Settings.cpp:114:10 > src/core/filters/page_layout/Settings.cpp:153:60 > src/core/filters/page_layout/Settings.cpp:309:35",
    "src/core/filters/page_layout/Settings.cpp:40:69 > src/core/filters/page_layout/Settings.cpp:53:66 > src/core/filters/page_layout/Settings.cpp:119:78 > src/core/filters/page_layout/Settings.cpp:114:10 > src/core/filters/page_layout/Settings.cpp:262:44",
    "src/core/filters/page_layout/Settings.cpp:40:69 > src/core/filters/page_layout/Settings.cpp:52:65 > src/core/filters/page_layout/Settings.cpp:119:78 > src/core/filters/page_layout/Settings.cpp:114:10 > src/core/filters/page_layout/Settings.cpp:262:44",
    "src/core/filters/page_layout/Settings.cpp:40:69 > src/core/filters/page_layout/Settings.cpp:53:66 > src/core/filters/page_layout/Settings.cpp:119:78 > src/core/filters/page_layout/Settings.cpp:114:10 > src/core/filters/page_layout/Settings.cpp:274:43",
    "src/core/filters/page_layout/Settings.cpp:40:69 > src/core/filters/page_layout/Settings.cpp:52:65 > src/core/filters/page_layout/Settings.cpp:119:78 > src/core/filters/page_layout/Settings.cpp:114:10 > src/core/filters/page_layout/Settings.cpp:274:43",
    "src/core/filters/page_layout/Settings.cpp:40:69 > src/core/filters/page_layout/Settings.cpp:53:66 > src/core/filters/page_layout/Settings.cpp:119:78 > src/core/filters/page_layout/Settings.cpp:114:10 > src/core/filters/page_layout/Settings.cpp:150:45 > src/core/filters/page_layout/Settings.cpp:302:35",
    "src/core/filters/page_layout/Settings.cpp:40:69 > src/core/filters/page_layout/Settings.cpp:52:65 > src/core/filters/page_layout/Settings.cpp:119:78 > src/core/filters/page_layout/Settings.cpp:114:10 > src/core/filters/page_layout/Settings.cpp:150:45 > src/core/filters/page_layout/Settings.cpp:302:35",
    "src/core/filters/page_layout/Settings.cpp:40:69 > src/core/filters/page_layout/Settings.cpp:53:66 > src/core/filters/page_layout/Settings.cpp:119:78 > src/core/filters/page_layout/Settings.cpp:114:10 > src/core/filters/page_layout/Settings.cpp:153:60 > src/core/filters/page_layout/Settings.cpp:302:35",
    "src/core/filters/page_layout/Settings.cpp:40:69 > src/core/filters/page_layout/Settings.cpp:52:65 > src/core/filters/page_layout/Settings.cpp:119:78 > src/core/filters/page_layout/Settings.cpp:114:10 > src/core/filters/page_layout/Settings.cpp:153:60 > src/core/filters/page_layout/Settings.cpp:302:35"
  ],
  "Sites": {
    "src/core/filters/page_layout/Alignment.h:85": "potential null pointer dereference"
  }
}
~~~

## Services and models with explicit owners

~~~json
{
  "Id": "qt-managed-services",
  "Status": "Accepted",
  "Date": "2026-12-31",
  "Reason": "Their controllers or facades own these objects through unique_ptr. A second owner could destroy the object while its handle is still live.",
  "Revision": "f1b481e1ea35213ea0ef98d8ba7a4020711018c2",
  "Tool": "clazy",
  "Check": "-Wclazy-ctor-missing-parent-argument",
  "Log": "14-clazy.log",
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/app/FixDpiTreeModel.h:28": "FixDpiTreeModel should take QObject parent argument in CTOR",
    "src/app/ProjectFilesModel.h:20": "ProjectFilesModel should take QObject parent argument in CTOR",
    "src/app/ThumbnailSequence.h:29": "ThumbnailSequence should take QObject parent argument in CTOR",
    "src/core/BackgroundExecutor.cpp:26": "BackgroundExecutor::Impl should take QObject parent argument in CTOR",
    "src/core/ExportJob.h:134": "ExportJob should take QObject parent argument in CTOR"
  }
}
~~~

~~~json
{
  "Id": "qt-thumbnail-cache-impl",
  "Status": "Accepted",
  "Date": "2026-12-31",
  "Reason": "ThumbnailPixmapCache owns its implementation through unique_ptr. A QObject parent would introduce a second owner.",
  "Revision": "f1b481e1ea35213ea0ef98d8ba7a4020711018c2",
  "Tool": "clazy",
  "Check": "-Wclazy-ctor-missing-parent-argument",
  "Log": "14-clazy.log",
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/core/base/ThumbnailPixmapCache.cpp:88": "ThumbnailPixmapCache::Impl should take QObject parent argument in CTOR"
  },
  "Watch": ["src/core/base/ThumbnailPixmapCache.h"]
}
~~~

## Embedded Qt objects

~~~json
{
  "Id": "qt-member-lifetime",
  "Status": "Accepted",
  "Date": "2026-12-31",
  "Reason": "These objects live as members or local values. Their containing objects or scopes determine destruction.",
  "Revision": "f1b481e1ea35213ea0ef98d8ba7a4020711018c2",
  "Tool": "clazy",
  "Check": "-Wclazy-ctor-missing-parent-argument",
  "Log": "14-clazy.log",
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/app/ThumbnailSequence.cpp:34": "ThumbnailSequence::GraphicsScene should take QObject parent argument in CTOR",
    "src/core/gui/Application.h:20": "WheelFocusTracker should take QObject parent argument in CTOR"
  }
}
~~~

~~~json
{
  "Id": "qt-relinking-member",
  "Status": "Accepted",
  "Date": "2026-12-31",
  "Reason": "RelinkingDialog owns the model as a direct member and controls its lifetime.",
  "Revision": "f1b481e1ea35213ea0ef98d8ba7a4020711018c2",
  "Tool": "clazy",
  "Check": "-Wclazy-ctor-missing-parent-argument",
  "Log": "14-clazy.log",
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/app/RelinkingModel.h:27": "RelinkingModel should take QObject parent argument in CTOR"
  },
  "Watch": ["src/app/RelinkingDialog.h"]
}
~~~

~~~json
{
  "Id": "qt-editable-zones-member",
  "Status": "Accepted",
  "Date": "2026-12-31",
  "Reason": "ZoneEditorBase owns its editable zones as a direct member.",
  "Revision": "f1b481e1ea35213ea0ef98d8ba7a4020711018c2",
  "Tool": "clazy",
  "Check": "-Wclazy-ctor-missing-parent-argument",
  "Log": "14-clazy.log",
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/core/zones/EditableZoneSet.h:17": "EditableZoneSet should take QObject parent argument in CTOR"
  },
  "Watch": ["src/core/gui/ZoneEditorBase.h"]
}
~~~

## Main application window

~~~json
{
  "Id": "qt-window-lifetime",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The main window is a top-level window with its own lifetime.",
  "Revision": "ec8137131a1d743c71f0ead77afea49ceaa10f10",
  "Tool": "clazy",
  "Check": "-Wclazy-ctor-missing-parent-argument",
  "Log": "14-clazy.log",
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/app/MainWindow.h:54": "MainWindow should take QWidget parent argument in CTOR"
  }
}
~~~

## Scoped test devices and event observers

~~~json
{
  "Id": "qt-local-test-objects",
  "Status": "Accepted",
  "Date": "2026-12-31",
  "Reason": "The tests keep these helpers in local scope for the duration of a callback, translation or event observation.",
  "Revision": "f8662f2c967f8a6a3452575abe53142a71b07364",
  "Tool": "clazy",
  "Check": "-Wclazy-ctor-missing-parent-argument",
  "Log": "14-clazy.log",
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/core/tests/CommandLineTestHelpers.h:178": "cli_test::CancelOnProgressDevice should take QObject parent argument in CTOR",
    "src/core/tests/TestExportOnly.cpp:223": "(anonymous namespace)::StreamCallbackDevice should take QObject parent argument in CTOR",
    "src/qt_tests/tst_ux_interactions_qt.cpp:277": "DebugTranslator should take QObject parent argument in CTOR",
    "src/qt_tests/tst_ux_interactions_qt.cpp:358": "PaintCounter should take QObject parent argument in CTOR"
  }
}
~~~

## Qt test fixtures

~~~json
{
  "Id": "qt-test-suites",
  "Status": "Accepted",
  "Date": "2026-12-31",
  "Reason": "The Qt test runner creates these test objects on the stack and runs each suite synchronously.",
  "Revision": "8c6df636ec6b85f1ecfb5331bba851179984597e",
  "Tool": "clazy",
  "Check": "-Wclazy-ctor-missing-parent-argument",
  "Log": "14-clazy.log",
  "Watch": ["src/qt_tests/main.cpp"],
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/qt_tests/tst_app_ui_qt.h:9": "TestAppUiQt should take QObject parent argument in CTOR",
    "src/qt_tests/tst_core_qt.h:9": "TestCoreQt should take QObject parent argument in CTOR",
    "src/qt_tests/tst_deskew_qt.h:9": "TestDeskewQt should take QObject parent argument in CTOR",
    "src/qt_tests/tst_end_to_end_qt.h:13": "TestEndToEndQt should take QObject parent argument in CTOR",
    "src/qt_tests/tst_fix_orientation_qt.h:9": "TestFixOrientationQt should take QObject parent argument in CTOR",
    "src/qt_tests/tst_main_window_batch_cli_qt.h:13": "TestMainWindowBatchCliQt should take QObject parent argument in CTOR",
    "src/qt_tests/tst_output_qt.h:9": "TestOutputQt should take QObject parent argument in CTOR",
    "src/qt_tests/tst_page_layout_qt.h:9": "TestPageLayoutQt should take QObject parent argument in CTOR",
    "src/qt_tests/tst_page_split_qt.h:9": "TestPageSplitQt should take QObject parent argument in CTOR",
    "src/qt_tests/tst_scanner_ui_qt.h:9": "TestScannerUiQt should take QObject parent argument in CTOR",
    "src/qt_tests/tst_select_content_qt.h:9": "TestSelectContentQt should take QObject parent argument in CTOR",
    "src/qt_tests/tst_ux_qt.h:9": "TestUxQt should take QObject parent argument in CTOR"
  }
}
~~~

## Process-wide error reporters

~~~json
{
  "Id": "qt-process-reporters",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "Function-local static instances must survive individual windows. A QObject parent could delete static storage.",
  "Revision": "ec8137131a1d743c71f0ead77afea49ceaa10f10",
  "Tool": "clazy",
  "Check": "-Wclazy-ctor-missing-parent-argument",
  "Log": "14-clazy.log",
  "Watch": [
    "src/core/base/ImageLoadErrors.cpp",
    "src/core/base/OutOfMemoryHandler.cpp"
  ],
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/core/base/ImageLoadErrors.h:73": "ImageLoadErrorReporter should take QObject parent argument in CTOR",
    "src/core/base/OutOfMemoryHandler.h:14": "OutOfMemoryHandler should take QObject parent argument in CTOR"
  }
}
~~~

## Shared project pages

~~~json
{
  "Id": "qt-shared-pages",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The project and processing tasks share the page collection through shared_ptr. A window cannot control its lifetime.",
  "Revision": "ec8137131a1d743c71f0ead77afea49ceaa10f10",
  "Tool": "clazy",
  "Check": "-Wclazy-ctor-missing-parent-argument",
  "Log": "14-clazy.log",
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/core/base/ProjectPages.h:35": "ProjectPages should take QObject parent argument in CTOR"
  }
}
~~~

## Objects transferred directly to their hosts

~~~json
{
  "Id": "qt-transferred-objects",
  "Status": "Accepted",
  "Date": "2026-12-31",
  "Reason": "The status bar adopts the permanent panel in MainWindow.",
  "Revision": "f1b481e1ea35213ea0ef98d8ba7a4020711018c2",
  "Tool": "clazy",
  "Check": "-Wclazy-ctor-missing-parent-argument",
  "Log": "14-clazy.log",
  "Watch": ["src/app/MainWindow.cpp"],
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/app/StatusBarPanel.h:23": "StatusBarPanel should take QWidget parent argument in CTOR"
  }
}
~~~

~~~json
{
  "Id": "qt-file-dialog-proxy",
  "Status": "Accepted",
  "Date": "2026-12-31",
  "Reason": "The insert dialog sets DontUseNativeDialog before installing the proxy. The Qt widget dialog adopts and destroys it, as verified by testInsertDialogHidesProjectImages. Native dialogs ignore setProxyModel.",
  "Revision": "8c6df636ec6b85f1ecfb5331bba851179984597e",
  "Tool": "clazy",
  "Check": "-Wclazy-ctor-missing-parent-argument",
  "Log": "14-clazy.log",
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/app/PageOperationsController.cpp:39": "(anonymous namespace)::InsertFileProxyModel should take QObject parent argument in CTOR"
  }
}
~~~

~~~json
{
  "Id": "qt-stage-error-widget",
  "Status": "Accepted",
  "Date": "2026-12-31",
  "Reason": "The stage passes the error widget to setImageWidget with TRANSFER_OWNERSHIP.",
  "Revision": "f1b481e1ea35213ea0ef98d8ba7a4020711018c2",
  "Tool": "clazy",
  "Check": "-Wclazy-ctor-missing-parent-argument",
  "Log": "14-clazy.log",
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/core/gui/stages/FilterUiSequence.cpp:22": "(anonymous namespace)::ErrWidget should take QWidget parent argument in CTOR"
  }
}
~~~

## Stage options panels

~~~json
{
  "Id": "qt-stage-panels",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "StageUi creates the panel on demand before the host layout adopts it. The guarded pointer permits recreation after host destruction and schedules cleanup when the stage ends.",
  "Revision": "ec8137131a1d743c71f0ead77afea49ceaa10f10",
  "Tool": "clazy",
  "Check": "-Wclazy-ctor-missing-parent-argument",
  "Log": "14-clazy.log",
  "Watch": [
    "src/core/gui/StageUi.h"
  ],
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/core/filters/deskew/ui/OptionsWidget.h:25": "deskew::OptionsWidget should take QWidget parent argument in CTOR",
    "src/core/filters/fix_orientation/ui/OptionsWidget.h:21": "fix_orientation::OptionsWidget should take QWidget parent argument in CTOR",
    "src/core/filters/output/ui/OptionsWidget.h:31": "output::OptionsWidget should take QWidget parent argument in CTOR",
    "src/core/filters/page_layout/ui/OptionsWidget.h:31": "page_layout::OptionsWidget should take QWidget parent argument in CTOR",
    "src/core/filters/page_split/ui/OptionsWidget.h:28": "page_split::OptionsWidget should take QWidget parent argument in CTOR",
    "src/core/filters/select_content/ui/OptionsWidget.h:29": "select_content::OptionsWidget should take QWidget parent argument in CTOR",
    "src/core/gui/FilterOptionsWidget.h:13": "FilterOptionsWidget should take QWidget parent argument in CTOR",
    "src/core/gui/PageOptionsWidget.h:13": "PageOptionsWidget should take QWidget parent argument in CTOR"
  }
}
~~~

## Image views and zone editors

~~~json
{
  "Id": "qt-view-hosts",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "Views can be constructed before their host is known. Current callers transfer the widget to the UI or a tab, or explicitly manage its lifetime in local scope.",
  "Revision": "ec8137131a1d743c71f0ead77afea49ceaa10f10",
  "Tool": "clazy",
  "Check": "-Wclazy-ctor-missing-parent-argument",
  "Log": "14-clazy.log",
  "Watch": [
    "src/core/gui/StageUi.h",
    "src/app/MainAreaViewHost.cpp"
  ],
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/core/filters/deskew/ui/ImageView.h:23": "deskew::ImageView should take QWidget parent argument in CTOR",
    "src/core/filters/fix_orientation/ui/ImageView.h:13": "fix_orientation::ImageView should take QWidget parent argument in CTOR",
    "src/core/filters/output/ui/DespeckleView.h:25": "output::DespeckleView should take QWidget parent argument in CTOR",
    "src/core/filters/output/ui/DewarpingView.h:27": "output::DewarpingView should take QWidget parent argument in CTOR",
    "src/core/filters/output/ui/FillZoneEditor.h:28": "output::FillZoneEditor should take QWidget parent argument in CTOR",
    "src/core/filters/output/ui/ImageView.h:13": "output::ImageView should take QWidget parent argument in CTOR",
    "src/core/filters/output/ui/PictureZoneEditor.h:34": "output::PictureZoneEditor should take QWidget parent argument in CTOR",
    "src/core/filters/page_layout/ui/ImageView.h:33": "page_layout::ImageView should take QWidget parent argument in CTOR",
    "src/core/filters/page_split/ui/ImageView.h:26": "page_split::ImageView should take QWidget parent argument in CTOR",
    "src/core/filters/select_content/ui/ImageView.h:24": "select_content::ImageView should take QWidget parent argument in CTOR",
    "src/core/gui/BasicImageView.h:13": "BasicImageView should take QWidget parent argument in CTOR",
    "src/core/gui/ErrorWidget.h:16": "ErrorWidget should take QWidget parent argument in CTOR",
    "src/core/gui/ImageViewBase.h:53": "ImageViewBase should take QWidget parent argument in CTOR",
    "src/core/gui/ZoneEditorBase.h:14": "ZoneEditorBase should take QWidget parent argument in CTOR"
  }
}
~~~

## Zone interaction lifetime

~~~json
{
  "Id": "qt-zone-menu-handler",
  "Status": "Accepted",
  "Date": "2026-12-31",
  "Reason": "The interaction chain manages the handler until it unlinks and schedules its own deletion. Its popup belongs to the view and a guarded pointer tracks earlier popup destruction.",
  "Revision": "f1b481e1ea35213ea0ef98d8ba7a4020711018c2",
  "Tool": "clazy",
  "Check": "-Wclazy-ctor-missing-parent-argument",
  "Log": "14-clazy.log",
  "Watch": ["src/core/gui/zone_editing/ZoneContextMenuInteraction.cpp"],
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/core/gui/zone_editing/ZoneContextMenuInteraction.h:24": "ZoneContextMenuInteraction should take QObject parent argument in CTOR"
  }
}
~~~

## Exception values

~~~json
{
  "Id": "copy-exceptions",
  "Status": "Accepted",
  "Date": "2026-12-31",
  "Reason": "These exceptions are thrown by value. Copies preserve the exception payload and callers catch the concrete type or a base by reference.",
  "Revision": "f8662f2c967f8a6a3452575abe53142a71b07364",
  "Tool": "clazy",
  "Check": "-Wclazy-copyable-polymorphic",
  "Log": "14-clazy.log",
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/core/BackgroundTask.h:19": "Polymorphic class BackgroundTask::CancelledException is copyable. Potential slicing.",
    "src/core/base/ImageSizeLimit.h:67": "Polymorphic class OutputTooLargeError is copyable. Potential slicing.",
    "src/core/tests/TestStageSequence.cpp:283": "Polymorphic class ProgressAbort is copyable. Potential slicing.",
    "src/dewarping/DistortionModelBuilder.cpp:69": "Polymorphic class dewarping::DistortionModelBuilder::BadCurve is copyable. Potential slicing.",
    "src/foundation/TaskStatus.h:29": "Polymorphic class CancelToken::Cancelled is copyable. Potential slicing."
  }
}
~~~

## Property clones

~~~json
{
  "Id": "copy-property-clones",
  "Status": "Accepted",
  "Date": "2026-12-31",
  "Reason": "Property has no data members. Concrete clone methods copy the complete derived object through make_shared.",
  "Revision": "f1b481e1ea35213ea0ef98d8ba7a4020711018c2",
  "Tool": "clazy",
  "Check": "-Wclazy-copyable-polymorphic",
  "Log": "14-clazy.log",
  "Watch": ["src/core/filters/output/FillColorProperty.cpp", "src/core/filters/output/PictureLayerProperty.cpp", "src/core/filters/output/ZoneCategoryProperty.cpp"],
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/core/filters/output/FillColorProperty.h:19": "Polymorphic class output::FillColorProperty is copyable. Potential slicing.",
    "src/core/filters/output/PictureLayerProperty.h:17": "Polymorphic class output::PictureLayerProperty is copyable. Potential slicing.",
    "src/core/filters/output/ZoneCategoryProperty.h:17": "Polymorphic class output::ZoneCategoryProperty is copyable. Potential slicing.",
    "src/foundation/Property.h:13": "Polymorphic class Property is copyable. Potential slicing."
  }
}
~~~

~~~json
{
  "Id": "copy-test-property-clones",
  "Status": "Accepted",
  "Date": "2026-12-31",
  "Reason": "The test properties clone the complete derived object through make_shared. Their Property base has no data members.",
  "Revision": "f8662f2c967f8a6a3452575abe53142a71b07364",
  "Tool": "clazy",
  "Check": "-Wclazy-copyable-polymorphic",
  "Log": "14-clazy.log",
  "Watch": ["src/foundation/Property.h"],
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/foundation/tests/TestFoundationContainers.cpp:158": "Polymorphic class PropAlpha is copyable. Potential slicing.",
    "src/foundation/tests/TestFoundationContainers.cpp:177": "Polymorphic class PropBeta is copyable. Potential slicing."
  }
}
~~~

## Property registries

~~~json
{
  "Id": "copy-property-factories",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The factory explicitly permits memberwise copying of its registry. The specialized constructors populate that registry without adding derived state.",
  "Revision": "ec8137131a1d743c71f0ead77afea49ceaa10f10",
  "Tool": "clazy",
  "Check": "-Wclazy-copyable-polymorphic",
  "Log": "14-clazy.log",
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/core/filters/output/FillZonePropFactory.h:10": "Polymorphic class output::FillZonePropFactory is copyable. Potential slicing.",
    "src/core/filters/output/PictureZonePropFactory.h:10": "Polymorphic class output::PictureZonePropFactory is copyable. Potential slicing.",
    "src/foundation/PropertyFactory.h:16": "Polymorphic class PropertyFactory is copyable. Potential slicing."
  }
}
~~~

## Zone and property collections

~~~json
{
  "Id": "copy-zone-values",
  "Status": "Accepted",
  "Date": "2026-12-31",
  "Reason": "These collections are values. PropertySet clones its properties and ZoneSet copies its zone sequence. Neither has a derived implementation in this tree.",
  "Revision": "f1b481e1ea35213ea0ef98d8ba7a4020711018c2",
  "Tool": "clazy",
  "Check": "-Wclazy-copyable-polymorphic",
  "Log": "14-clazy.log",
  "Watch": ["src/foundation/PropertySet.cpp"],
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/core/zones/ZoneSet.h:16": "Polymorphic class ZoneSet is copyable. Potential slicing.",
    "src/foundation/PropertySet.h:21": "Polymorphic class PropertySet is copyable. Potential slicing."
  }
}
~~~

## Spline values

~~~json
{
  "Id": "copy-spline-values",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "FittableSpline is a stateless abstract interface. XSpline values retain their own control points when copied for fitting and editing.",
  "Revision": "ec8137131a1d743c71f0ead77afea49ceaa10f10",
  "Tool": "clazy",
  "Check": "-Wclazy-copyable-polymorphic",
  "Log": "14-clazy.log",
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/math/spfit/FittableSpline.h:18": "Polymorphic class spfit::FittableSpline is copyable. Potential slicing.",
    "src/math/XSpline.h:23": "Polymorphic class XSpline is copyable. Potential slicing."
  }
}
~~~

## SVG icon engine clones

~~~json
{
  "Id": "copy-icon-engine",
  "Status": "Accepted",
  "Date": "2026-12-31",
  "Reason": "The Qt icon engine clone implementation constructs a copy of the complete concrete engine.",
  "Revision": "f1b481e1ea35213ea0ef98d8ba7a4020711018c2",
  "Tool": "clazy",
  "Check": "-Wclazy-copyable-polymorphic",
  "Log": "14-clazy.log",
  "Requires": ["# Compiler: clazy version: 1.17"],
  "Sites": {
    "src/core/gui/StyledIconPack.cpp:52": "Polymorphic class (anonymous namespace)::SvgStyledIconEngine is copyable. Potential slicing."
  }
}
~~~

## Implicit moves of export statistics

~~~json
{
  "Id": "export-summary-moves",
  "Status": "False positive",
  "Date": "2026-12-30",
  "Reason": "The MSVC map implementation can allocate a sentinel on move. The implicit move constructors of QualitySummary and ExportStatus allow exceptions to propagate, as verified with MSVC and clang-cl. Neither promises a nonthrowing move.",
  "Revision": "78bfd9ee0b3ce5a5977e291ac40d40314713d613",
  "Tool": "clang-tidy",
  "Check": "bugprone-exception-escape",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/core/ExportQuality.h"
  ],
  "Sites": {
    "src/core/ExportQuality.h:51": "an exception may be thrown in function 'QualitySummary' which should not throw exceptions",
    "src/core/ExportStatus.h:26": "an exception may be thrown in function 'ExportStatus' which should not throw exceptions"
  }
}
~~~

## Implicit moves of report lookups

~~~json
{
  "Id": "report-lookup-move",
  "Status": "False positive",
  "Date": "2026-12-30",
  "Reason": "The implicit move constructor inherits the potentially throwing move of the MSVC maps. The allocation path can propagate and does not cross a noexcept boundary.",
  "Revision": "78bfd9ee0b3ce5a5977e291ac40d40314713d613",
  "Tool": "clang-tidy",
  "Check": "bugprone-exception-escape",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/RunReportWriter.cpp:165": "an exception may be thrown in function 'ReportLookups' which should not throw exceptions"
  }
}
~~~

## Implicit moves of output cache keys

~~~json
{
  "Id": "output-cache-moves",
  "Status": "False positive",
  "Date": "2027-01-01",
  "Reason": "ZoneSet copies its list when moved. That operation can allocate, so the implicit moves of Key and its containing Entry are potentially throwing. Neither move has a noexcept contract.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "bugprone-exception-escape",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/core/zones/ZoneSet.h"
  ],
  "Sites": {
    "src/core/filters/output/OutputImageCache.h:84": "an exception may be thrown in function 'Key' which should not throw exceptions",
    "src/core/filters/output/OutputImageCache.h:225": "an exception may be thrown in function 'Entry' which should not throw exceptions"
  }
}
~~~

## Exceptions in the binarization viewer test

~~~json
{
  "Id": "viewer-test-exceptions",
  "Status": "False positive",
  "Date": "2026-12-30",
  "Reason": "The reported allocation occurs in the test called inside the try block. The std::exception handler catches bad_array_new_length and the final catch handles all remaining exceptions from the test.",
  "Revision": "78bfd9ee0b3ce5a5977e291ac40d40314713d613",
  "Tool": "clang-tidy",
  "Check": "bugprone-exception-escape",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/tools/binarization_compare/TestViewer.cpp:77": "an exception may be thrown in function 'main' which should not throw exceptions"
  }
}
~~~

## Interaction handler removal

~~~json
{
  "Id": "interaction-unlink",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The wrapper deliberately hides the intrusive hook operation. It notifies active traversal cursors and clears the parent before calling Hook::unlink. Calling the base method directly would skip those steps.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "bugprone-derived-method-shadowing-base-method",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/core/gui/interaction/InteractionHandler.cpp",
    "src/foundation/IntrusiveList.h"
  ],
  "Sites": {
    "src/core/gui/interaction/InteractionHandler.h:30": "'InteractionHandler::unlink' shadows method with the same name in class 'IntrusiveListHook'"
  }
}
~~~

## Rejected curves during distortion estimation

~~~json
{
  "Id": "rejected-curve",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "BadCurve rejects one unusable polyline. The loop retains the other curves and checks for an empty result before fitting a model.",
  "Revision": "78bfd9ee0b3ce5a5977e291ac40d40314713d613",
  "Tool": "clang-tidy",
  "Check": "bugprone-empty-catch",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/dewarping/DistortionModelBuilder.cpp:132": "empty catch statements hide issues; to handle exceptions appropriately, consider re-throwing, handling, or avoiding catch altogether"
  }
}
~~~

## Rejected distortion model candidates

~~~json
{
  "Id": "rejected-model",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "A degenerate candidate can make the dewarper equations unsolvable. The previous best model remains intact because the score and both curves are committed only after evaluation.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "bugprone-empty-catch",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/dewarping/CylindricalSurfaceDewarper.h"
  ],
  "Sites": {
    "src/dewarping/DistortionModelBuilder.cpp:449": "empty catch statements hide issues; to handle exceptions appropriately, consider re-throwing, handling, or avoiding catch altogether"
  }
}
~~~

## Unusable models in the dewarping comparison

~~~json
{
  "Id": "comparison-model-failure",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "An unsolvable model counts as a page without a usable result. The measurement retains its baseline and sets hasModel only after computing the corrected errors.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "bugprone-empty-catch",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/dewarping/CylindricalSurfaceDewarper.h"
  ],
  "Sites": {
    "src/tools/dewarp_compare/main.cpp:440": "empty catch statements hide issues; to handle exceptions appropriately, consider re-throwing, handling, or avoiding catch altogether"
  }
}
~~~

## Speck search candidates

~~~json
{
  "Id": "speck-reach-candidates",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "CandidateSet::collect is the only construction site. It supplies the component label, clipped bounds, radius and squared reach together for every entry.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "cppcheck",
  "Check": "uninitMemberVarNoCtor",
  "Log": "03-cppcheck.log",
  "Requires": [
    "# Cppcheck 2.23.0"
  ],
  "Sites": {
    "src/core/base/Despeckle.cpp:1380": "Member variable 'ReachCandidate::label' has no initializer.",
    "src/core/base/Despeckle.cpp:1382": "Member variable 'ReachCandidate::radius' has no initializer.",
    "src/core/base/Despeckle.cpp:1383": "Member variable 'ReachCandidate::reachSq' has no initializer."
  }
}
~~~

## Thumbnail load queue

~~~json
{
  "Id": "thumbnail-queue-iterators",
  "Status": "False positive",
  "Date": "2026-12-30",
  "Reason": "Both list iterators are default constructed. Under the lock the cache assigns each iterator when inserting the item into its load and removal queues, before any splice or erase.",
  "Revision": "ae8f1c16f08a5228e50fc8235976847cc1e8445c",
  "Tool": "cppcheck",
  "Check": "uninitMemberVar",
  "Log": "03-cppcheck.log",
  "Requires": [
    "# Cppcheck 2.23.0"
  ],
  "Sites": {
    "src/core/base/ThumbnailPixmapCache.cpp:873": [
      "Member variable 'Item::loadIter' is not initialized in the constructor.",
      "Member variable 'Item::removeIter' is not initialized in the constructor."
    ]
  }
}
~~~

## Page layout index iterators

~~~json
{
  "Id": "layout-index-iterators",
  "Status": "False positive",
  "Date": "2026-12-30",
  "Reason": "Both multiset iterators are default constructed. Both paths that append a node store the results of byWidth.insert and byHeight.insert before indexed updates or removal can use them.",
  "Revision": "ae8f1c16f08a5228e50fc8235976847cc1e8445c",
  "Tool": "cppcheck",
  "Check": "uninitMemberVar",
  "Log": "03-cppcheck.log",
  "Requires": [
    "# Cppcheck 2.23.0"
  ],
  "Sites": {
    "src/core/filters/page_layout/Settings.cpp:84": [
      "Member variable 'Node::widthIt' is not initialized in the constructor.",
      "Member variable 'Node::heightIt' is not initialized in the constructor."
    ]
  }
}
~~~

## Editable zone iterators

~~~json
{
  "Id": "editable-zone-iterator",
  "Status": "False positive",
  "Date": "2027-01-01",
  "Reason": "The default zone holds a default-constructed list iterator for the singular iterator state. The begin and end functions construct their wrappers with actual list iterators. Only dereferenceable positions expose zone data.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "cppcheck",
  "Check": "uninitMemberVar",
  "Log": "03-cppcheck.log",
  "Requires": [
    "# Cppcheck 2.23.0"
  ],
  "Watch": [
    "src/core/zones/EditableZoneSet.cpp"
  ],
  "Sites": {
    "src/core/zones/EditableZoneSet.h:31": "Member variable 'Zone::m_iter' is not initialized in the constructor."
  }
}
~~~

## Interaction handler removal in Cppcheck

~~~json
{
  "Id": "interaction-unlink-cppcheck",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The derived unlink notifies traversal cursors and clears the parent before removing the hook. The base operation alone would bypass both steps.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "cppcheck",
  "Check": "duplInheritedMember",
  "Log": "03-cppcheck.log",
  "Requires": [
    "# Cppcheck 2.23.0"
  ],
  "Watch": [
    "src/foundation/IntrusiveList.h",
    "src/core/gui/interaction/InteractionHandler.cpp",
    "src/core/gui/interaction/InteractionHandler.h"
  ],
  "Sites": {
    "src/core/gui/interaction/InteractionHandler.cpp:124": "The class 'InteractionHandler' defines member function with name 'unlink' also defined in its parent class 'IntrusiveListHook'.",
    "src/core/gui/interaction/InteractionHandler.h:30": "The class 'InteractionHandler' defines member function with name 'unlink' also defined in its parent class 'IntrusiveListHook'."
  }
}
~~~

## Additional compiler and analyzer diagnostics

~~~json
{
  "Id": "raise-background-table-storage",
  "Status": "False positive",
  "Date": "2027-01-01",
  "Reason": "MSVC attributes the frame to the constant-evaluated initializer lambda. Both /O2 and /Od x64 objects store the 65536-byte table in .rdata and emit no initializer lambda. The optimized lookup reads the table directly without adjusting the stack pointer.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "MSVC",
  "Check": "C6262",
  "Log": "01-msvc-analyze.log",
  "Requires": [
    "# Compiler: Microsoft (R) C/C++ Optimizing Compiler Version 19.52.37032 for x64"
  ],
  "Sites": {
    "src/core/filters/output/OutputImageOps.cpp:27": "Die Funktion verwendet „65560“ Bytes Stapel.  Erwägen Sie, einige Daten in einen Heap zu verschieben."
  }
}
~~~

~~~json
{
  "Id": "despeckle-direction-constants",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The two offsets have opposite signs fixed by the vertical direction template argument. Each instantiation selects the matching SIMD distance update at compile time.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "MSVC",
  "Check": "C6326",
  "Log": "01-msvc-analyze.log",
  "Requires": [
    "# Compiler: Microsoft (R) C/C++ Optimizing Compiler Version 19.52.37032 for x64"
  ],
  "Sites": {
    "src/core/base/Despeckle.cpp:651": "Potenzieller Vergleich einer Konstanten mit einer anderen Konstanten.",
    "src/core/base/Despeckle.cpp:653": "Potenzieller Vergleich einer Konstanten mit einer anderen Konstanten."
  }
}
~~~

~~~json
{
  "Id": "export-exception-message",
  "Status": "False positive",
  "Date": "2027-01-01",
  "Reason": "A null exception has its own return. Otherwise std::rethrow_exception cannot return and every handler, including the catch-all, returns a message.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "cppcheck",
  "Check": "missingReturn",
  "Log": "03-cppcheck.log",
  "Requires": [
    "# Cppcheck 2.23.0"
  ],
  "Sites": {
    "src/core/ExportJob.cpp:36": "Found an exit path from function with non-void return type that has missing return statement"
  }
}
~~~

~~~json
{
  "Id": "export-worker-stop-token",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "Each jthread supplies its own stop token once when starting the worker. Passing the handle by value gives the worker its own lifetime and claimNextPage borrows it inside the loop.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "performance-unnecessary-value-param",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/ExportJob.cpp:126": "the parameter 'stopToken' of type 'std::stop_token' is copied for each invocation but only used as a const reference; consider making it a const reference"
  }
}
~~~

~~~json
{
  "Id": "output-cache-rollback",
  "Status": "False positive",
  "Date": "2027-01-01",
  "Reason": "The only RollbackGuard instance uses guard{&lru} before index insertion. The pointer always refers to the list whose front entry must be removed on failure.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "cppcheck",
  "Check": "uninitMemberVarNoCtor",
  "Log": "03-cppcheck.log",
  "Requires": [
    "# Cppcheck 2.23.0"
  ],
  "Sites": {
    "src/core/filters/output/OutputImageCache.h:42": "Member variable 'RollbackGuard::lru' has no initializer."
  }
}
~~~

~~~json
{
  "Id": "raise-background-divisor",
  "Status": "False positive",
  "Date": "2027-01-01",
  "Reason": "The division branch requires dstVal > srcVal. Both are unsigned, so a zero destination always selects the white result instead.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "cppcheck",
  "Check": "zerodiv",
  "Log": "03-cppcheck.log",
  "Requires": [
    "# Cppcheck 2.23.0"
  ],
  "Sites": {
    "src/core/filters/output/OutputImageOps.cpp:33": "Division by zero."
  }
}
~~~

~~~json
{
  "Id": "load-file-allocation-rethrow",
  "Status": "False positive",
  "Date": "2027-01-01",
  "Reason": "All paths return from the try block or a handler except the allocation failure path, which captures the active exception and ends in std::rethrow_exception.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "cppcheck",
  "Check": "missingReturn",
  "Log": "03-cppcheck.log",
  "Requires": [
    "# Cppcheck 2.23.0"
  ],
  "Sites": {
    "src/core/LoadFileTask.cpp:92": "Found an exit path from function with non-void return type that has missing return statement"
  }
}
~~~

~~~json
{
  "Id": "edge-div-simd-store",
  "Status": "False positive",
  "Date": "2027-01-01",
  "Reason": "The low 64-bit store writes both 32-bit elements of out before either lane is read. The analyzer misses the write through the intrinsic.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "clang-analyzer-core.uninitialized.Assign",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/imageproc/Binarize.cpp:447": "Assigned value is uninitialized"
  }
}
~~~

~~~json
{
  "Id": "transform-footprint-divisor",
  "Status": "False positive",
  "Date": "2027-01-01",
  "Reason": "The same canUseInterior2x2 condition selects both the product and the division. In that branch each dimension is between 1 and 32, so the divisor is between 1 and 1024.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "cppcheck",
  "Check": "zerodivcond",
  "Log": "03-cppcheck.log",
  "Requires": [
    "# Cppcheck 2.23.0"
  ],
  "Sites": {
    "src/imageproc/Transform.cpp:182": "Division by zero."
  }
}
~~~

## Cognitive complexity

Each decision covers one function or lambda and its measured score. An edit
to the source file, a changed score or a change to a listed dependency
reopens the finding. Other functions in the same file remain independent.

### Application, command line and core

~~~json
{
  "Id": "profile-readonly-toggle",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The read-only toggle installs and removes the same event filters and restores the focus policies of surviving controls before clearing its map.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/app/DefaultParamsProfileController.cpp:370": "function 'setProfileReadOnly' has cognitive complexity of 26 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "cli-export-modes-test",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The CLI test checks each command at the point of failure and compares project bytes around status and export operations.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/cli/cli_export_modes_test.cpp:66": "function 'main' has cognitive complexity of 28 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "staged-file-commit",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The two publication modes have distinct overwrite guarantees. Their handle release, permission handling and temporary-file cleanup belong with the corresponding commit path.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/AtomicFilePublish.cpp:225": "function 'commit' has cognitive complexity of 26 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "despeckle-seed-map-build",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The forward and reverse distance sweeps share the same tie rules. The image side limit bounds the signed 16-bit offsets.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/core/base/ImageSizeLimit.h"
  ],
  "Sites": {
    "src/core/base/Despeckle.cpp:173": "function 'build' has cognitive complexity of 61 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "relinkable-path-normalize",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "Normalization tracks empty components to distinguish absolute paths, drive roots and UNC share boundaries while resolving parent components.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/base/RelinkablePath.cpp:10": "function 'normalize' has cognitive complexity of 30 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "tiff-read-guards",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "These consecutive checks protect the TIFF directory conversion, image and tile dimensions, allocation sizes and codec selection before decoding.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/core/base/ImageSizeLimit.h"
  ],
  "Sites": {
    "src/core/base/TiffReader.cpp:781": "function 'readImage' has cognitive complexity of 26 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "cli-structure-option-checks",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The guards express which structure options require a project and which combinations of insertion and anchor options are valid.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/CliOptionValidation.cpp:181": "function 'validateStructureOptions' has cognitive complexity of 27 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "cli-load-existing-project",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The project loader must apply requested DPI edits and fixes before checking plausibility and loading the processing session.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/CliProjectSession.cpp:178": "function 'loadExistingProject' has cognitive complexity of 27 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "cli-run-orchestration",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The CLI entry point orders validation, locking, project edits and processing. The individual operations are already separate functions.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/CommandLineRun.cpp:396": "function 'run' has cognitive complexity of 34 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "oblique-edge-fit",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The edge fit prunes pairs in x order and keeps the selected members sorted for the subsequent binary search.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/filters/deskew/ObliqueFinder.cpp:183": "function 'fitEdge' has cognitive complexity of 39 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "output-files-write",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The writer sequences split layers, main output, cleanup and masks. Reloading lossy output keeps the preview consistent with the saved file.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/filters/output/OutputFiles.cpp:73": "function 'write' has cognitive complexity of 29 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "output-no-dewarping-pipeline",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The output stages release temporary images as they finish. Despeckling depends on the final binary output.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/filters/output/OutputGeneratorNoDewarping.cpp:24": "function 'processWithoutDewarping' has cognitive complexity of 26 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "render-params-mask",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The flags depend on earlier choices of color mode, layer splitting and binarization. The constructor makes their evaluation order visible.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/filters/output/RenderParams.cpp:9": "function 'RenderParams' has cognitive complexity of 39 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "layout-controls-bind",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The axis bindings link margin controls at page and batch scope. Untouched values must retain their original precision.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/filters/page_layout/ui/LayoutControls.cpp:156": "function 'bind' has cognitive complexity of 26 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "page-layout-type-guard",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The cutter checks share the page outline and downgrade unusable pairs to a single uncut page.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/filters/page_split/PageLayoutAdapter.cpp:92": "function 'correctPageLayoutType' has cognitive complexity of 27 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "two-page-span-gap-search",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The search starts at the most balanced gap and scans both directions using the same acceptance ratio and empty-page fallback.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/filters/page_split/PageLayoutEstimator.cpp:622": "function 'processContentSpansTwoPages' has cognitive complexity of 28 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "vert-line-finder-pipeline",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The line detector passes the same scaled geometry through morphology, Hough detection and grouping. Its caller limits the result to eight lines.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/core/filters/page_split/PageLayoutEstimator.cpp"
  ],
  "Sites": {
    "src/core/filters/page_split/VertLineFinder.cpp:25": "function 'findLines' has cognitive complexity of 36 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "page-finder-candidates",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "Five candidate binarizations share the size checks and cancellation points in the page-box search.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/filters/select_content/PageFinder.cpp:32": "function 'findPageBox' has cognitive complexity of 27 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "jbig2-bitimage-upstream",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "Keeping the context shifts and row updates together makes this template-0 encoder comparable to upstream jbig2enc and protects bitstream compatibility.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/jbig2enc/jbig2arith.cpp:276": "function 'jbig2enc_bitimage' has cognitive complexity of 51 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "project-edit-selector-parse",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The same selector grammar checks allowed keys and nonempty arrays for both page and image selectors, with type-specific branches selected at compile time.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/ProjectEditSelectors.cpp:132": "function 'parseSelectorImpl' has cognitive complexity of 27 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "smart-filename-ordering",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The comparator needs one consistent tie order for digit runs, leading zeros and raw filenames, including embedded nulls.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/SmartFilenameOrdering.cpp:9": "function 'operator()' has cognitive complexity of 40 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "stage-sequence-process-all",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The fused and separate passes share readiness and failure checks. Keeping pass selection and the callback after margins together shows when output may start.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/StageSequence.cpp:1182": "function 'processAll' has cognitive complexity of 47 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "tessdata-target-dir-guard",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "Path containment requires both lexical and filesystem checks across parent directories. The caller repeats the check after creating a missing directory.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/TessdataDownloader.cpp:282": "function 'isTargetWithinDir' has cognitive complexity of 30 (threshold 25)"
  }
}
~~~

### Image processing, dewarping and geometry

~~~json
{
  "Id": "text-line-pipeline",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The tracing stages consume successive intermediate images and optionally capture debug views before those buffers are released.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/dewarping/TextLineTracer.cpp:958": "function 'extractTextLines' has cognitive complexity of 27 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "edge-endpoint-search",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The endpoint scan keeps at most two paths and compares each candidate with its nearest retained endpoint using the same distance threshold.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/dewarping/TopBottomEdgeTracer.cpp:500": "function 'locateBestPathEndpoints' has cognitive complexity of 28 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "snake-dp-optimizer",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The optimizer tracks predecessor indices across displacements. Both evaluators admit the zero displacement, so each node has a candidate even when all moves fail.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/dewarping/TopBottomEdgeTracer.cpp:691": "function 'optimizeSnake' has cognitive complexity of 36 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "kmeans-palette-phases",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "Palette seeding and refinement share the sorted colors and fixed black entry. Their order determines the initial centers and final RGB averages.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/imageproc/ColorKMeans.cpp:63": "function 'findPalette' has cognitive complexity of 45 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "text-color-reduction-pipeline",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "Text pixels, connected components, segments and output colors share lookup tables across the passes.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/imageproc/ConnectivityMap.h"
  ],
  "Sites": {
    "src/imageproc/ColorKMeans.cpp:194": "function 'reduceTextColors' has cognitive complexity of 34 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "conncomp-scanline-fill",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The scanline stack tracks adjacent runs and uses connectivity-specific padding at each boundary. The inner loops maintain one shared fill state.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/imageproc/ConnCompEraser.h"
  ],
  "Sites": {
    "src/imageproc/ConnCompEraser.cpp:174": "function 'eraseConnCompImpl' has cognitive complexity of 34 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "binary-run-iterator",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "A run may span several MSB-first words. The iterator carries its start across word boundaries and masks the partial final word.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/imageproc/ConnectivityMap.cpp:99": "function 'forEachBinaryRun' has cognitive complexity of 32 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "overlay-hot-loop",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "Masked palette insertion depends on left-to-right traversal. The full-word and partial-word paths must visit selected pixels in that order.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/imageproc/ImageCombination.cpp:148": "function 'overlay' has cognitive complexity of 39 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "combine-color-dispatch",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The format branches select different pixel types and palette rules for RGB, indexed and grayscale images.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/imageproc/ImageCombination.cpp:208": "function 'combineColor' has cognitive complexity of 32 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "van-herk-spread-gray",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The axis-specific extrema scans reuse a scratch buffer within each parallel slice and share the same window boundaries.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/imageproc/ParallelFor.h"
  ],
  "Sites": {
    "src/imageproc/Morphology.cpp:379": "function 'spreadGray' has cognitive complexity of 27 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "polynomial-render-loop",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The renderer prepares horizontal and vertical basis values once and dispatches row slices to the appropriate rendering kernel. The branches share the same basis storage.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/imageproc/ParallelFor.h"
  ],
  "Sites": {
    "src/imageproc/PolynomialSurface.cpp:240": "function 'render' has cognitive complexity of 27 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "polynomial-lsq-assembly",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The normal equations accumulate products of shared basis values in pixel order, with masking selected at compile time.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/imageproc/PolynomialSurface.cpp:345": "function 'prepareDataForLeastSquares' has cognitive complexity of 31 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "scale-generic-gray",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The area averaging path computes horizontal spans once and shares them across row slices. The specialized scaling cases bypass this setup.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/imageproc/ParallelFor.h"
  ],
  "Sites": {
    "src/imageproc/Scale.cpp:241": "function 'scaleGrayToGray' has cognitive complexity of 63 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "seedfill-binary-iteration",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The forward and reverse scans share word carry and edge masks. Eight-way connectivity also needs the first row clipped before propagation.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/imageproc/SeedFill.cpp:25": "function 'seedFillIteration' has cognitive complexity of 31 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "seedfill-generic-backward",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The backward scan handles the bottom row, single-column case and both edges separately so the interior can propagate without edge checks.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/imageproc/SeedFillGeneric.h:227": "function 'seedFillBackwardAndSpread' has cognitive complexity of 68 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "shear-block-runs",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The loop coalesces adjacent lines with equal integer shifts. Validation and final run handling use the same axis-dependent limits.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/imageproc/Shear.cpp:24": "function 'shearFromToImpl' has cognitive complexity of 26 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "transform-generic-loop",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The affine setup computes inverse coefficients and footprint dimensions once. The two-by-two fast path and general sampler use the same bounds for all row slices.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/imageproc/AreaSampler.h",
    "src/imageproc/ColorMixer.h",
    "src/imageproc/ParallelFor.h"
  ],
  "Sites": {
    "src/imageproc/Transform.cpp:127": "function 'transformGeneric' has cognitive complexity of 67 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "transform-generic-row-lambda",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "Each slice handles non-finite and outside coordinates before converting to integer bounds. The interior fast path and area sampler advance through the same disjoint output rows.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/imageproc/AreaSampler.h",
    "src/imageproc/ColorMixer.h",
    "src/imageproc/ParallelFor.h"
  ],
  "Sites": {
    "src/imageproc/Transform.cpp:190": "lambda has cognitive complexity of 48 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "wiener-filter-passes",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "Integral sums are completed before the in-place pass so every clipped window uses the original samples. Fractional output is truncated.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/imageproc/IntegralImage.h"
  ],
  "Sites": {
    "src/imageproc/WienerFilter.cpp:35": "function 'wienerFilterInPlace' has cognitive complexity of 36 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "xspline-closest-point",
  "Status": "Accepted",
  "Date": "2026-12-30",
  "Reason": "The coarse segment search and bounded refinement share finite-value checks and the choice of endpoint for the optional parameter.",
  "Revision": "6b9e71f91344e3e278f74de060f222096859369f",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/math/XSpline.cpp:622": "function 'pointClosestTo' has cognitive complexity of 29 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "binary-dewarp-area-sampler",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The uniform-word shortcut and popcount path use the same clipped footprint and must match grayscale sampling at threshold 128.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/imageproc/BitOps.h",
    "src/dewarping/RasterDewarper.h"
  ],
  "Sites": {
    "src/dewarping/RasterDewarper.cpp:128": "function 'sampleBinaryAreaIsBlack' has cognitive complexity of 32 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "binary-dewarp-word-tile",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The binary dewarper partitions the destination by whole words so two workers never modify the same packed pixels.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/dewarping/RasterDewarper.h",
    "src/imageproc/ParallelFor.h"
  ],
  "Sites": {
    "src/dewarping/RasterDewarper.cpp:258": "function 'dewarpBinaryImpl' has cognitive complexity of 26 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "sedm-column-tile-sweep",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "Forward and reverse distance sweeps process the same 64-column tiles with contiguous row access and per-slice scratch storage.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/imageproc/SEDM.h",
    "src/imageproc/ParallelFor.h"
  ],
  "Sites": {
    "src/imageproc/SEDM.cpp:155": "function 'processColumns' has cognitive complexity of 29 (threshold 25)"
  }
}
~~~

### Additional processing and application functions

~~~json
{
  "Id": "profile-save-validation",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The save handler checks reserved names and file validity before asking about replacement. Early returns keep each failure next to its message and prevent a write after cancellation.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/app/DefaultParamsProfileController.cpp:231": "function 'profileSavePressed' has cognitive complexity of 30 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "despeckle-binary-runs",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The scanner carries a run across word boundaries while walking bits most significant first. Keeping the edge cases together makes the start and end coordinates traceable.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/base/Despeckle.cpp:149": "function 'forEachBinaryRun' has cognitive complexity of 32 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "despeckle-reachable-candidates",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The small-set and grid searches share the same candidate test and region accumulation. Local helpers keep the conservative bounds consistent across both paths.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/base/Despeckle.cpp:1528": "function 'collectReachableCandidates' has cognitive complexity of 35 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "cli-structural-mutations",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "Removal and insertion depend on the current page order. Anchor resolution, loading and DPI validation already have separate helpers, leaving the order of changes visible here.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/CliProjectMutations.cpp:154": "function 'applyStructuralMutations' has cognitive complexity of 32 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "cli-relink-project",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "Validation, project locking, prefix replacement and saving form one command. Early exits show which failures prevent a write and which result reaches the JSON response.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/CliSubcommands.cpp:378": "function 'relinkProject' has cognitive complexity of 32 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "export-status-counts",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The same traversal counts page states and records quality blockers. Keeping both decisions next to the page status makes the totals and blocker list easy to compare.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/ExportStatus.cpp:122": "function 'evaluate' has cognitive complexity of 31 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "output-dewarping-order",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The order of normalization, picture masking, model construction, fallback and postprocessing determines which image each step receives. Keeping that sequence visible helps verify the fallback path.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/filters/output/OutputGeneratorDewarping.cpp:48": "function 'processWithDewarping' has cognitive complexity of 43 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "output-task-cache-flow",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "Memory and disk cache hits bypass different parts of rendering and writing. The shared result assembly makes it clear when metadata and preview images become available.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/filters/output/Task.cpp:40": "function 'process' has cognitive complexity of 47 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "single-page-offcuts",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The left and right offcut searches use symmetric early exits. Keeping them adjacent makes their stopping conditions easy to compare.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/filters/page_split/PageLayoutEstimator.cpp:556": "function 'processContentSpansSinglePage' has cognitive complexity of 26 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "content-selection-modes",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "Page bounds must be resolved before clipping the content rectangle. The automatic, disabled and manual branches show how each rectangle depends on the other.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/filters/select_content/Task.cpp:20": "function 'process' has cognitive complexity of 53 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "zone-vertex-release",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The release handler decides whether to merge or move the vertex and shares a restore path for invalid edits. Keeping validation beside restoration makes the rollback conditions clear.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/gui/zone_editing/ZoneVertexDragInteraction.cpp:53": "function 'onMouseReleaseEvent' has cognitive complexity of 30 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "ocr-text-begin",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The three output formats prepare distinct file or directory destinations. Parallel blocks make the setup and failure paths for each requested format visible.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/OcrTextOutputs.cpp:192": "function 'begin' has cognitive complexity of 35 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "ocr-text-commit",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The text and hOCR files and ALTO directory have distinct commit operations. Keeping the three branches together shows their order and the point where a failure stops publication.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/OcrTextOutputs.cpp:301": "function 'commit' has cognitive complexity of 28 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "jpeg2000-encode",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The gray, RGB32 and RGB888 branches unpack different source layouts into the same OpenJPEG component buffers. Keeping those branches with component setup makes the channel mapping explicit.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/PdfImageEncoder.cpp:749": "function 'encodeJpeg2000' has cognitive complexity of 47 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "pdf-page-objects",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The image encoding determines the PDF filter, color space and bit depth. Keeping those decisions beside each image stream makes the dictionary and payload easy to check together.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/PdfWriter.cpp:25": "function 'addPage' has cognitive complexity of 38 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "scanner-probe-signals",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The three process callbacks share generation and lifetime checks. Registering them together makes callback ordering and stale probe handling visible.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/scanner/ScannerDiscovery.cpp:88": "function 'registerProbe' has cognitive complexity of 27 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "fused-split-margins-events",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The event loop coordinates two completion events with the worker budget. Separate helpers start work, handle results and replay margins in page order.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/StageSequence.cpp:1027": "function 'processSplitAndMarginsPass' has cognitive complexity of 27 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "margins-replay-order",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "Each page must report skips, missing results, exceptions and failures in view order. The early exits preserve that order before progress advances.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/core/StageSequenceMarginsReplay.h:95": "function 'replayMarginsOutcomes' has cognitive complexity of 26 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "distortion-model-preview",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The debug overlay draws bounds and distinguishes active, inactive and reversed curve segments. Adjacent drawing branches make the visual conventions easy to compare.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/dewarping/DistortionModelBuilder.cpp:496": "function 'visualizeModel' has cognitive complexity of 30 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "text-line-bending",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "Binning offsets, fitting each bin with uncertainty weighting and smoothing the curve use the same ordered samples. The phases expose how sparse bins affect the final curve.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/dewarping/TextLineTracer.cpp:503": "function 'bendLikeTheTextLines' has cognitive complexity of 38 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "area-sampler-geometry",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "Single-pixel, two-by-two, interior and outside cases share the same footprint bounds. Keeping them beside clipping makes the transitions between sampling cases explicit.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/imageproc/AreaSampler.h:20": "function 'sampleArea' has cognitive complexity of 46 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "edge-div-row-dispatch",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The outer routine partitions rows and merges private histograms. The row body separates boundary handling from the vectorized interior so each pixel contributes once.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/imageproc/ParallelFor.h"
  ],
  "Sites": {
    "src/imageproc/Binarize.cpp:545": "function 'binarizeEdgeDiv' has cognitive complexity of 40 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "edge-div-row-lambda",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "Each row processes the left edge, interior and right edge in order. Separate spans keep boundary checks out of the SIMD loop and use the same local histogram.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/imageproc/ParallelFor.h"
  ],
  "Sites": {
    "src/imageproc/Binarize.cpp:578": "lambda has cognitive complexity of 28 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "gaussian-recursive-pass",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The recursive pass handles the first four boundary samples separately so the remaining recurrence can use the full history without testing each index.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/imageproc/GaussBlur.h:101": "function 'gaussBlurPass1D' has cognitive complexity of 36 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "gaussian-vertical-tiles",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The vertical pass groups columns into tiles and reuses a five-row ring buffer. Forward and reverse sweeps share the same tile geometry and boundary handling.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/imageproc/ParallelFor.h"
  ],
  "Sites": {
    "src/imageproc/GaussBlur.h:192": "function 'gaussBlurVerticalPassTiled' has cognitive complexity of 83 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "gaussian-vertical-tile-body",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "Each worker handles full and partial tiles with the same recurrence. Separate loops expose the fixed width for full tiles while limiting writes in the final tile.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/imageproc/ParallelFor.h"
  ],
  "Sites": {
    "src/imageproc/GaussBlur.h:207": "lambda has cognitive complexity of 63 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "savgol-gray-borders",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "Corners and edges need different windows. The central separable passes reuse a ring buffer, and explicit region boundaries show where the interior takes over.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/imageproc/SavGolFilter.cpp:185": "function 'savGolFilterGrayToGray' has cognitive complexity of 45 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "scale-integer-gray",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The area bound selects a 32-bit or 64-bit accumulator before processing rows. Both variants use the same integer downscale geometry.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/imageproc/ParallelFor.h"
  ],
  "Sites": {
    "src/imageproc/Scale.cpp:28": "function 'scaleDownIntGrayToGray' has cognitive complexity of 41 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "scale-integer-gray-body",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The row loop specializes accumulation for the selected area bound. The loops over source blocks show which pixels contribute to each output value.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/imageproc/ParallelFor.h"
  ],
  "Sites": {
    "src/imageproc/Scale.cpp:46": "lambda has cognitive complexity of 32 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "scale-gray-row-coverage",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The row sampler separates single pixels, horizontal and vertical spans and rectangles. Each case weights its own boundary pixels before normalization.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Watch": [
    "src/imageproc/ParallelFor.h"
  ],
  "Sites": {
    "src/imageproc/Scale.cpp:294": "lambda has cognitive complexity of 43 (threshold 25)"
  }
}
~~~

~~~json
{
  "Id": "skew-spatial-coherence",
  "Status": "Accepted",
  "Date": "2027-01-01",
  "Reason": "The metric compares adjacent strips of 8, 16 and 32 pixels using the same packed words. Keeping the accumulators together shows how each scale contributes.",
  "Revision": "3827f882dcdfeb0f911db9f20bb74393e7e264b8",
  "Tool": "clang-tidy",
  "Check": "readability-function-cognitive-complexity",
  "Log": "02-clang-tidy.log",
  "Requires": [
    "# LLVM version 22.1.3"
  ],
  "Sites": {
    "src/imageproc/SkewFinder.cpp:23": "function 'calcSpatialCoherence' has cognitive complexity of 35 (threshold 25)"
  }
}
~~~

## Diagnostics that still need manual review

The catalog only matches tracked files under `src/`. Check these Windows diagnostics
again after Qt or toolchain updates.

* MSVC C4702 in Qt `q20bit.h` follows a compile-time return for operands up to
  32 bits. The 64-bit scan below it is unreachable for those instantiations.
* EDG #2422 rejects the defaulted constexpr constructor in Qt `qrunnable.h`.
  MSVC and clang-cl build it. Check the EDG log for other errors because
  this diagnostic prevents a clean EDG run.
* clang-tidy flags the zero-initialized `MetaObjectFlag` emitted by Qt's
  meta-object compiler in `ScannerPreviewDialog.moc`. The generated call
  passes an empty set of flags.

* GCC `-Wnull-dereference` at ImageId.h:35 and PageId.h:37 includes hash
  paths that end inside Boost. The trace cannot identify every application
  caller, so the validity of all inputs remains open.
