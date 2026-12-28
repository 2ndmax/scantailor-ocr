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
    @{ Name = 'fuzz_imageproc_extra'; Title = 'SubtractBackground, Posterizer, and ImageCombination'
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

# Asks which targets to run. Returns their numbers (1-based); Enter takes all.
function Read-Targets {
    Write-Host ''
    Write-Host 'Which targets?'
    Write-Host '  0  All targets'
    for ($i = 0; $i -lt $targets.Count; $i++) {
        $t = $targets[$i]
        # What earlier runs left: the inputs found so far, and findings not yet dealt with.
        $dir = "$fuzzDir\$($t.Name)"
        $corpus = if (Test-Path "$dir\corpus") { @(Get-ChildItem "$dir\corpus" -File).Count } else { 0 }
        $findings = if (Test-Path "$dir\findings") { @(Get-ChildItem "$dir\findings" -File).Count } else { 0 }
        $state = if ($corpus) { "corpus $corpus inputs" } else { 'not run yet' }
        if ($findings) { $state += ", $findings findings" }
        Write-Host ("  {0}  {1}: {2}  [{3}]" -f ($i + 1), $t.Name, $t.Title, $state)
    }
    Write-Host '  Q  Quit'
    while ($true) {
        $typed = (Read-Host 'Target(s), e.g. 0 or 2,4 [0]').Trim()
        if ($typed -eq 'q') { return }
        if (-not $typed) { $typed = '0' }
        $numbers = @($typed -split '[,\s]+' | Where-Object { $_ -match '^\d+$' } | ForEach-Object { [int]$_ })
        if ($numbers -contains 0) { return @(1..$targets.Count) }
        if ($numbers.Count -and -not @($numbers | Where-Object { $_ -lt 1 -or $_ -gt $targets.Count }).Count) {
            return @($numbers | Sort-Object -Unique)
        }
        Write-Host "Numbers from 0 to $($targets.Count), separated by commas." -ForegroundColor Yellow
    }
}

# Asks how long each of $Count targets runs. Returns the minutes; Enter takes $defaultMinutes.
function Read-Minutes([int]$Count) {
    Write-Host ''
    Write-Host 'How long per target?'
    for ($i = 0; $i -lt $minuteChoices.Count; $i++) {
        $m = $minuteChoices[$i]
        Write-Host ("  {0}  {1} minutes (about {2} minutes in all)" -f ($i + 1), $m, ($m * $Count))
    }
    Write-Host ("  {0}  Other" -f ($minuteChoices.Count + 1))
    Write-Host '  Q  Quit'
    while ($true) {
        $typed = (Read-Host "Choice [$($minuteChoices.IndexOf($defaultMinutes) + 1)]").Trim()
        if ($typed -eq 'q') { return }
        if (-not $typed) { return $defaultMinutes }
        $n = 0
        if ([int]::TryParse($typed, [ref]$n) -and $n -ge 1 -and $n -le $minuteChoices.Count) { return $minuteChoices[$n - 1] }
        if ($n -eq $minuteChoices.Count + 1) {
            while ($true) {
                $typed = (Read-Host 'Minutes per target (1 to 1440)').Trim()
                if ($typed -eq 'q') { return }
                # The range of -Minutes, which the result is assigned to.
                if ([int]::TryParse($typed, [ref]$n) -and $n -ge 1 -and $n -le 1440) { return $n }
            }
        }
    }
}
