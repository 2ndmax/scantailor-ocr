<#
.SYNOPSIS
  Setup 20: Register the MCP server in Claude Code, Claude Desktop and/or Antigravity.

.DESCRIPTION
  Registers the ScanTailor OCR MCP server (tools\mcp) in the selected AI clients that are
  installed on this PC. Asks once for the allowed folders (--allow-root), checks that running
  clients are closed before editing their config files, and backs up modified JSON files as
  <file>.<date-time>.bak via scripts\setup\support\mcp-config.py.

    powershell -ExecutionPolicy Bypass -File scripts\setup\tasks\mcp-clients.ps1
    powershell -ExecutionPolicy Bypass -File scripts\setup\tasks\mcp-clients.ps1 -Clients claude-code -AllowRoot D:\scans -Yes

.PARAMETER Clients
  Which clients to configure: 'all' (default), or any combination of 'claude-code',
  'claude-desktop', 'antigravity'.

.PARAMETER AllowRoot
  The folders the server may work in (--allow-root). Without it, existing entries' folders are
  suggested; unattended (-Yes), fails when none are known.

.PARAMETER ClaudeScope
  Claude Code scope: 'user' (all projects, default) or 'local' (one folder only).

.PARAMETER ClaudeFolder
  Project folder for -ClaudeScope local. Default: repository root.

.PARAMETER Cli
  Path to scantailor-ocr-cli.exe, instead of searching SCANTAILOR_OCR_CLI / build\ / PATH.

.PARAMETER LogDir
  Where the log goes. Default: scripts\setup\logs.

.PARAMETER Yes
  Run without asking for confirmation.
#>
param(
    [ValidateSet('all', 'claude-code', 'claude-desktop', 'antigravity')]
    [string[]]$Clients = @('all'),
    [string[]]$AllowRoot = @(),
    [ValidateSet('user', 'local')]
    [string]$ClaudeScope = 'user',
    [string]$ClaudeFolder = '',
    [string]$Cli = '',
    [string]$LogDir = '',
    [switch]$Yes
)
. "$PSScriptRoot\..\..\support\common.ps1"
. "$PSScriptRoot\..\support\setup-common.ps1"
if ($LogDir) { $script:LogDir = $LogDir }
$Unattended = [bool]$Yes
$AssumeYes = [bool]$Yes
$log = Join-Path $script:LogDir '20-mcp-clients.log'
New-Log $log 'setup 20: Register MCP server in AI clients' -KeepPrevious

function Format-FolderPath([string]$Path) {
    $full = [IO.Path]::GetFullPath($Path)
    if ($full.Length -gt 3) { return $full.TrimEnd('\') }
    return $full
}

# Quotes an argument for a cmd command line when it needs it.
function ConvertTo-CmdArg([string]$Text) {
    $escaped = $Text -replace '%', '%%'
    if ($escaped -eq '') { return '""' }
    if ($escaped -notmatch '[\s"&|<>^(),;=]') { return $escaped }
    $escaped = [regex]::Replace($escaped, '(\\*)"', '$1$1\"')
    $escaped = [regex]::Replace($escaped, '(\\+)$', '$1$1')
    return "`"$escaped`""
}

# Waits until no process matching $Filter runs. A client rewrites its config file while it runs
# and would undo the change. Unattended there is no one to close it, so it fails.
function Wait-ClientClosed([string]$Client, [scriptblock]$Filter) {
    while ($true) {
        $running = @(Get-Process -ErrorAction SilentlyContinue | Where-Object $Filter)
        if (-not $running.Count) { return $true }
        Write-Host "$Client is running ($(($running | Select-Object -ExpandProperty Name -Unique) -join ', '))." -ForegroundColor Yellow
        Write-Host 'Close it first; it would overwrite the change when it saves its settings.'
        if ($Unattended -or -not (Read-YesNo 'Closed now? (no: skip)' $true -AlwaysAsk)) { return $false }
    }
}

$script:Roots = $null

function Get-KnownRoots {
    $entries = @((Get-ClaudeCodeEntries) | ForEach-Object { $_.Entry }) +
               @(Get-McpEntry (Get-DesktopConfig) @('mcpServers', $McpServerName)) +
               @(Get-McpEntry (Get-AntigravityConfig) @('mcpServers', $McpServerName))
    return @($entries | Where-Object { $_ } | ForEach-Object { Get-EntryRoots $_ } | Select-Object -Unique)
}

function Get-AllowRoots {
    if ($null -ne $script:Roots) { return $script:Roots }
    $suggested = if ($AllowRoot.Count) { @($AllowRoot) } else { @(Get-KnownRoots) }
    if ($Unattended) {
        if (-not $suggested.Count) { throw 'No allowed folder: pass -AllowRoot.' }
        $chosen = $suggested
    } else {
        Write-Host 'The server only works on files inside the folders you allow (--allow-root): the scans,'
        Write-Host 'the projects and the output. Several folders are separated by ";".'
        while ($true) {
            $typed = (Read-Host "Allowed folders [$($suggested -join ';')]").Trim()
            $chosen = if ($typed) { @($typed -split ';' | ForEach-Object { $_.Trim().Trim('"') } | Where-Object { $_ }) } else { $suggested }
            if (-not $chosen.Count) { Write-Host 'Give at least one folder.' -ForegroundColor Yellow; continue }
            $missing = @($chosen | Where-Object { -not (Test-Path -LiteralPath $_ -PathType Container) })
            if (-not $missing.Count) { break }
            Write-Host "Not a folder: $($missing -join ', ')" -ForegroundColor Yellow
        }
    }
    $script:Roots = @($chosen | ForEach-Object { Format-FolderPath $_ })
    Add-LogLine $log "# Allowed folders: $($script:Roots -join '; ')"
    return $script:Roots
}

function Get-ServerCommand {
    $uv = Find-Uv
    $arguments = @('run', '--locked', '--directory', $McpServerDir, $McpServerProgram)
    foreach ($folder in (Get-AllowRoots)) { $arguments += @('--allow-root', $folder) }
    return @{ Command = $uv; Args = $arguments; Cli = (Find-McpCli $Cli) }
}

function Set-JsonEntry([string]$File, [string[]]$Keys, [string]$Type) {
    $server = Get-ServerCommand
    $arguments = @('set', $File) + $Keys + @("--command=$($server.Command)")
    foreach ($a in $server.Args) { $arguments += "--arg=$a" }
    $arguments += "--env=SCANTAILOR_OCR_CLI=$($server.Cli)"
    if ($Type) { $arguments += "--type=$Type" }
    Add-LogLine $log "# $(Get-Stamp) mcp-config.py $($arguments -join ' ')"
    try {
        Invoke-McpConfig $arguments | ForEach-Object { Write-Host $_; Add-LogLine $log $_ }
    } catch {
        Write-Host $_.Exception.Message -ForegroundColor Red
        Add-LogLine $log "# $($_.Exception.Message)"
        return $false
    }
    return $true
}

function Confirm-Replace([object]$Entry, [string]$Where) {
    if (-not $Entry) { return $true }
    Write-Host "There is an entry '$McpServerName' in $Where already:"
    Write-Host "  $($Entry.command) $(@($Entry.args) -join ' ')"
    return (Read-YesNo 'Replace it?' $true)
}

function Register-ClaudeCode {
    $claude = Find-ClaudeCommand
    if (-not $claude -and -not (Test-ClaudeApp)) {
        Write-Host 'Claude Code: neither the claude command nor the Claude desktop app is installed; skipped.'
        return $true
    }
    $where = if ($claude) { "the claude command ($claude)" } else { 'the Code tab of the Claude desktop app' }
    Write-Host "Enters the server in Claude Code, used by $where."
    foreach ($e in (Get-ClaudeCodeEntries)) {
        $scopeLabel = if ($e.Scope -eq 'user') { 'for all projects' } else { "for $($e.Folder)" }
        Write-Host "Entered before $scopeLabel`: $($e.Entry.command) $(@($e.Entry.args) -join ' ')"
    }
    if (-not (Read-YesNo 'Enter it in Claude Code now?' $true)) { return $true }

    $scope = if ($Unattended -or $PSBoundParameters.ContainsKey('ClaudeScope')) { $ClaudeScope } else {
        @('user', 'local')[(Read-Choice 'For which projects?' @(
                    'all projects'
                    'one folder only (asked next)'))]
    }
    $folder = if ($ClaudeFolder) { Format-FolderPath $ClaudeFolder } else { $Root }
    if ($scope -eq 'local' -and -not $Unattended -and -not $ClaudeFolder) {
        while ($true) {
            $typed = (Read-Host "Folder [$Root]").Trim().Trim('"')
            $folder = if ($typed) { Format-FolderPath $typed } else { $Root }
            if (Test-Path -LiteralPath $folder -PathType Container) { break }
            Write-Host "Not a folder: $folder" -ForegroundColor Yellow
        }
    }
    if ($claude) {
        $existing = @(Get-ClaudeCodeEntries | Where-Object {
                $_.Scope -eq $scope -and ($scope -eq 'user' -or $_.Folder -eq (Get-ClaudeProjectKey $folder)) })
        if ($existing.Count -and -not (Confirm-Replace $existing[0].Entry 'Claude Code')) { return $true }
        $server = Get-ServerCommand
        Push-Location $folder
        try {
            if ($existing.Count) {
                [void](Invoke-Shown "`"$claude`" mcp remove --scope $scope $McpServerName" $log)
            }
            $command = @("`"$claude`"", 'mcp', 'add', '--scope', $scope,
                         '--env', (ConvertTo-CmdArg "SCANTAILOR_OCR_CLI=$($server.Cli)"),
                         '--transport', 'stdio', $McpServerName, '--', (ConvertTo-CmdArg $server.Command)) +
                       @($server.Args | ForEach-Object { ConvertTo-CmdArg $_ })
            $rc = Invoke-Shown ($command -join ' ') $log
        } finally {
            Pop-Location
        }
        return ($rc -eq 0)
    }

    $file = Get-ClaudeCodeConfig
    $keys = if ($scope -eq 'user') { @('mcpServers', $McpServerName) } else {
        @('projects', (Get-ClaudeProjectKey $folder), 'mcpServers', $McpServerName)
    }
    if (-not (Confirm-Replace (Get-McpEntry $file $keys) $file)) { return $true }
    if (-not (Wait-ClientClosed 'Claude' { $_.Name -eq 'claude' })) { return $false }
    if (-not (Set-JsonEntry $file $keys 'stdio')) { return $false }
    Write-Host 'Claude Code starts the server the next time it is opened.'
    return $true
}

function Register-ClaudeDesktop {
    $file = Get-DesktopConfig
    if (-not $file) { Write-Host 'Claude Desktop: not installed; skipped.'; return $true }
    Write-Host "Enters the server for the chat of the Claude desktop app in $file."
    $keys = @('mcpServers', $McpServerName)
    $entry = Get-McpEntry $file $keys
    if ($entry) {
        if (-not (Confirm-Replace $entry 'Claude Desktop')) { return $true }
    } elseif (-not (Read-YesNo 'Enter it in Claude Desktop now?' $true)) { return $true }
    [void](Get-AllowRoots)
    if (-not (Wait-ClientClosed 'The Claude desktop app' { $_.Name -eq 'claude' -and "$($_.Path)" -notmatch '\\claude-code\\|\\\.local\\bin\\' })) { return $false }
    if (-not (Set-JsonEntry $file $keys '')) { return $false }
    Write-Host 'Claude Desktop starts the server the next time it is opened.'
    return $true
}

function Register-Antigravity {
    $file = Get-AntigravityConfig
    if (-not $file) { Write-Host 'Antigravity: not installed; skipped.'; return $true }
    Write-Host "Enters the server for Antigravity in $file."
    $keys = @('mcpServers', $McpServerName)
    $entry = Get-McpEntry $file $keys
    if ($entry) {
        if (-not (Confirm-Replace $entry 'Antigravity')) { return $true }
    } elseif (-not (Read-YesNo 'Enter it in Antigravity now?' $true)) { return $true }
    [void](Get-AllowRoots)
    if (-not (Wait-ClientClosed 'Antigravity' { $_.Name -eq 'Antigravity' })) { return $false }
    if (-not (Set-JsonEntry $file $keys '')) { return $false }
    Write-Host 'In Antigravity, reload the servers (/mcp) or open it again.'
    return $true
}

$ok = $false
try {
    $cliExe = Find-McpCli $Cli
    $problem = Test-McpCli $cliExe
    if (-not (Find-Uv)) {
        Write-Host 'uv is missing; run setup step 15 (uv) first.' -ForegroundColor Red
    } elseif (-not (Test-Path "$McpServerDir\.venv")) {
        Write-Host 'The MCP server is not installed; run setup step 19 (mcp-server) first.' -ForegroundColor Red
    } elseif ($problem) {
        Write-Host "scantailor-ocr-cli: $problem; run setup step 04 (build) or pass -Cli." -ForegroundColor Red
    } else {
        $selected = if ($Clients -contains 'all') {
            if (-not $Unattended -and -not $PSBoundParameters.ContainsKey('Clients')) {
                Write-Host 'Choose which AI clients to configure:'
                Write-Host '  0  All detected clients'
                Write-Host '  1  Claude Code'
                Write-Host '  2  Claude Desktop'
                Write-Host '  3  Antigravity'
                Write-Host '  Q  Cancel'
                $picked = $null
                while ($null -eq $picked) {
                    $typed = (Read-Host 'Choice [0]').Trim().ToLowerInvariant()
                    if ($typed -eq 'q') { $picked = @(); break }
                    if ($typed -in '', '0') { $picked = @('claude-code', 'claude-desktop', 'antigravity'); break }
                    $nums = @($typed -split '[,\s]+' | Where-Object { $_ -match '^[1-3]$' } | ForEach-Object { [int]$_ })
                    if ($nums.Count) {
                        $map = @('claude-code', 'claude-desktop', 'antigravity')
                        $picked = @($nums | ForEach-Object { $map[$_ - 1] } | Select-Object -Unique)
                    }
                }
                $picked
            } else {
                @('claude-code', 'claude-desktop', 'antigravity')
            }
        } else {
            @($Clients | Select-Object -Unique)
        }

        if ($selected.Count) {
            $ok = $true
            foreach ($client in $selected) {
                $stepOk = switch ($client) {
                    'claude-code'    { Register-ClaudeCode }
                    'claude-desktop' { Register-ClaudeDesktop }
                    'antigravity'    { Register-Antigravity }
                }
                if (-not $stepOk) { $ok = $false; break }
            }
        }
    }
} finally {
    Add-LogLine $log "# End: $(Get-Stamp)"
}
if ($ok) { exit 0 } else { exit 1 }
