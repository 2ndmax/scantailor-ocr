# ScanTailor OCR Manual

The user manual of ScanTailor OCR, in English, built with
[MkDocs](https://www.mkdocs.org) and [Material for MkDocs](https://squidfunk.github.io/mkdocs-material/).
The Pages workflow (`.github/workflows/pages.yml`) builds it into `website/manual`, so the
website serves it under https://www.scantailorocr.eu/manual/.

## Folders

| Path | Content |
|---|---|
| `mkdocs.yml` | Site configuration and navigation |
| `requirements.txt` | Direct pins for MkDocs and Material |
| `requirements.lock` | Full dependency set with hashes used by Pages |
| `docs/` | The pages (Markdown), `docs/images/` the screenshots, `docs/assets/` logo and CSS |
| `includes/abbreviations.md` | Tooltips for abbreviations, appended to every page |

## Build and preview

From the repository root, use [uv](https://docs.astral.sh/uv/) and Python 3.12 as in
[the Pages workflow](../.github/workflows/pages.yml). On Linux or macOS run

```sh
uv venv --python 3.12 .manual-venv
uv pip install --python .manual-venv/bin/python --require-hashes --no-deps -r manual/requirements.lock
.manual-venv/bin/mkdocs build --strict -f manual/mkdocs.yml
.manual-venv/bin/mkdocs serve -f manual/mkdocs.yml
```

In Windows PowerShell use the corresponding executables under `Scripts`.

```powershell
uv venv --python 3.12 .manual-venv
uv pip install --python .manual-venv\Scripts\python.exe --require-hashes --no-deps -r manual\requirements.lock
.\.manual-venv\Scripts\mkdocs.exe build --strict -f manual\mkdocs.yml
.\.manual-venv\Scripts\mkdocs.exe serve -f manual\mkdocs.yml
```

Preview at [localhost](http://127.0.0.1:8000/manual/). A local build writes to `manual/site/`.
Pages passes `-d ../website/manual` relative to the configuration file and publishes the
combined website. Strict mode fails on warnings, including unresolved documentation links.

When changing the pins, regenerate the lock from the repository root and check the strict build.

```sh
uv pip compile manual/requirements.txt --generate-hashes --universal --python-version 3.12 -o manual/requirements.lock
```

## Screenshots

- Program screenshots: the window of ScanTailor OCR (dark color scheme, English UI), taken
  at full resolution with Windows' `PrintWindow`, using pages of the public domain book
  Riemann, *Gesammelte mathematische Werke* (1876). The project lies under the neutral
  path `S:\Scans\riemann` (a `subst` drive), so no personal folder shows up.
- `docs/images/binarization/`: one page of that book with an artificial shadow and stain
  added, processed by `scantailor-ocr-cli` once per binarization method, with
  *Equalize illumination* off and default values, then cropped to the same region.

When a visible text of the program changes, check the pages and screenshots that show it.
