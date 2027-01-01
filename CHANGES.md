# Changes compared to ScanTailor Advanced 1.2.1

This list also serves as the notice of modifications required by the GPL. It is ordered by
topic and covers changes through ScanTailor OCR 1.2.6.
The application version and project file versions are defined in [version.h.in](version.h.in).

## Name, version and project files

* The program is called **ScanTailor OCR**, starting with version **1.0.0**. The program file
  and the Linux package are `scantailor-ocr`, so it can be installed next to ScanTailor Advanced.
  The window title shows the version.
* New application logo: an open book inside scan corners on a dark blue tile, readable down to
  16 px (the Windows icon uses heavier strokes for the small sizes).
* On the first start, the settings, saved default profiles and OCR languages of ScanTailor
  Advanced are copied over once. The old files are kept.
* **Project files are saved as version 10** (`.ScanTailor`). Versions 3 and 4, as written by
  ScanTailor Advanced 1.1 and 1.2 and by older versions of ScanTailor OCR, are still read.
  ScanTailor Advanced therefore no longer opens projects saved by ScanTailor OCR (it would have
  opened them without a warning and dropped the additional settings when saving).
* Opening a project of version 3 or 4 asks first: it tells that some settings are processed
  differently, that missing settings come from the active profile and that ScanTailor Advanced
  can no longer open the project once it's saved, also automatically. It offers to make a backup
  copy next to the project first (`Book_BACKUP.ScanTailor`).
* A project file with damaged images (e.g. after editing it by hand) no longer loses them without
  a word: opening it tells how many images can't be read and offers the same backup copy, as
  saving removes them from the file. The command line tool refuses such a project instead of
  saving it without these images.
* A number written as "nan" or "inf" in a damaged or hand-edited project file gives the default
  value of that setting, instead of being passed on to the image filters.
* Project files and profiles are written safely: the old file is replaced only when everything
  has been written, so a full disk or a crash no longer leaves a damaged project.
* Each binarization method keeps its own delta, strength and window size, for every page and in
  the profiles. Switching to another method and back no longer loses or carries over values.
  Project files store them per method; in a project of ScanTailor Advanced, the saved values count
  for the method set on the page, all others start with their defaults.
* **Settings for the whole project are stored in the project:** TIFF and PDF compression, the
  export formats, text recognition (languages, text layout) and white on black detection. A project
  can be reproduced on another computer, and each book can have its own settings. New projects
  take them from the default parameters, older projects (also those of ScanTailor Advanced) when
  they are first opened. Up to version 1.0.10 these were program settings; their values are not
  taken over, so they start with the standard values and have to be set once in the default
  parameters. (The sliders of color mode detection are stored program-wide, while the command line
  tool accepts `--color-detect-*` overrides.)
* **Each project keeps its start values,** a copy of the default parameters that pages added
  later start with. Changing the profile no longer changes an open project; after OK in the
  Default Parameters, a question offers to use the new values for the open project, too.
* The project file lists the settings for the whole project and the start values first, then
  the images and pages, and the settings of each page last.
* "Show Hard Margins Rectangle" (context menu in *Margins*) is a program setting instead of a
  project setting, like the guides in *Output*.
* The chain buttons of the margins in *Margins* are no longer remembered: a page starts linked
  where its two margins are equal, as in the Default Parameters. A click applies while the page
  is shown.
* Only English and German are available. The Spanish, French, Korean, Polish, Portuguese and
  Russian translations were removed, as 60-73 % of their texts were untranslated; they can be
  restored from the commit history. Qt's own texts (standard buttons, file dialogs) are
  translated as well. Translations work again (the renamed program had stopped finding them),
  and the system language is picked on the first start also when only the language matches
  (`de` for `de_DE`).
* Program settings: "Processor threads" on the tab "Performance" is one limit for all parallel work
  (batch processing, PDF export, image filters, JPEG 2000); default: all threads but two.
  "Accent color" replaces the blue of checked buttons, focused fields, the keyboard
  focus frame, selected thumbnails and the progress bar (after a restart; not used by the native
  color scheme). "Deskew handle distance"
  sets how close the drag handles for rotation and oblique correction sit to the image center.
* After OK, if the language, the color scheme or the accent color was changed, the program offers
  to restart right away, since these only take full effect then. Restarting asks the usual
  questions about a running export and about saving, and reopens the project at the step it was
  at.

## Export (PDF, TXT, hOCR, ALTO)

* **New step "7 Export"** after "Output". It writes the existing output files of the project
  into the chosen formats and doesn't process pages itself; pages not yet output are grayed out.
  It uses the same three-column layout as the other steps: the format, OCR and PDF compression
  options sit on the left, the page tile grid over the darker image canvas with a selection and
  button footer strip sits in the middle, and a dedicated **Export** dock on the right (matching the
  initial width of *Thumbnails*) holds the target folder, file name, centered **Export** button
  and *Quality* summary. There is no batch button.
* **Formats,** in any combination, also without a PDF (panel *Formats*): **PDF**, with PDF/A-2b
  and the searchable text layer below it; **TXT**, one file with the pages separated by a page
  break (form feed); **hOCR**, one file; **ALTO** (version 3), a folder with one file per page,
  named by its place in the export and its image, e.g. `0001_scan_017.xml`. The text of each
  page is recognized once, however many formats need it, and not at all if none does. The text
  is Tesseract's, unchanged; hOCR and ALTO name the output file of the page as their image.
  Control characters in file or image names (possible on Linux and macOS) are replaced, so the
  hOCR and ALTO files stay valid XML.
* **Target:** a folder label shortened at the front (with *Change ...* next to the heading, matching
  *Automatic Import*) and a file name field, to which each format adds its extension, next to the
  project file by default. Below them, the files that will be created, or what is wrong with
  the name or folder, while typing. After the export, the same place lists what was created
  with its size, as links that open the files and the folder.
* Pages are shown as cards in project order with thumbnail and file name. Each can
  be ticked or unticked ("All" / "None"); ticked pages show their position in the PDF. The order
  is changed by drag and drop or with "Move forward" / "Move back". Ticks and order are kept
  while the project is open but not saved; new pages appear ticked after their predecessor.
* While an export runs, the other steps and opening, creating or closing a project are
  locked. All files are written to temporary files first, so a failed or canceled export never
  leaves a damaged file or damages an existing one. Replacing existing files is always confirmed
  in one question that lists them all. An existing ALTO folder is only replaced if it holds
  nothing but ALTO files of an export. Several pages are prepared in parallel, with a progress
  bar shown while running and canceling.
* **Small files by default:**
  * Black and white pages: lossless **JBIG2**.
  * Mixed pages with split output: layers; only the picture area of the background is stored
    (JPEG at full, half or one third resolution), the text is a lossless JBIG2 mask on top.
  * Posterized color pages: lossless Deflate palette images.
  * All other pages: JPEG. Mixed pages without split output make the PDF much larger; they get a
    warning with a lossy method (the text gets blurred) and a note with a lossless one.
* The panel **PDF Compression** has a part for each kind of page: *Color and Grayscale* (JPEG,
  **JPEG 2000**, Deflate or None; quality; resolution of the "Background layer" of split pages),
  *Posterized Pages* (Deflate, JPEG, JPEG 2000 or None) and *Black and White* (JBIG2, CCITT G4,
  Deflate or None). The options are stored in the project, saved when changed.
* **PDF/A-2b** (on by default, in the panel *Formats* below PDF, stored in the project and the
  default parameters): the PDF follows the ISO standard for long-term archiving, with XMP
  metadata and an sRGB color profile. Adobe Acrobat opens such files read-only at first.
* **Quality warnings:** the panel **Quality** lists the compression of the ticked pages, in the
  output files (read from the TIFF files, so old files of other projects count correctly) and in
  the PDF, and marks lossy methods (JPEG; JPEG 2000 below quality 100). It warns about lossy
  TIFF files, about pages compressed with loss twice and about posterized pages that JPEG or
  JPEG 2000 converts to full color. Pages with such a problem, or with a problem of their files,
  show a warning sign above the thumbnail, pages with only a note an information sign. The
  tooltip of a tile names the color mode, the compression in the output folder and in the PDF,
  and the warnings; the file name shows its full text. Pages not yet output say so in their
  placeholder.
* **JPEG 2000** is encoded with [OpenJPEG](https://www.openjpeg.org/). The quality value is
  meant to look like the same JPEG value, 100 is lossless. It takes longer than JPEG, and some
  simple PDF programs can't show it.
* **JBIG2** makes black and white pages about a third smaller than CCITT G4 with exactly the
  same pixels. Only the lossless generic region coding is used, never the symbol mode that can
  swap similar characters. The arithmetic coder comes from
  [jbig2enc](https://github.com/agl/jbig2enc) (Apache License 2.0, see `src/core/jbig2enc`).
* **Text recognition (OCR)** with [Tesseract](https://github.com/tesseract-ocr/tesseract) gives
  the PDF a searchable text layer for searching, selecting and copying, the page images staying
  unchanged, and the text of TXT, hOCR and ALTO. Its panel is grayed out while no format needs
  it; while one does and no language is ticked, it shows a warning and "Export" is disabled.
  Several pages are recognized in parallel; Tesseract itself is limited to one thread per page
  from the program start, so it doesn't start threads of its own on top (this also holds on
  Linux, where the limit was set too late before).
  * Several languages can be ticked at once. The text layout can be detected automatically or
    set to a single column or block. Pages with split output are recognized on their
    foreground. Pages are recognized in parallel.
  * Language files (`*.traineddata`, best from
    [tessdata_best](https://github.com/tesseract-ocr/tessdata_best)) are found next to the
    program, in the user's application data folder, in `TESSDATA_PREFIX` and, on Linux, in the
    system packages. If ticked languages are in different folders, the missing files are copied
    into the user's folder once.
  * **More languages can be downloaded in the program** ("More languages ..."), with search,
    file sizes, and the count and total download size of selected languages, several at once; its
    progress bar appears while downloading. Files are checked against a checksum and only appear
    once complete. The system's proxy settings are used.
  * **OCR languages of the project that are missing on the computer** are listed ticked with a
    warning sign; unticking one removes it from the project. "More languages ..." ticks them
    for download, with the installed languages grayed out, and the export asks whether to
    download them first. If they are still missing after that, it asks whether to go on without
    them.
  * The invisible text uses Tesseract's "GlyphLessFont" (Apache License 2.0), embedded once. The
    head and the end of the hOCR and ALTO files are taken from Tesseract as well.

## New project and automatic import

* The "Project Files" dialog has a third line, **Project File**, suggesting
  `<input folder>\<folder name>.ScanTailor`. An existing file is only overwritten after asking.
  After moving files to the other list, the next file is selected. Its progress bar appears only
  when reading the image files takes longer than half a second.
* **New file and folder names are checked** against the rules of Windows, on all systems, as
  projects and exports move between computers: the project file and the output folder of a new
  project, a new output folder when relinking, and the name of an export. Refused are the
  characters `\ / : * ? " < > |`, reserved names such as `CON`, `NUL` or `COM1` (also with an
  extension) and a period or space at the end; the message names the reason. Existing files
  and folders keep their names.
* With **Start empty project for new scans** ticked, a project may start without
  images. It opens with the processing steps instead of the start page.
* Step 1 is called **Import**. Its panel **Automatic Import** (**New Scans** on Windows)
  watches a folder (e.g. the one a scanning program saves to) and adds every new image to the end
  of the project, once the file is completely written. The project is saved after each scan.
  Importing is off when a project is opened; images already in the folder can be chosen once when
  it is switched on.
* **Direct scanning (Windows):** step 1 (*Import*) includes a **Scanner** panel supporting
  64-bit and 32-bit TWAIN drivers via out-of-process DTWAIN helpers (`twain_helper_x64.exe` /
  `twain_helper_x86.exe`). **Refresh** queries scanners on demand; scans use selectable
  **Resolution**, **Color**, **Area** presets and millimeter `X`/`Y`/`W`/`H` fields, an
  interactive **Preview ...** dialog, optional **Show scanner dialog**, **Scan** (`F5`), and
  lossless LZW-compressed TIFF output inserted according to the placement mode in **New Scans**.
* Scanner discovery and scan sessions have separate handlers. The GUI checks whether a
  scanner command is available before starting it. The helpers use nlohmann/json for
  requests. Windows tests cover request decoding and the helper protocol.
* **Insert after selected page:** each new scan is inserted after the previous one and renamed
  `<anchor name>_<scan name>.tif`. **Replace selected page:** the next scan takes
  the place of the selected page(s), its settings and output files are dropped, and the old
  image is moved to a folder `replaced`.
* Scans arriving during batch processing or an export are added afterwards. Scans without DPI
  are added and counted; their DPI can be set with *Tools > Fix DPI of All Images*.

## Image import

* **TIFF reading reworked:** tiled TIFF files, floating point, signed integer and 32-bit images
  are supported; palette colors of big-endian TIFF files are correct; read errors no longer
  yield uninitialized rows; unsupported compressions are rejected at import, naming the
  compression. Alpha handling in TIFFs is fixed.
* **JPEG 2000 import** (`.jp2 .j2k .j2c .jpc .jpf .jpx .jph .jhc`) through OpenJPEG: fast import,
  thumbnails at reduced resolution, multi-threaded decoding, huge images decoded strip by strip.
* Faster thumbnails and metadata reading for JPEG files.
* Fixed a leak in the JPEG metadata reader and a buffer bug in the PNG reader.
* Large color JPEG or PNG scans (more than 256 MB decoded) load again; Qt 6 refused them.
* **Fixed size limit for images:** at most 32767 pixels in width and height and 600 megapixels in
  total (A0 at 600 DPI fits). Larger images, also damaged files that only claim such a size, are
  refused before decoding with a message naming the size, when adding files, in the automatic
  import and when loading a page. JPEG 2000 files are also refused when they have more components
  or far more tiles than an image of their size can use (forged headers made OpenJPEG allocate
  terabytes). An image whose DPI is so low that the processing steps would scale it beyond the
  limit counts as having no DPI: the Fix DPI dialog asks for the right one. The Output step refuses
  a page whose output would be larger, e.g. because of a high output resolution, with "This page
  cannot be processed with the current settings" and what to change.

## Split Pages and page order

* The page type is switched with **Auto / Manual** buttons, as the split line is. The dialog
  behind "Change ..." is now an **Apply to ...** dialog with *Page type*, *Split line position*
  and *Detection method*, all checked by default. The four page layout buttons are redrawn
  (42 x 42 pixels, no text, tooltip names the layout).
* **Page order** (left half first or right half first) is set for the whole project in the new
  group "Page Order" of the *Split Pages* step, with icon buttons. It replaces the menu item
  "Reverse Two-Page Spread Order" and the check box "Right to left layout" of the new project.
  Switching renames the existing output files and thumbnails, so *Output* doesn't generate
  them again. The Default Parameters set the order of new projects (default: left first);
  existing projects keep their own.
* Switching from an image step to a page step selects only the first half of a single selected
  scan.
* Page splitting and previews use the same geometry calculations. A trim set in Import
  is preserved when a scan is split into pages.

## Deskew and Import options

* *Import*: "Rotate" and "Crop scan (trim)" are one panel, **Rotate and Trim**. The trim values
  are named *Top*, *Bottom*, *Left* and *Right* and refer to the rotated view. They are shown in
  the unit of the program settings, converted with the resolution of the image, and saved in
  pixels as before; "Apply to ..." keeps the length on pages of another resolution unless the
  unit is pixels. A rotation of 0 is kept when the project is reopened. The arrow below the
  rotation buttons has a tooltip: it shows where the top edge of the original image points after the rotation.
* *Import*: the new group **Orientation Detection** detects the orientation of chosen pages from
  their text and rotates the pages whose orientation is certain; the others are left as they are
  and named in the summary. Optionally, uncertain pages are rotated like their neighbors or the
  majority of the pages, which also covers scans whose pages alternate between upright and upside
  down (duplex). The idea of this rule follows
  [andriusval's fork of ScanTailor Universal](https://github.com/andriusval/scantailor-universal);
  the code is new.
* *Deskew*: the oblique (shear) correction has **Auto / Manual buttons** like the rotation.
  Switching oblique to *Auto* measures the page; the oblique finder reports no angle when the
  image has too little structure. Dragging a handle makes only its own angle manual. "Apply
  oblique automatically" is a master switch.
* **New automatic oblique angle:** it is taken from the straight text edges (the starts and ends
  of the lines of a column) when at least two of them agree. The former method was almost never
  sure enough on ordinary text, so sheared pages stayed as they were. Pages with "Auto" get a new
  angle when they are measured again; angles set by hand stay. Pages with a single straight edge
  (ragged text in one column), centered text or only a few lines keep 0°.
* **Fixed:** the oblique correction sheared by only half of the measured angle; it now shears by
  the whole angle (manual angles saved by older versions now shear twice as much). The deskew
  "Auto" button no longer loses its highlight.
* **Detection method per page** (*Content* / *Top page edge*) below Auto / Manual, replacing the
  project-wide check box. It is transferred with **Apply to ...** and set for new pages in the
  default parameters. In Auto mode, **Apply to ...** measures every target page on its own.
  The project stores the method per page; the project-wide setting is still written.

## Select Content

* **"Ignore page box during detection"**: the content is detected independently of the page
  box (the content box is still clipped to it), so text touching the page box is not removed
  with the border. Adopted from ScanTailor Advanced pull request #182. Each page keeps this
  setting, like "Fill factor" and "Border tolerance" (see below).
* "Page Box" and "Content Box" are one panel, **Page and Content Box**. The mode "Off" replaces
  "Disable". The mode buttons act when checked, not when pressed.
* **Apply to ...** keeps OK disabled while neither "Page box" nor "Content box" is ticked, as
  *Rotate and Trim* and *Deskew and Oblique* already did. Before, such an OK applied nothing
  but still made the chosen pages be processed again.
* Fixed several content detection and box editing bugs. Settings for the detection and the
  BlurDiv-based detection are described under the adopted features below.

## Output

* **Split output with "Original background"** (paper of the text areas kept as scanned, under
  crisp black text; written to `out/original_background`) works now. Fixed: a crash with
  dewarping off, darkened pictures with black blobs, and the paper tone being lost by the
  fill zone step.
* **New option "Grayscale output"** (output options and default parameters) for *Color /
  Grayscale* and *Mixed* mode: much smaller files. ([upstream #179](https://github.com/ScanTailor-Advanced/scantailor-advanced/issues/179))
* **Fixed a crash on mixed pages without content box**; such pages come out white.
  ([upstream #172](https://github.com/ScanTailor-Advanced/scantailor-advanced/issues/172))
* **TIFF compression** moved from the settings to the panel **TIFF Compression** with a part for
  each kind of page: *Color and Grayscale* (None, LZW, Deflate, LZMA, JPEG and its quality),
  *Posterized Pages* (None, LZW, Deflate, LZMA) and *Black and White* (None, LZW, Deflate, LZMA,
  CCITT G4). The options apply to the whole project. After a change, its output is created
  again. LZMA gives the smallest lossless files but is slow. Smaller files without a
  setting: horizontal predictor for LZW, Deflate and LZMA, 4 bits per pixel for posterized
  pages with up to 16 colors, YCbCr for color JPEG. The *Output* step shows the stored file, so
  JPEG losses are visible at once. Fixed: posterized pages couldn't be written with JPEG.
* **New filter "Remove color noise"** under *Output* -> "Enhancement" (first filter, also in the
  default parameters): turns weak colors, such as single red, green or blue pixels on gray paper,
  neutral gray (*Radius*, *Gray limit*) and keeps strong colors and the brightness.
* **Faster enhancement filters** (all processor cores, same results). With dewarping, they now
  work on the dewarped page in output resolution, as without dewarping.
* **New option "Even out letter widths"** under "Dewarping" (off by default, also in the default
  parameters): corrects letters that come out too narrow near the spine and too wide further
  away, by measuring stem widths of the dewarped page. Pages with too little text or deviations
  below 3 % are left alone. The correction is stored with the distortion model; dewarping
  takes about twice as long.
* **Dewarping:** automatic models that make the text lines horizontal are preferred (paper
  edges not parallel to the text no longer win); an endless loop for short text lines, a
  RANSAC bias of the content bounds and zones off by up to a pixel on dewarped pages are fixed.
  Changing the output resolution no longer turns automatic dewarping off, and the filling color
  "Black" is no longer ignored with dewarping. Automatic dewarping is no longer misled by page
  numbers or indented text, and leaves a page undewarped when it finds too few text lines to
  rely on.
* New dewarping method **Trapezoid** for scans of flat pages, which takes the lines of text as
  straight. The dewarping panel now has a check box and a list of methods, and tells when a page
  was left undewarped. Text with ragged line ends (ragged right, verse) no longer pulls an edge
  askew: *Auto* and *Trapezoid* take an edge of the text only from line ends that at least half
  of the lines share, and *Trapezoid* keeps both edges vertical when it can tell only one.
  *Auto* no longer brings a curvature into a flat page: it bends a page only if its text lines
  are bent, and otherwise dewarps it like *Trapezoid* (a flat page with fewer than eight usable
  lines is left as it is). Lines of justified text, which reach both edges of the text, are no
  longer lost when they are traced, so *Trapezoid* and *Auto* no longer leave clean pages
  undewarped for too few lines.
* Dewarping straightens slightly bent pages more exactly: with a bend below 1 % of the page
  height, the lines in the middle of the page kept most of their bend. This concerns every
  dewarping with curves (*Auto* on bent pages, *Manual*, *Marginal*).
* *Auto* straightens text lines that run together towards the spine, as on scans of a thick
  book: the page is otherwise flat, and the lines bend only over the last part of their length.
  The bend is taken from all lines that reach from edge to edge, and only if they agree on it;
  *Trapezoid* keeps taking the lines as straight.
* **Output cleanup:** removing pages, replacing a scan or switching a page between one and two
  pages deletes the output files in all folders (`foreground`, `background`,
  `original_background`, caches) together with their thumbnails.
* **New despeckling** (output, content detection, the content mask of the content and margins
  steps, and the detection of white text on black): sizes in millimeters, exact gaps between
  specks and text, and specks next to letters judged by their place in the line of text (on the
  baseline, above a letter and so on). Dot leaders, i-dots, umlauts, commas and hyphens stay far
  more often, more dust, specks next to letters and dirt at the page edges go. Results of existing
  projects change; the stored slider values stay valid. Fixed: the "second chance" for specks
  cut off from text by others never worked.
* Fixed options overwritten by the display, a stale dewarping mode and stale thumbnails.
* **Wiener denoiser** has a check box and its own heading "Enhancement". The sliders *Depth
  perception* and *Despeckle* show their value above them; *Depth perception* is part of the
  **Dewarping** panel.
* The output resolution and the dewarping mode (with "Post deskew") apply to the current page
  at once; "Change ..." became **Apply to ...**.

## Options panels, dialogs and windows

* **Menu bar:** *Project* (formerly "File", with "Exit ScanTailor OCR" so it isn't mistaken for
  "Close Project"), *Tools* (Fix DPI, Relink), *Settings* (Program Settings, Default Parameters)
  and *Help*. The **Program Settings** (formerly "Settings") have the tabs *General* (language
  and units, project, editing), *Appearance* (colors, thumbnails, deviation) and *Performance*;
  the units moved there from the submenu *Tools > Units*. The thumbnail buttons follow a change
  made there at once.
* **One layout for all steps:** each panel holds what its **Apply to ...** button applies;
  parts are divided by bold headings, **Apply to ...** is the last line, and check boxes,
  fields and dependent settings are aligned the same way everywhere, also in the default
  parameters. Settings that don't apply are grayed out instead of hidden, except the parameter
  containers of the disabled enhancement filters in *Output* (so only active filters take space).
  Panels are at least 320 pixels wide. All "apply to other pages" dialogs offer the same seven page
  choices.
* Merged or renamed panels: *Rotate and Trim*, *Deskew and Oblique*, *Page and Content Box*,
  *Source Resolution* (new, in *Margins*), *Output Size* (in *Margins*), *Output Resolution*,
  *Content* (formerly "Processing"; "Dark content on a light background"). In *Output*, the
  headings are "General", "Enhancement", "Filling", "Threshold", "Color Operations" and "Picture
  Zones"; "Equalize illumination (B&W)" and "(Color)" are one check box. In *Margins*,
  "Match size to all pages" is gone (it equals **Apply to ...** with all pages).
* Resolution fields accept 300, 400, 600 and 1200 dpi from a list or any typed value.
  Replacing an image file with one of a different pixel size takes over its resolution when
  plausible.
* Many new tooltips; panel titles, headings and menu entries in title case, "..." always after
  a space, "Folder" instead of "directory". All UI texts and the German translation were
  reviewed for consistent names. One space after each sentence.
* **Default Parameters dialog:** each tab is laid out like the options panel of its step. New in
  the dialog: Wiener denoiser, "Fill outside page box", the threshold methods Fox and Window,
  and Delta for Sauvola and Wolf. The window opens large enough to show every tab without
  scrolling, except *Output*. Fixed: wrong settings shown for Bradley, Grad, EdgePlus, BlurDiv
  and EdgeDiv; the Wolf upper bound not saved; the deskew angle limited to 0 to 99.99; profile
  names are checked before saving. The tab *Export* holds the formats, the text recognition and
  the PDF compression, *Output* the TIFF compression, *Deskew* the white on black detection (moved from
  the settings). The profile "Custom" is kept like a saved profile; OK with unsaved changes to a
  profile asks whether to save them in the profile. The fixed profiles "Default" and "Minimal"
  say "Read-only profile" in place of Save and Delete; their settings stay readable but can't be
  changed, and a click on one makes the hint blink.
* **1.2.6:** **Insert Before** and **Insert After** use the Qt file dialog to hide
  images already in the project. Typing a file name directly can no longer add the same
  image twice. If a selection contains both existing and new images, only the new ones
  are inserted.
* **Fix DPI of All Images** and **relinking** (opened when images of the project are missing)
  use folder trees:
  * *Fix DPI*: one tree of folders and images with their resolution and traffic light icons
    (red: undefined, yellow: implausible, green: fine), a filter "Show only pages that need
    fixing", multiple selection with Ctrl and Shift, and "Apply to selection".
  * *Relinking*: an editable **Output Folder** path with "Browse ..." and a tree of the image
    folders with "n of m missing", "Show missing only", an editable path field and "Locate ...".
    When a project has only a single folder, duplicate counters on the folder row are omitted.
    Changes apply at once; a relinking that would merge several files into one is rejected.
    Earlier relinkings are kept; case-only path differences and drive roots are handled.
  * **1.2.6:** The relinking tree now shows the full root folder for files directly
    under `/` or a drive root such as `C:\`. Files without a folder prefix keep their
    names and appear under `.` for individual relinking.
  * If the output folder is missing, it is created again when the images are all in place.
* **Zone editors:** the selection mode for new zones (polygon, lasso, rectangle) is a button in
  the status bar; keys Z, X and C still work, and the mode is kept across restarts. The hints
  explain each mode. ([upstream #15](https://github.com/ScanTailor-Advanced/scantailor-advanced/issues/15))
* **Thumbnails and page selection:** selected thumbnails have a blue border, the current page a
  stronger fill. The context menu has a submenu "Select" to select pages by pattern (all, this
  and following, odd, even, every other). "Every other selected page" works the same in all
  steps, and "Apply to ..." windows open with "Selected pages" when several pages are selected.
* **Start page:** widened card with app icon and subtitle, accent-framed *New Project ...*
  button instead of links, recent projects listed under a heading on a line, with their folder
  below and the full path as tooltip.
* **Light, Dark and System color schemes:** each state of a button has one mark: a background of
  its own under the mouse, a darker one while pressed, and a 2 px text-color border (without
  layout shift) when checked, while primary actions (*New Project ...*, *Scan*, *Detect ...*,
  *Export*) carry a 2 px accent border. Checked/indeterminate check boxes and checked radio
  buttons render unfilled with a text-color mark across all themes. Keyboard focus is a dashed accent frame just inside the border, shown only when
  the focus was moved by keyboard. Mode icons soften white paper fills in dark schemes, group box
  and dock titles are bold and centered across all themes, and the native Windows 11 dark theme
  uses stronger surface contrast, WinUI-style export cards, visible derived borders and menu/status
  bar dividers. The title bars of the windows follow the scheme.
* **Dialogs & controls:** compact *Default Parameters*, *About*, and *Project Files* layouts
  (progress bar aligned directly under the left file list; left-accent callout for read-only
  profiles); status bar: file names up to 50 characters, and the image size is followed by its
  resolution, so a wrong source DPI is visible in every step. Number fields are sized from a
  sample value. Pixmaps (batch animation, thumbnails, PDF page icons) are sharp on scaled
  screens. The native color scheme on Windows 11 places number field arrows above each other.
* Length fields in pixels (content and page boxes, margins, output size, Default Parameters) show
  and take whole pixels.
* Default Parameters show profiles in the unit of the Program Settings, except that a profile in
  pixels stays in pixels and, with the Program Settings in pixels, a profile keeps its own unit; switching to Custom
  converts the values instead of reinterpreting them.
* Lists, number fields and sliders change by the mouse wheel only after they were clicked;
  otherwise the wheel scrolls the panel, so scrolling no longer changes settings by accident.
* Profile and page editors share controls for rotation, splitting, deskew, content
  detection, margins, binarization and output filters. Profile alignment is restored
  when switching between scaling and disabled alignment. Editing one layout dimension
  preserves the others. The filter dialogs share the page selection controls used to
  apply settings to multiple pages.
* Thumbnail scrolling callbacks are disconnected before the scene is destroyed.

## Error reporting and fixes

* When images can't be loaded or output files can't be written, the reason is shown in one
  collected, non-modal message. An unexpected error while processing a page shows the error on
  the page instead of ending the program, and batch processing continues. Output TIFF files are
  checked for complete writing. Malformed values in project files no longer black out a page.
  An output resolution below 72 DPI or a window size below 3 pixels in a project file (or in a
  saved profile) is replaced by the default (600 DPI, 200 pixels), as the options panel allows
  no smaller values.
* Fixed: the "Sensitivity" of rectangular picture zones measured the left and right edges against
  the width instead of the height, so wide pictures were never trimmed at the sides. Automatic
  picture zones of existing projects can change when their output is created again.
* **Loss of changes on close fixed:** a change that kept the file size (e.g. a skew angle of 0.50
  to 0.75) closed the project without asking, and "Save" closed the project even when saving
  failed or was canceled. Fixed page insertion next to split scans, the order of several
  inserted files, a crash in "Go to Page" without pages, and thumbnails left stale after a
  canceled task.
* Natural file name sorting compares numbers digit by digit (long numbers such as time stamps)
  and the separators. **This can change page order in projects with inconsistent file naming.**
* Fixed: thumbnails stale with paths over 260 characters on Windows (also when saving the
  project), a changed source DPI having no effect until another step was chosen, *Fix DPI of
  All Images* losing changes and giving pages of a multi-page TIFF the wrong resolution, drag
  handles not reacting after Alt+Tab, round radio buttons at all font sizes, thumbnail list
  position after re-sorting, auto-save after page list changes.
* **1.2.6:** Savitzky-Golay smoothing now rounds products before adding them
  on GCC and Clang builds. This prevents one-level differences in gray values
  when the compiler combines multiplication and addition for some pixels.
* Fixed defects with wrong results or crashes found by static analysis and sanitizers: a
  grayscale measurement reading the wrong image, divisions by zero (Wolf on blank pages, content
  finder, missing DPI), integer overflows on large images, `Scale` underflow and mono histogram
  endianness, uninitialized `BinaryImage` padding/buffers, thread-safety issues with settings,
  profiles and `OrderByDeviationProvider` snapshots, NUL-safe `QFileInfo` path checks, a
  use-after-free finishing a lasso zone, wrong rounding in Savitzky-Golay smoothing, light pixels
  in the Robust method, an endless loop in text line refinement, and fixes in splines, the Hough
  transform and the image scaling and palette functions.
* **1.2.6:** Batch processing skips decoding scans when cached results are up to date and
  limits the number of pages processed at once based on available memory. Binarization,
  despeckling and scaling run faster. Caching output images speeds up switching between pages.
* **Faster batch processing:** in batch mode, redundant cached output TIFF decoding and post-write
  reloading are skipped, and the worker pool is refilled before GUI thumbnail/widget updates.
* Fixed: the Gaussian blur lost its precision from a blur radius of about 30 pixels and gave
  wrong results from about 75. The Robust binarization blurs with half its window size, so it
  was affected with its default window of 200; its output can change when created again. Above
  a window of 2000 the blur no longer grows.
* Fixed: a very large binarization window no longer turns dark print white on large pages.
* Fixed: a memory error (reading and writing past an image) in automatic dewarping at the last
  row of some pages.
* Fixed: the result of *Auto* and *Trapezoid* dewarping no longer depends on *Fill margins*;
  *Auto* no longer stands only one edge of the text upright; *Even out letter widths* leaves a
  page reported as not dewarped alone, and a changed resolution leaves such a page on its method.
* Fixed: the Default Parameters showed the start angle of *Deskew* with the opposite sign of the
  Deskew panel. Saved profiles keep their meaning: a start angle saved as 2° now appears as −2°
  and works as before. Their Sauvola and Wolf window starts at 3 px like the Output step's (a
  profile with 3 or 4 became 5 when the dialog was confirmed).
* Values in damaged or hand-edited project files and profiles are kept within what the program
  handles: trims within the image, skew and oblique angles within the panel's 45° and 5° (NaN
  becomes 0, also for the start angle of a profile), margins up to 9999 mm, target sizes up to
  99999 mm, coordinates up to 10⁷ (NaN and infinity become 0), and a posterization level outside
  2 to 255 becomes 4. Filter radii above their field and binarization deltas and strengths far
  outside it give the default. A stored split line that leaves a page no area is found again on the image
  instead of failing in *Output*. If a damaged project file stores a two-page outline with
  missing corners or no area, *Split Pages* finds the split line again and keeps both pages.
* **Security hardening:** opening a project that references network (UNC) paths warns first (GUI
  confirmation and CLI stderr warning); project files, `--apply` JSON inputs and profiles enforce
  size limits, and profile names and project `<file name>` attributes reject traversal and
  reserved device names. Symlinks are ignored during folder enumeration, watched-folder replacement
  and OCR language discovery; OCR downloads enforce HTTPS/GitHub origins, redirect checks, size
  caps and symlink-safe targets; ALTO exports respect POSIX `umask`. Hardened TIFF/JP2/Qt image
  loading, contact-sheet sizing, integer overflow/OOM handling across filters/export/dewarping,
  project locking (`MainWindow` and CLI `--save-as`), Windows `qt.conf` plugin pinning, and the
  MCP server (authoritative `--allow-root`, UNC/XML path confinement, Windows `PATH` lookup,
  cancel escalation and job timeouts).

## Command line tool and batch processing

* **1.2.6:** With `--export-only`, the CLI now protects the project's cache and
  split output folders from JSON reports as well as export files. It rejects a
  conflicting `--report-file` before writing any export files.
* **1.2.6:** The command line tool reports unexpected exceptions on standard error
  and exits with code 7. Existing exit codes keep their meanings.
* **New command line tool `scantailor-ocr-cli`**, in the Windows ZIP and the Linux packages.
  `scantailor-ocr-cli <project>` processes the pages of a project as the batch processing does
  and saves the project; `scantailor-ocr-cli <folder>` first creates the project of an image
  folder, as the app's Project Files dialog does, and then processes it. The help lists the
  options in the order of a run: creating the project, steps, export, the whole run. The
  messages use the language of the app. The switch `--export` of earlier versions is gone (use
  `--last-step export`), as is the option `--pdf <file>` of versions 1.0.11 and 1.0.12.
* **Creating a project from a folder:** the tool takes the images of the folder itself (not of
  subfolders, not hidden files), sorted as in the app (`9.png` before `010.png`); other files are
  passed over and counted. Files that can't be read or are only partly readable, and a folder
  without images, are refused, with all such files listed. `--profile <name|file.stp>` gives the
  start values and the page order (`Default`, `Minimal`, `Custom` or a saved profile; `Source` is
  taken as the old name of `Minimal`); without it, the profile set in the app is used. The tool
  names the profile it used and refuses one it can't read. `--dpi <n|HxV>` sets the resolution
  of all images in folder mode; `--dpi-fix <n|HxV>` sets the resolution only of the images the
  app's Fix DPI dialog marks, and works in both folder mode and existing-project mode. Without
  either, images without a usable resolution are refused and doubtful ones listed as a warning. The
  project file is `<folder>/<folder name>.ScanTailor` or `--project-file <file>`, the output
  `<folder>/out` or `--output-folder <folder>`. An existing project file is refused, with the call
  that processes it.
* **Steps, editing, inspection, export and the whole run:** `--first-step <step>`
  starts an existing-project run at `fix-orientation`, `split-pages`, `deskew`, `select-content`,
  `margins` or `output`, skipping earlier passes. `--last-step <step>` ends the run at one of those
  steps or `export` (`output` is the default). `--pages <spec>` limits processing, export,
  `--project-info` or previews to selected pages (1-based indices/ranges like `1,3-5` and/or
  filenames like `IMG_0012.jpg` or `IMG_0012.jpg:L`). `--apply <file|->` reads a `schemaVersion: 1`
  JSON edit file (or `-` from standard input) with `project`, `defaults`, `imageEdits` and `edits`
  and applies those settings before processing. `--save-as <file>` saves an existing project to a
  new `.ScanTailor` path without changing the source project file; `--no-save` runs without saving
  the project file or regular output files (with `--last-step output`, `--output-folder` sends probe
  outputs elsewhere). `--insert-image <file>` (repeatable, with optional `--insert-before` /
  `--insert-after <image>`) and `--remove-pages <spec>` add images or remove pages in an existing
  project before processing.
  `--color-mode-detect` (works in both folder and project mode; requires `--last-step margins` or
  later and not `--first-step output`) detects the color mode of pages after *Margins*, as Detect
  Color Mode in the app does, so the output already uses it; `--color-detect-min-color <0..1>`,
  `--color-detect-picture-zones <true|false>` and `--color-detect-min-picture <0.01..0.95>` override
  the program-wide detection settings for that run. `--orientation-detect=pages|book` (works in
  both folder and project mode before the first step; cannot follow `--first-step` after
  `fix-orientation`) detects orientation before the first step, as Orientation Detection in the
  app does; `book` also rotates uncertain pages like their neighbors or the majority.
  `--export-folder <folder>`, `--export-name <name>` and `--export-formats <list>` (e.g.
  `pdf,txt,alto`) lead the run to the export, which `--last-step export` does with the settings
  of the project alone; what isn't given comes from the project: next to the project file, named
  like it, in the ticked formats. The export folder is created when needed, and the files are
  named before processing. `--threads <n>` limits this run without changing the setting of the
  app. `--deskew-deviation <coef,threshold>`, `--content-deviation <coef,threshold>` and
  `--margins-deviation <coef,threshold>` override the thresholds used for report triage flags.
  `--report-file <file.json>` writes a report of the run (`mode`, `projectFile`, `profile`,
  `lastStep`, `exitCode`, `canceled`, `saved`, `deviationThresholds`, plus `aggregateSizeChanged` and
  `defaultsShadowedPages` when applicable; for each page its file, resolution and `dpiSource`
  (`"command-line"`, `"apply"` or `"file"`), color mode and whether it was detected, its orientation
  and, with `--orientation-detect`, how it was found, output file, `status` (`"ok"`, `"failed"` or
  `"skipped"`), why it failed, and per-page `metrics` including per-step and overall `deviant`
  triage flags; the exported files and the files passed over). The schema is versioned
  (`schemaVersion`) and its keys aren't translated. The report is written for every run that gets
  to processing, also when pages failed or the run was canceled. `--progress-json` writes the
  progress as JSON lines on the standard output, one per page of each pass, with the export and the
  end of the run; all other text then goes to the standard error.
  `--profile-list` lists the profiles `--profile` takes and the one a run without it uses;
  `--project-info` (also accepting `--pages`) reports `outputFolder`, `project`, `defaults`,
  `images` and per-page settings without processing or creating anything. Both write JSON on the
  standard output. `--render-preview <folder>` (with `--preview-step`, `--preview-size`,
  `--no-overlay`, `--pages`) renders scaled PNG previews and prints a JSON manifest;
  `--render-contact-sheet <file>` (with `--contact-cols`, `--preview-step`, `--preview-size`,
  `--no-overlay`, `--pages`) renders a multi-page contact-sheet PNG grid and prints a JSON
  manifest. `--relink` (with `--relink-prefix <old=new>`, `--output-folder`, `--save-as`,
  `--no-save`) relinks moved image files and/or updates the output folder headlessly and prints a
  JSON summary.
* **Checks, locking, canceling and exit codes:** invalid option combinations—such as options for a
  step the run doesn't reach, folder-creation options (`--profile`, `--dpi`, `--project-file`,
  writing `--output-folder`) with an existing project, `--first-step` in folder mode or after
  `--last-step`, `--color-detect-*` without `--color-mode-detect`, `--orientation-detect` with
  `--first-step` after `fix-orientation`, `--save-as` in folder mode or with `--no-save`,
  `--no-save` with `--last-step export` (or `output` without `--output-folder`), or an unknown
  method/step—are command line errors. Everything that can be checked is checked before processing,
  so a long run isn't lost at its end: the project file and the report must be writable, the export
  and output folders writable or possible to create, and the OCR languages the export needs
  installed. A refused run creates no folder. The tool refuses what the app would ask about:
  projects of older versions, images without DPI (unless repaired with `--dpi-fix` or `--apply`),
  projects whose output folder or images are missing (use `--relink` to relink headlessly), and OCR
  languages that aren't installed (it downloads nothing). It also refuses wrong export options, an
  invalid name and an export that would replace the project file, one of its images or a folder
  holding them. Writing runs and the GUI share an advisory lockfile (`<project>.ScanTailor.lock`)
  so they do not overwrite each other; a locked project exits with code 6 (`PROJECT_LOCKED`). Ctrl+C
  starts no further page and lets those already running finish; the pages done keep their output,
  and the project is saved with them. A second Ctrl+C no longer ends the command line tool at once.
  On Windows, Ctrl+Break cancels the same way, so another program can stop the tool cleanly. Exit
  codes: 0 done, 1 wrong command line, 2 input unusable (project, folder, profile, resolution, OCR
  languages) or project not saved, 3 pages failed at the last step, 4 export failed, 5 canceled, 6
  project locked by another process.
* The command line tool processes several pages at once, as many as set under "Processor
  threads" in the settings; with 8 threads about five times as fast as one page after the other,
  with the same output. Memory use grows with the number of pages at once.
* An MCP server (`tools/mcp`) lets an agent drive the command line tool inside allowed folders via
  11 tools: `profile_list`, `project_info`, `project_diff`, `run_start`, `run_status`,
  `run_cancel`, `project_apply_edits`, `project_modify_pages`, `page_preview`,
  `contact_sheet_preview` and `project_relink`. Ideas for the CLI inspection, preview and editing
  workflow and the MCP server were inspired by `andriusval/scantailor-universal` (including
  `tools/st-mcp`) and `andriusval/scantailor-advanced`.
* **1.2.6:** The MCP server now exposes 12 tools (adding `export_status` and `export_only`,
  and removing `project_apply_edits` without an alias). Existing clients should migrate
  `project_apply_edits(project=..., ...)` calls to `run_start(project=..., ...)` using the same
  `edits`, `image_edits`, `defaults`, `project_settings`, `pages`, `first_step`, `last_step`,
  `save_project`, `save_as`, `output_folder`, `dpi_fix`, and `threads` arguments.
* At the end of batch processing, the system beep sounds when the alarm command doesn't start,
  e.g. on Linux without SoX, whose `play` is the default there; before, it stayed silent.
* Batch processing no longer prepares the view of each page it passes (downscaled images, the
  content mask, the despeckle view of *Output*); it only updates the thumbnails, which saves time
  and memory per page.

## Adopted from ScanTailor Experimental

Ideas and fixes taken over from
[ScanTailor Experimental](https://github.com/ImageProcessing-ElectronicPublications/scantailor-experimental),
a separate fork of the original ScanTailor. Its code is structured differently, so most were
reimplemented rather than copied.

* **Scaling pages to the output size** in *Margins* (there: "match size mode"). The panel
  **Output Size**: *This Page* has "Match size" with **Off**, **Fill with margins** (as before)
  or **Scale** (content enlarged or reduced, margins keep their size in millimeters) and its own
  **Apply to ...**; *All Pages* shows the common size, an "Own target size" kept in the project
  and the limits "Enlarge to at most" and "Reduce to at most". Only the content is scaled,
  before binarization. Projects not using it give the same output as before. There is no
  separate scaling of width and height.
* **New filter "Even out background"** (there: "Subtract background") under *Output* ->
  "Enhancement": evens out stains, uneven yellowing and shadows near the spine (*Strength*,
  *Radius*). New: **"Make paper white"** divides each color channel by its own background,
  which removes a color cast.
* **New filters "KNN denoiser" and "Sharpen"** under "Enhancement", each with *Strength* and
  *Radius*. The filters run in the panel order: even out background, KNN denoiser, Wiener
  denoiser, sharpen. In color they work on the brightness.
* **Five new binarization methods** (under *Output* -> "Black and white"): **Gatos**, **Nick**,
  **Singh**, **Robust** and **MultiScale**; their code is taken over unchanged. Every method has
  a tooltip saying what it suits. The other methods were compared on sample pages and left out,
  as they hardly differed.
* **Settings for all methods:** **"Colored"** darkens colored pixels before the conversion so
  colored text comes out black; new: negative values lighten them, so colored stamps or
  highlighter marks disappear. **"Bounds"** (pixels darker or lighter always black or white)
  now apply to every method. Otsu shows a "Delta" field instead of its slider.
* **K-means for colored text** under "Color Operations": the list "Reduce colors" (None,
  Posterize, **K-means**) replaces the check box "Posterize". K-means finds the best "Colors"
  (2 to 16) in CIE Lab space, optionally with "Fixed black"; each letter gets one color per
  segment of the color segmentation, larger areas such as pictures keep their shading. Own,
  shorter and faster code.
* **Double-click shows the whole page again** in the image views, except *Select Content* and
  *Margins*.
* **The automatic content detection** in *Select Content* binarizes with BlurDiv instead of
  Wolf, so shadows at the spine and yellowed edges are less often taken for content.
* **Deliberately not adopted:**
  * "unPaper" and "Balance": "Make paper white" and the denoisers do this better.
  * The "horizontal barreling" correction of the dewarping: on synthetic and real test pages it
    brought no measurable improvement.

## Adopted from ScanTailor Spectre

Ideas and fixes taken over from
[ScanTailor Spectre](https://github.com/abandoned-industries/scantailor-spectre), a macOS fork of
ScanTailor Advanced.

* **Settings for the automatic content box detection** in *Select Content* (for art books and
  photo pages, also in the default parameters): "Fill factor" and "Border tolerance". Each page
  keeps its own; pages start with those of the default parameters, and **Apply to ...** with the
  content box takes them to other pages. Pages of older projects are not detected again because
  of this; they take the start values at their next detection. The defaults give the detection
  as before. The additional detection of photo plates relies on a macOS-only image analysis
  library and was not adopted.
* **Color mode detection** in *Output*: the color mode is chosen with three picture buttons
  instead of a list. The new group "Color Mode Detection" detects the color mode of chosen
  pages without creating output files. It was extended with "Color from" (a page counts as
  color only if enough of it is colored outside pictures), a rule that color only in pictures
  makes the page Mixed, and "Also look for grayscale pictures" with "Pictures from". The
  thumbnails of *Output* can be ordered by color mode.
* **Photo adjustments** in *Output*: the group "Photo Adjustments" after "Dewarping" has
  sliders for *Temperature*, *Tint*, *Exposure*, *Contrast*, *Highlights*, *Shadows*, *Whites*
  and *Blacks*. Unlike ScanTailor Spectre, they are applied to the finished output, so black
  and white text, picture detection and OCR stay as they were: Color / Grayscale changes the
  whole page, Mixed only the picture zones, Black and White is not affected. The values are
  saved per page and have their own "Apply to ...". Positive *Highlights* make bright parts
  brighter (ScanTailor Spectre does the opposite). The automatic suggestion was not adopted.
* **Split line along the spine** in *Split Pages* (also in the default parameters): the group
  "Split Line" has a "Method". "Edges" takes the vertical line closest to the center, as before,
  which can be the edge of a photo or a text column. "Spine line" looks for the spine as a thin
  line that is darker than both sides of it over the whole height of the page, also slightly
  tilted; if it finds none, "Edges" is used. "Spine line" is the default for new pages, and
  pages of older projects keep "Edges". The method is saved per page and is carried over by
  "Apply to ...". The approach follows the spine darkness search of ScanTailor Spectre, but
  the line has to show over the whole page height; the detection based on a macOS-only image
  analysis library was not adopted.
* **Seed fill propagates completely** (picture detection, background estimation, despeckling),
  and a wrong row stride in the 8-connected fill is fixed.
* **Faster grayscale conversion and histograms** of 32-bit color images with identical output.

## Processing and project architecture

* `ProjectSession` handles project lifecycle, relinking and page changes for the GUI
  and CLI. `WorkspaceState` tracks the open project and its processing and import state.
  Separate controllers handle automatic import, page operations, processing and export.
* `StageSequence` coordinates the six filters and their cache queries. `PageProcessor`
  runs the processing steps in order. These replace the old chains of processing and
  cache tasks. Tests compare page geometry from regular processing and cache queries.
* Project reports and JSON edits share field definitions and enum spellings.
  The CLI resolves selectors and validates edits against the prepared page layout
  before committing the changes.
* The Output filter keeps settings and cached results in a single record per page.
  `OutputRenderPlan` supplies the rendering and cache checks. `OutputGenerator` receives
  the values it needs independently of the project settings store and page identity.
  Loading existing output, writing layers and recording cache metadata are separate
  from image generation.
* Export uses a shared page model for order, selection and thumbnails. Page preparation,
  output paths and export coordination are separate, with common checks for output
  collisions. The GUI and CLI share page processing and export code.

## Build and tests

How to build, test and check the code is described in [BUILDING.md](BUILDING.md),
[TESTING.md](TESTING.md) and [scripts/README.md](scripts/README.md); this section only lists
what changed.

* **1.2.6:** Building from source now requires Qt 6.8 or later on all platforms.
* The project requires CMake 3.24 or newer and a C++20 compiler as of 1.2.6. Windows builds
  use MSVC and vcpkg using the Ninja generator. CMake checks which compression schemes libtiff supports.
  The `update_translations` target works with Qt 6 again. Tesseract is required; there is no
  build without text recognition.
* **1.2.6:** The Linux .deb and AppImage now target Ubuntu 26.04 LTS and require
  glibc 2.43. On Ubuntu 24.04, [build from source with a newer Qt](BUILDING.md#linux-debian--ubuntu).
* Packages: a portable Windows ZIP (made by `scripts\release\package-windows.ps1`), a .deb and
  an AppImage, all with OCR. The AppImage is named after the version like the other two, without
  the "v" of the tag (`scantailor-ocr-<version>-x86_64.AppImage`). The Flatpak, the MXE cross-build
  script, RPM packaging and upstream's second workflow were removed.
* All packages include the license texts of the parts under the Apache License 2.0 and of the
  bundled libraries, and say where the source code of Qt is; the About window names these parts.
* The release workflow packages Windows and Linux builds and verifies the shipped OCR
  languages against SHA-256 hashes. The Windows build uses `scripts\release\fetch-dtwain.ps1`
  and `fetch-nlohmann-json.ps1`. The DTWAIN script checks the extracted headers individually
  so changes to the archive container do not invalidate identical files.
* CI builds and tests the application and MCP server on Ubuntu and Windows. The lint
  workflow checks changed C++ files with clang-format 22.1.3 and the MCP server with
  Ruff. CodeQL covers C++ and Python. The manual macOS workflow uses the `xcode-27`
  Apple Silicon runner for a Release build with extra warnings and a separate
  RelWithDebInfo build with ASan and UBSan.
* [Setup](scripts/README.md), [analysis](scripts/analysis/README.md) and
  [overview](scripts/overview/README.md) have separate PowerShell menus. Their entries
  show available options and use the same numbers as their logs. Analysis combines
  Windows checks (01–11) and WSL checks (12–16) and can merge findings into CSV and
  Markdown. The overview menu runs graphify, clang-uml and CMake dependency graphs.
* `scripts\analysis\windows\output-regression.ps1` renders a project or a page subset
  in a fresh directory and compares TIFF hashes and output settings with a reference.
* MSVC fuzz builds embed debug information in RelWithDebInfo to avoid the C1902
  program database error. GCC compatibility fixes cover settings descriptors and
  the shared dialog for applying filter settings.
* **Fuzzing:** `-DBUILD_FUZZERS=ON` builds libFuzzer targets for the image readers, project and
  profile files, image encoders, CLI/page-spec parsers, the edit applier, the preview renderer,
  differential `imageproc` checks, the processing of a page, the Output step and the PDF export. The
  fixes above for damaged project files, the posterization level and dewarping came from it.
* Developer tools (`-DBUILD_DEV_TOOLS=ON`) measure binarization, color mode detection, split
  line, oblique detection, despeckling and automatic dewarping (`dewarp_compare`). The copy of ScanTailor Experimental code that
  `binarization_compare` compares with is in `src/tools/binarization_compare/experimental`.
* New tests for the image readers, the TIFF writer, `BinaryImage`/`Grayscale`/`Scale`/`ReduceThreshold`
  invariants and roundtrips, `TessdataDownloader` offline flows, the export in all formats, the
  Output step, the command line tool, the MCP server (`pytest` + `mypy`), headless Qt dialogs/UI
  interaction (`qt_tests`), and an **end-to-end test** that runs all six steps and the PDF export
  on scans drawn in the test.
* The core loads project settings and profiles without constructing GUI panels.
  The GUI creates the panels on first use. Tests cover profile and project XML
  compatibility, selectors and JSON edits, image processing, cache behavior and
  the GUI's response to project changes.
