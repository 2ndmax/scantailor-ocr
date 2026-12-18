---
title: Overview
hide:
  - navigation
---

# ScanTailor OCR Manual

Start with a folder of images or [scan directly on Windows](steps/import.md#scanner-windows).
ScanTailor OCR can split facing pages, straighten text and remove shadows. Keep the
cleaned pages as TIFF files, create a searchable PDF or export the recognized text
as TXT, hOCR or ALTO.

![The main window of ScanTailor OCR with a page of Riemann's collected works](images/main-window.png){ .shot }

## From scans to a finished book

The first **six steps** prepare pages. Step 6 writes TIFF files to the output folder.
In **7 Export**, choose which completed pages to include, set their order and select
the file formats. You can return to an earlier step to correct a page at any time.

<div class="steps" markdown>
[**1 Import** <span>Scan, rotate, trim, import new scans</span>](steps/import.md)
[**2 Split Pages** <span>Split two-page scans</span>](steps/split-pages.md)
[**3 Deskew** <span>Straighten tilted pages</span>](steps/deskew.md)
[**4 Select Content** <span>Find the page and its text</span>](steps/select-content.md)
[**5 Margins** <span>Margins and common page size</span>](steps/margins.md)
[**6 Output** <span>Clean up, black and white, dewarp</span>](steps/output.md)
[**7 Export** <span>PDF, OCR, TXT, hOCR, ALTO</span>](steps/export.md)
</div>

## Where to start

- **New to ScanTailor?** Start with [Installation](getting-started/installation.md), then read the [Quick Start](getting-started/quick-start.md). It takes
  you from a folder of scans to a PDF in a few minutes, with the default settings.
- **Want to understand a setting?** Every step has its own page under
  [The Steps](steps/index.md).
- **Curious how the methods differ?** [Methods Explained](methods/index.md) shows what
  the binarization methods, filters, dewarping and compression actually do, with
  examples.
- **Processing many books or automating workflows?** The
  [command line tool](reference/command-line.md) (`scantailor-ocr-cli`) runs and inspects
  projects without a window, and the [MCP server](reference/mcp.md) brings those
  workflows to AI assistants.

!!! tip "Tooltips"
    Almost every button, field and check box in ScanTailor OCR has a tooltip. Hover over
    it with the mouse when you are unsure what it does.

## About the sample pages

The screenshots and examples in this manual use pages of *Bernhard Riemann's
Gesammelte mathematische Werke* (1876), which are in the public domain.
