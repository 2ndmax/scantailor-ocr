# Installation

Open the [releases page](https://github.com/2ndmax/scantailor-ocr/releases) and
expand **Assets** for the version you want. Choose the package for your system.
The source archives contain the code and require a build.

=== "Windows"

    1. Download the 64-bit Windows ZIP.
    2. Extract the entire archive, for example to `C:\Programs\ScanTailor OCR`.
    3. Start `scantailor-ocr.exe`. The command line tool is `scantailor-ocr-cli.exe`
       in the same folder.

    Keep the `tessdata` and `twain` folders with the program. They contain English
    and German OCR data and the helpers for 32-bit and 64-bit TWAIN drivers.
    Install the scanner manufacturer's driver before using
    [direct scanning](../steps/import.md#scanner-windows).

=== "Debian / Ubuntu"

    Download the `.deb` matching your system. In the download directory, substitute
    the exact filename from the release for the example below.

    ```sh
    sudo apt install ./scantailor-ocr_1.2.4_amd64.deb
    ```

    The package recommends `tesseract-ocr-eng` and `tesseract-ocr-deu`. If your
    package manager skips recommended packages, install the ones you need separately.
    Start `scantailor-ocr` from the application menu or use `scantailor-ocr-cli`
    in a terminal.

=== "Linux AppImage"

    Download the x86-64 AppImage. Substitute the downloaded filename in these commands.

    ```sh
    chmod +x scantailor-ocr-1.2.4-x86_64.AppImage
    ./scantailor-ocr-1.2.4-x86_64.AppImage
    ```

    This starts the graphical application. For command line use, extract the AppImage
    in an empty directory and run the included CLI.

    ```sh
    ./scantailor-ocr-1.2.4-x86_64.AppImage --appimage-extract
    ./squashfs-root/usr/bin/scantailor-ocr-cli --help
    ```

    The AppImage uses available OCR language files on your system. If a language is
    missing, download it in the application before processing from the command line.

## First start

On the first start, the program picks English or German from the language of your
system. You can change it later under *Settings > Program Settings* (see
[Program Settings](../reference/program-settings.md)).

If ScanTailor Advanced was installed before, ScanTailor OCR copies its settings, saved
profiles and OCR languages once. The old files are kept.

## More OCR languages

In [Export](../steps/export.md#text-recognition-ocr), select a format that needs
text recognition. Tick the languages printed in the book. Use **More languages ...**
to download missing models. Changing the interface language does not select an OCR
language. For offline installation, see [OCR language files](../methods/ocr.md).

## Using it next to ScanTailor Advanced

ScanTailor OCR can be installed next to ScanTailor Advanced. It opens projects of
ScanTailor Advanced, but once it has saved them, ScanTailor Advanced can no longer open
them. See [Projects from ScanTailor Advanced](projects.md#projects-from-scantailor-advanced).
