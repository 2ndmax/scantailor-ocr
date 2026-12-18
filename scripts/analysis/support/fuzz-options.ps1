# Some inputs take seconds where the illumination normalization runs: it scales every page to about
# 300 pixels, which the instrumentation slows down. With this, libFuzzer picks slow inputs less
# often, which made fuzz_page_output test ten times as many inputs per minute.
$slowInputs = '-entropic_scale_per_exec_time=1'

# The targets of src/fuzz/CMakeLists.txt with their seeds, dictionary and further options.
$targets = @(
    @{ Name = 'fuzz_image_metadata'; Title = 'image headers (metadata of TIFF, PNG, JPEG, JPEG 2000 ...)'
       Seeds = 'images'; Dict = '' }
    @{ Name = 'fuzz_image_loader'; Title = 'decoding images'; Seeds = 'images'; Dict = '' }
    @{ Name = 'fuzz_project_reader'; Title = 'reading project files'; Seeds = 'project'; Dict = 'project.dict' }
    @{ Name = 'fuzz_filter_params'; Title = 'filter settings in project files'; Seeds = 'filter_params'
       Dict = 'filter_params.dict' }
    @{ Name = 'fuzz_image_processing'; Title = 'processing a page (binarization, despeckling, deskew, split, content, dewarping, color, orientation, photo)'
       Seeds = 'processing'; Dict = ''; Args = $slowInputs }
    @{ Name = 'fuzz_profile_reader'; Title = 'reading profile files (default parameters)'; Seeds = 'profile'
       Dict = 'profile.dict' }
    @{ Name = 'fuzz_page_output'; Title = 'the Output step on a whole page, with plausibility checks'
       Seeds = 'page_output'; Dict = 'page_output.dict'; Args = $slowInputs }
    @{ Name = 'fuzz_project_geometry'; Title = 'the page geometry of a project file (trim, split line, angles, boxes, margins), with plausibility checks'
       Seeds = 'geometry'; Dict = 'geometry.dict' }
    @{ Name = 'fuzz_pdf_export'; Title = 'the PDF export of a page (image compression, text layer, file structure), with plausibility checks'
       Seeds = 'pdf_export'; Dict = '' }
    @{ Name = 'fuzz_project_edit_applier'; Title = 'parsing and applying --apply JSON edit files, with JSON roundtrip checks'
       Seeds = 'edit_applier'; Dict = 'edit_applier.dict' }
    @{ Name = 'fuzz_imageproc_diff'; Title = 'differential imageproc checks (seedFillGray vs slow, padded strides, binary vs gray)'
       Seeds = 'imageproc_diff'; Dict = '' }
    @{ Name = 'fuzz_text_and_relink'; Title = 'OCR text outputs (XML/ALTO escaping), ProjectRelinker, and SmartFilenameOrdering'
       Seeds = 'text_and_relink'; Dict = '' }
    @{ Name = 'fuzz_imageproc_extra'; Title = 'RastLineFinder, SubtractBackground, Posterizer, and ImageCombination'
       Seeds = 'imageproc_extra'; Dict = ''; Args = $slowInputs }
    @{ Name = 'fuzz_image_encoders'; Title = 'PdfImageEncoder (G4, JBIG2, JPEG, JP2, Flate), TIFF roundtrip, and GrayscaleHistogram'
       Seeds = 'image_encoders'; Dict = '' }
    @{ Name = 'fuzz_cli_and_specs'; Title = 'CLI format lists, PageSpec validation/resolution, and TessdataDownloader SHA-1'
       Seeds = 'cli_and_specs'; Dict = 'cli_and_specs.dict' }
    @{ Name = 'fuzz_preview_renderer'; Title = 'PreviewRenderer (step overlays and contact sheets), with plausibility checks'
       Seeds = 'preview_renderer'; Dict = '' }
)

# The choices offered for the time per target, and the one taken with Enter.
$minuteChoices = @(5, 10, 30, 60)
$defaultMinutes = 10
