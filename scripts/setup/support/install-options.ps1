$vsEditions = @(
    @{ Key = 'community'
       Name = 'Visual Studio Community 2026 (with the editor, about 10 GB)'
       Id = 'Microsoft.VisualStudio.Community'
       Workload = 'Microsoft.VisualStudio.Workload.NativeDesktop'
       SizeGb = 10
       Folder = "$env:ProgramFiles\Microsoft Visual Studio\18\Community" }
    @{ Key = 'buildtools'
       Name = 'Build Tools for Visual Studio 2026 (no editor, about 4 GB)'
       Id = 'Microsoft.VisualStudio.BuildTools'
       Workload = 'Microsoft.VisualStudio.Workload.VCTools'
       SizeGb = 4
       Folder = 'the standard folder of the Visual Studio Installer' }
)

function Read-CheckoutFolder([string]$Question, [string]$Default) {
    while ($true) {
        $folder = Read-Folder $Question $Default
        if ($folder.Length -gt 3) { return $folder }
        if ($Unattended) { throw "The checkout needs a folder of its own, not the drive itself: $folder" }
        Write-Host 'The checkout needs a folder of its own, not the drive itself.' -ForegroundColor Yellow
    }
}

function Read-SoftFloatFolder([string]$EdgPath) {
    $default = Join-Path (Split-Path $EdgPath) 'softfloat'
    while ($true) {
        $folder = Read-CheckoutFolder 'Folder for SoftFloat' $default
        if ($folder -ne $EdgPath) { return $folder }
        if ($Unattended) { throw "SoftFloat needs a folder other than EDG's: $folder" }
        Write-Host "SoftFloat needs a folder other than EDG's." -ForegroundColor Yellow
    }
}
