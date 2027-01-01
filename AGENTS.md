# ScanTailor OCR

These instructions apply throughout the repository. See [BUILDING.md](BUILDING.md)
for build options and [TESTING.md](TESTING.md) for test commands and coverage.

## Architecture

- Keep processing usable from the GUI, `scantailor-ocr-cli` and headless tests.
  The CLI runs `StageSequence::processAll` through `CommandLineRun`.
  The core tests run under `QCoreApplication`.
- Filters, image I/O, PDF/OCR, the pipeline and StageSequence must never read
  widget state or open dialogs. Return errors or throw exceptions so the GUI
  can display them and the CLI can print them.
- Keep Qt Widgets out of `core`, `core_base` and step processing libraries.
  Put widgets in `core_gui` (`src/core/gui`) or the relevant `<step>_ui`
  library (`filters/<step>/ui`). Check header includes too. Inline widget
  code can escape the link checks.
- For changes across library boundaries, check `core_link_check`,
  `core_base_link_check`, `step_include_check` and `cli_no_platform_plugin`.
  See [Libraries](BUILDING.md#libraries).

## Changes

- Preserve behavior during refactoring. Keep refactoring and behavior changes
  in separate commits. If duplicated logic shares a bug, extract the common
  function first and fix it once.
- Favor readable code. Give guards descriptive names or briefly explain why
  they are needed. Avoid layering workarounds.
- Check how shared processing changes affect the GUI, CLI and MCP tools.
  Confirm unresolved design choices and user-visible behavior changes with
  the maintainer before implementation.
- For performance work, compare the same inputs, settings and build type
  before and after the change. Report timing and any output differences.
  Agree on acceptable image differences before changing numerical behavior.

## Review findings

Verify each finding and its severity against the current code. Prioritize
impact and straightforward fixes. Record the reason for deferring a finding.

- **Previously reviewed.** Leave a documented decision in place while the code
  and its assumptions still hold. Recheck changed callers and input limits.
- **False alarm.** If the code invites the same misreading, explain the
  invariant in a short comment.
- **Unreachable case.** Prefer a simple guard when it costs no more than a
  comment. Otherwise document the decision at the relevant line.
- **Suspected bug.** Reproduce it with a failing test before changing code.
  See [Tests](#tests) for the exception.

Use this format for a deliberately unfixed issue.

```cpp
// REVIEW-NOTE (YYYY-MM): <condition> -> <consequence>.
// Not fixed because <reason>.
```

## Tests

- For a suspected bug, show that the regression test fails before the fix
  and passes afterwards. If it already passes, investigate the discrepancy
  before making any change.
- Fix demonstrably incorrect code, including undefined behavior, even when
  no test can reach it. Add a test whenever possible. Otherwise explain at
  the fix site using `// Fixed without a test: <defect> — <why no test reaches it>.`
  A hypothetical missing guard for unreachable input belongs under review.
- For a bug found by fuzzing, add the reproducing input to `src/fuzz/corpus`.
- Keep tests independent of machine settings and external files. Generate
  test pages in code and use the test's own temporary directory for files.
- Run relevant automated checks during development. Batch manual checks for
  a review at the end, including user-visible fixes without automated coverage.

## Formatting and translations

- Before building the final revision, check changed `.cpp` and `.h` files
  under `src/` with clang-format 22.1.3 and the repository's `.clang-format`.
  Run `clang-format --dry-run -Werror <files>` and correct violations with `-i`.
- Write UI source text in American English. German is the only translation.
  After visible text changes, run `cmake --build build --target update_translations`
  and complete all German translations. Verify that no `unfinished` or
  `vanished` entries remain in `src/translations/scantailor-ocr_de.ts`.

## Documentation and Git

- Exclude local-only working directories via `.git/info/exclude`. Never add
  them to the shared `.gitignore`.

- Ask before editing Markdown intended for people to read, such as
  README.md, unless the task already requests the edit. Markdown used
  primarily as machine-readable data, such as the review catalog in
  scripts/analysis/reviewed-findings.md, needs no separate approval.
  Suggest updates only when relevant to the reader. Use [CHANGES.md](CHANGES.md)
  for visible fixes, features, behavior and file formats. Document build,
  test, script and MCP changes in the corresponding guide or README.
  Keep details in one place and link to them elsewhere.
- When committing review work, use one commit per fix and a final `docs:`
  commit for review comments and notes. Keep refactorings separate.
- Write commit messages in English. Start the subject with `feat:`, `fix:`,
  `refactor:`, `perf:`, `test:`, `docs:` or an area such as `analysis:`,
  `setup:` or `website:`. Describe the resulting behavior in the subject
  and explain the reason in the body.
- Obtain explicit approval before pushing or changing the version number.
