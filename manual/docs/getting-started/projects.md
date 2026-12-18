# Projects

A **project** is one book or document. It is saved as a single file ending in
`.ScanTailor` and remembers:

- which images belong to it, and in which order,
- every setting of every page,
- the settings of the whole project (compression, export formats, OCR languages, ...),
- the **start values** that new pages get.

The images themselves are not copied into the project. They stay where they are; the
project only refers to them. When moving a book to another machine, take the
source images with it. Copy the output folder too if you want to reuse the
processed pages. Install any missing [OCR languages](installation.md#more-ocr-languages)
on the destination machine.

## Creating a project

*Project > New Project ...* (++ctrl+n++) opens the *Project Files* window.

![The Project Files window](../images/project-files.png){ .shot width="380" }

| Field | Meaning |
|---|---|
| **Input Folder** | The folder with the scans. |
| **Output Folder** | Where the cleaned pages are written. Default: `out` inside the input folder. It must not be the input folder itself. |
| **Project File** | The `.ScanTailor` file. Default: inside the input folder, named after it. An existing file is only overwritten after asking. |
| **Start empty project for new scans** | Starts the project without existing images so you can scan directly (Windows) or watch the input folder for new scans as they arrive (see below). |
| **Files Not in Project / Files in Project** | Move the images you want with the arrow buttons. |

Supported image formats include TIFF (also multi-page TIFF), JPEG, PNG and JPEG 2000. Images
may be at most 32767 pixels wide or high and 600 megapixels in total, which is more than
an A0 page at 600 DPI.

!!! note "File names"
    New file and folder names are checked against the rules of Windows on every system,
    so projects and exports can move between computers. Names may not contain
    `\ / : * ? " < > |`, may not be reserved names such as `CON` or `NUL`, and may not
    end with a period or a space.

## The resolution (DPI) of the images

ScanTailor OCR needs to know the resolution of each scan to turn millimeters into pixels.
Most scanners write it into the file. If it is missing or implausible, the
[Fix DPI](../reference/tools.md#fix-dpi-of-all-images) window opens so you can enter it.

## Opening, saving, closing

| Command | Shortcut |
|---|---|
| Open Project ... | ++ctrl+o++ |
| Save Project | ++ctrl+s++ |
| Save Project As ... | |
| Close Project | ++ctrl+w++ |
| Exit ScanTailor OCR | ++ctrl+q++ |

The start page lists the recent projects. Projects are saved safely: the old file is
only replaced once the new one is completely written. While a project is open in the app
or being modified by the command line tool or MCP server, a lockfile
(`<project>.ScanTailor.lock`) prevents both from changing it at the same time.

**Auto-save** saves the project one minute after you worked on it, without asking. Turn
it on in [Program Settings](../reference/program-settings.md). A new project is
auto-saved only after you saved it once.

## Automatic import of new scans

ScanTailor OCR can scan directly from TWAIN scanners on Windows
([Scanner](../steps/import.md#scanner-windows)) or watch a folder and add each new scan
after the scanning program has finished writing it. Scans that arrive in the watched
folder during batch processing or export wait until you can edit the project again.

Turn on folder watching in step **1 Import**, panel **Automatic Import** (**New Scans** on
Windows), with **Watch folder** (**Watch folder for new scans**). **Change ...** chooses
the folder. Where new scans (both scanned directly and imported from the watched folder)
go:

| Option | What happens |
|---|---|
| **Add at the end** | Each new scan becomes the last page. |
| **Insert after selected page** | New scans follow the selected page, one after the other. They are renamed after it (`<page name>_<scan name>.tif`), so they also sort after it in the folder. Selecting another page continues there. |
| **Replace selected page** | The next scan takes the place of the selected page(s). The old image is moved to a folder `replaced` next to it, and its output files are deleted. Useful to re-scan a bad page. |

The project is saved after each scan. Folder watching is off whenever a project is opened,
so it never adds files by surprise. When you turn it on, images that are already in the
folder but not in the project can be chosen once.

## Moving a project

If you move the project file, the images or the output folder, ScanTailor OCR asks you
to **relink** the project when you open it. See [Relink](../reference/tools.md#relink).

## Projects from ScanTailor Advanced

ScanTailor OCR writes project file version **10**. It can also read versions **3**
and **4**, used by ScanTailor Advanced 1.1 and 1.2. The graphical application asks
before opening a project in either older format.

- Some settings are processed differently, so results can differ.
- Settings the old project doesn't have come from the active profile of the
  [Default Parameters](../reference/default-parameters.md).
- Once the project is saved (also automatically), ScanTailor Advanced can no longer
  open it.

ScanTailor OCR offers to make a **backup copy** first (`Book_BACKUP.ScanTailor` next to
`Book.ScanTailor`). The backup stays usable in ScanTailor Advanced.

For command line processing, open the older project in the app first and save
a converted copy under a new name. Use that copy with the
[command line tool](../reference/command-line.md) or [MCP server](../reference/mcp.md).
