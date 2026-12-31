# Building ScanTailor OCR

All platforms require Qt 6.8 or later, CMake 3.24 or later and a C++20 compiler.

## Windows, step by step

These steps assume a machine with nothing installed yet. vcpkg comes without an installer: it is
simply unpacked into a folder of your choice. The examples below put everything directly on
drive `D:` – any path works, as long as you use it consistently and it contains no spaces or
non-English characters.

**1. Get the source code** into `D:\scantailor-ocr`, either with
[Git for Windows](https://git-scm.com/download/win):

```
cd /d D:\
git clone https://github.com/2ndmax/scantailor-ocr.git
```

or by downloading the ZIP of this repository ("Code" → "Download ZIP") and unpacking it there.

**The quick way: the setup script.** Steps 2 to 7 below can also be done by a script. Open a
PowerShell window and run:

```
powershell -ExecutionPolicy Bypass -File D:\scantailor-ocr\scripts\setup\setup.ps1
```

In the flat menu, choose `W` (or run `setup.ps1 -Group windows`) to run the pending Windows build
steps (`01`–`04`) in order, or run individual steps by number or name:

1. `01 vs` (step 2 below): checks for the C++ components; installs Visual Studio Community or
   the Build Tools with winget when it is missing, or adds missing components with the Visual
   Studio Installer, both into their standard folder on drive C: (the Build Tools about 4 GB,
   Community about 10 GB).
2. `02 git`: installs Git and the GitHub CLI with winget when they are missing. Not needed for
   the build, but with Git step `03` gets vcpkg with its history, so it can be updated later.
3. `03 vcpkg` (steps 3–5): asks for the vcpkg folder (suggesting `D:\vcpkg` when drive D:
   exists), gets vcpkg, installs the packages, and sets `VCPKG_ROOT` for your user account.
4. `04 build` (steps 6 and 7): configures and builds; then offers to download the OCR languages
   German and English and to run the tests.

Each step skips what is already there, and asks before installing anything; it warns when the
drive has too little free space. Logs go to `scripts\setup\logs\` (e.g. `01-vs.log` through
`04-build.log`, with the previous log kept as `*.previous.log`). The steps below describe the
same by hand.

**2. Install Visual Studio Community** (the free edition):
<https://visualstudio.microsoft.com/vs/community/>
In the installer pick the workload **"Desktop development with C++"**. Of its optional
components, only these are needed:

* MSVC build tools (x64)
* C++ CMake tools for Windows (they include CMake and Ninja, which does the build)
* Windows 11 SDK

**3. Download vcpkg** as a ZIP: <https://github.com/microsoft/vcpkg>
Unpack it to `D:\vcpkg`.

**4. Build the libraries with vcpkg.** Open the **"Native Tools Command Prompt for VS x64"**
(from the start menu, inside the Visual Studio folder) and run:

```
cd /d D:\vcpkg
bootstrap-vcpkg.bat
powershell -NoProfile -Command "& .\vcpkg.exe install --recurse (Get-Content D:\scantailor-ocr\scripts\setup\support\vcpkg-packages.txt | Where-Object { $_ -and $_ -notmatch '^#' })"
```

The packages are listed in [scripts/setup/support/vcpkg-packages.txt](scripts/setup/support/vcpkg-packages.txt),
which the setup script and the GitHub workflows use as well. `tesseract` is needed for the
text recognition and the color mode detection.

This compiles Qt and everything else from source and takes a while – plan for an hour or more
and at least 35 GB of disk space for the vcpkg folder.

**5. Tell the build where vcpkg is.** In the same command prompt:

```
setx VCPKG_ROOT D:\vcpkg
```

This sets the variable for your user account; no administrator rights or restart are needed.
Close the command prompt and open a new **"Native Tools Command Prompt for VS x64"**, which
sees the variable. `echo %VCPKG_ROOT%` should now show `D:\vcpkg`.

**6. Configure and build.** Optional Windows TWAIN scanner support uses
[DTWAIN](https://github.com/dynarithmic/twain_library) (Apache License 2.0) and
[nlohmann/json](https://github.com/nlohmann/json) v3.12.0 (MIT License, header-only in the helper).
To enable it, fetch both pinned dependencies before running CMake:

```
powershell -ExecutionPolicy Bypass -File scripts\release\fetch-dtwain.ps1
powershell -ExecutionPolicy Bypass -File scripts\release\fetch-nlohmann-json.ps1
```

That puts the files under `build\dtwain` and `build\nlohmann_json`, so CMake enables
`ENABLE_TWAIN_SCANNING` automatically on Windows and builds `twain_helper_x64.exe` next to the
program (for offline builds, pass `-DDTWAIN_DIR=<path>` and `-DNLOHMANN_JSON_DIR=<path>`).
Without DTWAIN, ScanTailor OCR still builds normally without the direct scanner panel.

In the new command prompt:

```
cd /d D:\scantailor-ocr
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="%VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake"
cmake --build build
```

Ninja uses all processor cores by itself. The finished program `scantailor-ocr.exe`, the
command line tool `scantailor-ocr-cli.exe` and all needed DLLs end up in the `build` folder.
For text recognition, download languages in the program (the "Export" panel → "More languages ..."),
or put the language files into `build\tessdata` by hand, e.g. for German and English
(about 24 MB together):

```
mkdir build\tessdata
curl -L -o build\tessdata\deu.traineddata https://github.com/tesseract-ocr/tessdata_best/raw/main/deu.traineddata
curl -L -o build\tessdata\eng.traineddata https://github.com/tesseract-ocr/tessdata_best/raw/main/eng.traineddata
```

**7. Run the tests** (optional):

```
ctest --test-dir build --output-on-failure
```

**8. Create the portable ZIP** (optional), from the repository folder, with the version
number of the release instead of `<x.y.z>`:

```
powershell -ExecutionPolicy Bypass -File scripts\release\package-windows.ps1 -Version <x.y.z>
```

The script collects the program, `twain_helper_x64.exe` and `twain_helper_x86.exe` (along with the
DTWAIN DLLs under `twain\x64\` and `twain\x86\` when `build\twain` is present), exactly the
DLLs it needs (read from the import tables, so test libraries are left out), the Qt plugins, the
translations, the OCR languages German and English from `build\tessdata` and the license texts of
all components (from vcpkg, found through `VCPKG_ROOT`, plus `licenses\dtwain.txt` and `licenses\nlohmann-json.txt`) into
`build\package`. It then starts a copy with a minimal `PATH` for a
few seconds to check that nothing is missing, and packs the ZIP. `-Languages` selects other
languages to ship, `-SkipStartTest` skips the start test; see the comments at the top of the
script. The ZIPs on the releases page are built the same way by GitHub Actions.

When configuring again later, e.g. after changing build options, add `--fresh` to the `cmake`
call to discard the cached configuration:

```
cmake --fresh -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="%VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake"
```

## Linux (Debian / Ubuntu)

Starting with the first release after 1.2.5, the x86-64 `.deb` and AppImage target
Ubuntu 26.04 LTS. Both need glibc 2.43 and will not run on Ubuntu 24.04.
On older distributions, build from source. Ubuntu 24.04 ships Qt 6.4, so install
Qt 6.8 or later separately and pass `-DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.0/gcc_64`
to CMake, using the path to your Qt installation.

On Ubuntu 26.04, run these commands from the repository folder.

```
sudo apt install $(sed -e 's/\r$//' -e '/^#/d' scripts/setup/support/ubuntu-packages.txt)
sudo apt install tesseract-ocr-deu tesseract-ocr-eng qt6-translations-l10n
mkdir build && cd build
cmake -DCMAKE_BUILD_TYPE=Release ..
make -j$(nproc)
ctest --output-on-failure
```

The second command adds German and English OCR data and translations for Qt dialogs.
`poppler-utils` enables the JBIG2 compression test.

`sudo make install` installs the program and the command line tool `scantailor-ocr-cli` to
`/usr/local`. To build a `.deb` package instead, run from the repository folder

```
./build-deb.sh
```

which builds in `build` (or the folder given as its argument) and writes
`scantailor-ocr_<version>_<arch>.deb` to the repository folder; the releases are built the same
way.

For an AppImage, also install the tools in
[ubuntu-appimage-packages.txt](scripts/setup/support/ubuntu-appimage-packages.txt).
WSL setup step `11` (`wsl-build`) installs both package lists. The
[release workflow](.github/workflows/release.yml) downloads linuxdeploy and its Qt plugin,
uses `rsvg-convert` to create the application icon and bundles the Qt SVG plugins.
To test the package without FUSE, run it with `--appimage-extract` in an empty directory,
then start `./squashfs-root/AppRun` or `./squashfs-root/usr/bin/scantailor-ocr-cli --help`.

## macOS

There is no macOS version. The workflow `macos.yml` builds the code on macOS only to check it
with another compiler and standard library; it is started by hand and builds no package.

## Libraries

The code under `src/core` and `src/app` is built into libraries that keep the processing apart
from the user interface:

* `zones` – the picture and fill zones as data. It links only `foundation`.
* `core_base` (`src/core/base`) – what the steps need from the core: types such as `PageId`,
  `PageInfo` and `ImageSettings`, `AbstractFilter`, reading and writing images, `ProjectPages`,
  and `ProjectIdReader`/`ProjectIdWriter`, through which a step reads and writes the page and
  image IDs of the project file. It links Qt Core, Gui, Xml, Network, OpenGL and Svg, but
  **not Qt Widgets**.
* One library per step (`fix_orientation`, `page_split`, `deskew`, `select_content`,
  `page_layout`, `output`) – the step's processing (`Filter`, `process()` in `Task.cpp`,
  settings, parameters and its default parameters), without widgets and without knowing any
  other step.
* `core` – puts the steps together: the processing pipeline (`StageSequence`, `PageProcessor`,
  `CachedPage`), the default parameters of all steps and their profiles (`DefaultParams`),
  project files (`ProjectReader`, `ProjectWriter`), export, OCR and the command line run. It links
  `core_base` and all steps, without widgets.
* `core_gui` (`src/core/gui`) – the user interface on top of `core`: widgets, image views,
  icons, color schemes, mouse interaction (`gui/interaction`) and zone editing
  (`gui/zone_editing`).
* One `<step>_ui` library per step (`filters/<step>/ui`) – its `FilterUi`, options panel, image
  view, dialogs and thumbnail.
* `stages_ui` (`src/core/gui/stages`) – `FilterUiSequence`, which shows each step through its
  `FilterUi`, and the thumbnails of all steps.
* `app_lib` (`src/app`) – the window of the program (`MainWindow`), its dialogs and panels, and
  the icons and color schemes as Qt resources: everything in `src/app` except `main.cpp`. The
  linker leaves out resources of a static library that nothing refers to, so the program and
  `qt_tests` call `initAppResources()` (`src/app/AppResources.h`) once at the start.

Each library depends only on those listed above it, and the steps do not depend on one another. The
program is only `main.cpp` and links `app_lib`, as does `qt_tests`; the command line tool `scantailor-ocr-cli` links only `core`, and `core_tests` and the
developer tools link `core` plus widget-free libraries (`core_base`, `dewarping`, `deskew`, `page_split`, etc.), never `core_gui` or `stages_ui`, so they don't need the Qt Widgets libraries. Code that needs a
widget belongs in `core_gui` or a `<step>_ui` library; code a step needs belongs in `core_base`,
code that needs several steps in `core`.

Headers of `core_base` are included by their name alone; `core` includes step headers as e.g.
`"filters/deskew/Task.h"`.

The build checks the layers:

* `core` doesn't see the headers in `src/core/gui` or `filters/<step>/ui`, and `core_base` and
  the steps don't see the headers directly in `src/core`, so including one by its name doesn't compile. (The
  path from `src`, e.g. `"core/StageSequence.h"`, still compiles; the link checks below catch
  code that uses it.)
* With `BUILD_TESTS`, the program `core_link_check` links every object file of `core`,
  `core_base`, `zones` and the steps' processing libraries without Qt Widgets, so code there that
  calls widget code doesn't link. The test `core_base_link_check` does the same without `core`,
  so a step that calls code of `core` doesn't link.
* The test `step_include_check` fails if a step includes headers of a step it doesn't link
  (see [TESTING.md](TESTING.md#running-the-tests)).
* The test `cli_no_platform_plugin` runs `scantailor-ocr-cli --version` without a Qt platform
  plugin (`QT_QPA_PLATFORM=nonexistent` and empty `QT_PLUGIN_PATH`) to ensure the CLI starts with
  `QCoreApplication` alone.

A step describes what the window shows as data (e.g. `TaskResult`, `ThumbnailData`); its
`FilterUi` turns that into widgets.

## Build options

* `-DBUILD_TESTS=OFF` – don't build the unit tests.
* `-DENABLE_ASSERTIONS=ON` – keep C and C++ `assert` checks active even in optimized builds.
  The default is `OFF`, which leaves the build configuration's normal settings unchanged.
  See [Testing with assertions](TESTING.md#testing-with-assertions).
* `-DBUILD_DEV_TOOLS=ON` – also build the developer tools `binarization_compare` (compares the
  binarization and text color reduction methods), `color_detect` (color mode detection on sample
  pages), `split_compare` (split line detection methods), `oblique_compare` (oblique detection
  on synthetic pages or, with `--images`, on real scans), `despeckle_compare` (despeckling on
  synthetic pages with known noise and on real scans) and `dewarp_compare` (automatic dewarping
  on drawn pages with a known distortion). See [TESTING.md](TESTING.md).
* `-DTIFF_REQUIRED_CODECS=...` / `-DTIFF_RECOMMENDED_CODECS=...` – the TIFF compression schemes
  libtiff has to / should support (defaults: `LZW;PACKBITS;CCITT;JPEG;OJPEG;DEFLATE;LZMA` /
  `ZSTD;WEBP;LERC`). `-DSKIP_TIFF_CODEC_CHECK=ON` skips the check.
* `-DPORTABLE_VERSION=OFF` – store the settings in the user profile instead of a `config`
  folder next to the program (default `ON`).
* `-DDEVELOPER_VERSION=ON` – enable the internal debug features (default: `ON` for Debug
  builds, `OFF` otherwise).
* `-DNATIVE_ARCH=ON` – GCC and Clang: optimize for the CPU of the build machine. The
  program then may not run on other computers.
* `-DENABLE_CODE_ANALYSIS=ON` – extra warnings and static code analysis. Slow; best used in a
  separate build folder (see below).
* `-DBUILD_FUZZERS=ON` – MSVC only: build the fuzz targets of `src/fuzz` with AddressSanitizer
  *instead of* the program, the tests and the developer tools. Only in a build folder of its
  own (see below and [TESTING.md](TESTING.md)).

## Optional: code analysis

None of this is needed for a normal build. The numbered scripts in `scripts\analysis` check the
code on Windows with several compilers and analysis tools, sanitizers, fuzzing, GCC in WSL and
Application Verifier, and write their findings to `scripts\analysis\results`.
`scripts\setup\setup.ps1` (`S` / `-Status`) shows for every run whether its tools are there and
installs the missing ones (`-Group analysis`, `-Run edg`, `-Group wsl`). An overview of all
scripts is in [scripts/README.md](scripts/README.md); what each run does and needs is described in
[scripts/analysis/README.md](scripts/analysis/README.md). Overviews of the code, a graph made
with graphify, diagrams made with clang-uml and the targets of the build drawn by
`cmake --graphviz`, are made by the scripts in `scripts\overview`
(set up by `scripts\setup\setup.ps1 -Group overview`); see
[scripts/overview/README.md](scripts/overview/README.md).

The code formatting is checked on GitHub for every push, with clang-format 22.1.3 and the
repository's `.clang-format`. To check it beforehand, run the same version on the changed files.
Visual Studio 2026 brings it along (another Visual Studio may bring another version, which
formats differently); in the "Native Tools Command Prompt for VS x64":

```
"%VCINSTALLDIR%Tools\Llvm\x64\bin\clang-format.exe" --dry-run -Werror src\path\to\file.cpp
```

`-i` instead of `--dry-run -Werror` formats the files in place.
