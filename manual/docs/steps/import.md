# 1 Import

The first step brings the scans upright, trims edges you never want to see, and lets you
scan directly (on Windows) or import new scans while you are working.

![The Import step](../images/main-window.png){ .shot }

## Rotate and Trim

### Rotate

The two buttons turn the scan a quarter turn counterclockwise or clockwise. The arrow
below them shows where the **top edge of the original image** points after the rotation.

Scanners often deliver every image turned the same way. Rotate the first page, then use
**Apply to ... > All pages**.

### Trim

With **Enable manual trim**, you can cut a strip off each side of the scan: *Top*,
*Bottom*, *Left* and *Right*. The values refer to the rotated view and use the unit of
the [Program Settings](../reference/program-settings.md).

Use it for things that are on every scan and should never be part of the page, such as
the edge of the scanner glass or a ruler. Trimmed areas are not looked at again in any
later step. In *Output*, **Fill offcut** paints them with the background color if the
page reaches into them.

**Apply to ...** copies the rotation, the trim, or both to other pages.

## Orientation Detection

**Detect ...** recognizes the text on the chosen pages and turns each page so that the
text is upright. It is useful when pages were fed into the scanner in different
directions.

- Pages whose orientation is **certain** are rotated.
- Pages whose orientation is **uncertain** (few words, pictures, formulas) are left as
  they are and listed in the summary.

With **Rotate uncertain pages like their neighbors or the majority**, uncertain pages
get the orientation of the pages around them, or else of most pages. This also handles
duplex scans where every second page comes out upside down. For this, all pages of the
project are analyzed, which takes longer; only the chosen pages are rotated.

## Scanner (Windows)

On Windows, the **Scanner** panel scans straight from TWAIN scanners (both 64-bit and
32-bit drivers) and adds each page to the project automatically.

1. Click the **Refresh** button next to the scanner list to search for available scanners.
   Scanners are not queried automatically when opening a project, so turned-off network
   or USB devices will not cause errors at startup.
2. Pick your scanner from the drop-down list.
3. Choose the **Resolution** (in dpi), **Color** (*Black & White*, *Grayscale*, or
   *Color (RGB)*), and **Area** preset (*Full bed*, *A3*, *A4 Portrait*, *A4 Landscape*,
   *A5*, or *Custom* with millimeter fields **X**, **Y**, **W**, **H**).
4. Click **Scan** (or press ++f5++).

- **Preview ...** acquires a quick full-bed preview where you can drag the crop frame to set
  the scan area visually.
- **Show scanner dialog** opens the scanner driver's own dialog before each scan.

Each scan is saved as a lossless LZW-compressed TIFF in the scan folder and placed in the
project according to the placement mode chosen below (*Add at the end*, *Insert after
selected page*, or *Replace selected page*).

## Automatic Import

On Linux (or without TWAIN support), this panel is titled **Automatic Import** with the
checkbox **Watch folder**; on Windows with direct scanner support, it is titled
**New Scans** with **Watch folder for new scans** because its placement modes also apply
to direct scans from the **Scanner** panel.

When watching is turned on, ScanTailor OCR monitors a folder and adds every new scan to the
project as soon as it is completely written. See
[Automatic import of new scans](../getting-started/projects.md#automatic-import-of-new-scans)
for the three ways to place new scans: *Add at the end*, *Insert after selected page* and
*Replace selected page*.

!!! tip "Scan and check at the same time"
    Scan directly from the **Scanner** panel on Windows, or point your scanning program to
    the input folder and turn on **Watch folder**. Each scan appears in ScanTailor OCR
    seconds later, and you can check it in the later steps right away. A bad scan is
    replaced with *Replace selected page* and a new scan.

Scans that arrive during batch processing or an export are added afterwards. Scans
without a resolution are added and counted; set their DPI with
*Tools > Fix DPI of All Images*.
