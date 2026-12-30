<#
.SYNOPSIS
    Runs the ReUnite Ghidra scripts on a game's Ghidra project with analyzeHeadless.

.DESCRIPTION
    A Ghidra project can be open in only one process: close it in the Ghidra MCP first
    (close_project), and reopen it there afterwards. Output goes to build\ghidra\headless_<Step>.log
    (build\ghidra\<game>\ for a game other than Unite, as tools\games.py's ghidra_out).

    -Game picks the game: a folder games\<game> whose game.json names its Ghidra project and program (Unite:
    project nicktoons, program SLUS_212.84); -ProjectName and -Program override them.

    Steps:
      dryrun  LabelSceSymbols.java dryrun, read-only: reports what labelling would change.
      label   LabelSceSymbols.java: labels the SDK functions and saves the program.
      check   LabelSceSymbols.java, read-only: after 'label' it must report no changes.
              These three read Unite's scan (data\sce_symbols.csv) unless -Csv names another game's
              (sce-symbol-scanner's `symboldb.jar scan <elf>` output, without a byte-order mark).
      export  Read-only. PS2Recomp's ExportPS2Functions.java (urban-reign-recomp's copy, unmodified; its two
              askFile() calls take the script arguments) -> ghidra_export.toml and ghidra_functions_raw.csv, then
              ExportFunctionEntries.java -> ghidra_function_entries.csv and games\<game>\recomp\<game>_sdk.csv.
              Then run: python -I tools\ghidra_functions.py --game <game>
      functions  CreateFunctionsAt.java -List <file>: creates functions at the addresses listed (one per line,
              0x-prefixed; tools\find_missing_starts.py writes the list) and saves the program. Follow with 'export'.
      unfunctions  DeleteFunctionsAt.java -List <file>: deletes the functions starting at the addresses listed
              (tools\find_missing_starts.py --case-label-starts: switch case labels) and saves. Follow with 'export'.

    The Ghidra project folder comes from -ProjectDir or REUNITE_GHIDRA_PROJECT_DIR; Ghidra from -Ghidra,
    GHIDRA_INSTALL_DIR, or scoop's install.

.EXAMPLE
    & tools\ghidra\Run-GhidraHeadless.ps1 -Step label -ProjectDir <folder holding nicktoons.gpr>
    & tools\ghidra\Run-GhidraHeadless.ps1 -Step export
    & tools\ghidra\Run-GhidraHeadless.ps1 -Step export -Game <game> -ProjectDir <folder holding its .gpr>
#>
[CmdletBinding()]
param(
    [ValidateSet('dryrun', 'label', 'check', 'export', 'functions', 'unfunctions')][string]$Step = 'export',
    # For -Step functions: the address list (tools\find_missing_starts.py's output).
    [string]$List = '',
    # For -Step dryrun, label, check: the scanner CSV (default: LabelSceSymbols.java's, Unite's data\sce_symbols.csv).
    [string]$Csv = '',
    [string]$Game = 'unite',
    [string]$ProjectDir = $env:REUNITE_GHIDRA_PROJECT_DIR,
    [string]$ProjectName = '',
    [string]$Program = '',
    [string]$Ghidra = $(if ($env:GHIDRA_INSTALL_DIR) { $env:GHIDRA_INSTALL_DIR } else { Join-Path $env:USERPROFILE 'scoop\apps\ghidra\current' }),
    # PS2Recomp's exporter, from this repository's copy of the recompiler.
    [string]$ExporterDir = (Join-Path $PSScriptRoot '..\..\runtime\ps2xRecomp\tools\ghidra')
)
$ErrorActionPreference = 'Stop'
# The game's Ghidra names (games\<game>\game.json, as tools\games.py reads it).
$GameJson = Join-Path $PSScriptRoot "..\..\games\$Game\game.json"
if (-not (Test-Path $GameJson)) { throw "No game '$Game': games\$Game\game.json does not exist." }
$GameInfo = Get-Content $GameJson -Raw -Encoding UTF8 | ConvertFrom-Json
if (-not $ProjectName) { $ProjectName = $GameInfo.ghidra.project }
if (-not $Program) { $Program = $GameInfo.ghidra.program }
if (-not $ProjectDir) { throw "Pass -ProjectDir or set REUNITE_GHIDRA_PROJECT_DIR to the folder holding $ProjectName.gpr." }
$Root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$Out = Join-Path $Root 'build\ghidra'
if ($Game -ne 'unite') { $Out = Join-Path $Out $Game }
New-Item -ItemType Directory -Force $Out | Out-Null
$SdkMap = Join-Path $Root "games\$Game\recomp\${Game}_sdk.csv"
$ExporterDir = (Resolve-Path $ExporterDir).Path

if (Test-Path (Join-Path $ProjectDir "$ProjectName.lock")) {
    Write-Warning "$ProjectName.lock exists: if the Ghidra MCP (or a Ghidra GUI) has the project open, close it first."
}

$common = "`"$ProjectDir`" $ProjectName -process $Program -noanalysis -scriptPath `"$PSScriptRoot;$ExporterDir`""
# analyzeHeadless.bat splits an unquoted argument at '=': the whole csv=<path> is quoted.
$csvArg = if ($Csv) { " `"csv=$((Resolve-Path $Csv).Path)`"" } else { '' }
switch ($Step) {
    'dryrun' { $scripts = "-readOnly -postScript LabelSceSymbols.java dryrun$csvArg" }
    'label'  { $scripts = "-postScript LabelSceSymbols.java$csvArg" }
    'check'  { $scripts = "-readOnly -postScript LabelSceSymbols.java$csvArg" }
    'export' {
        $scripts = "-readOnly -postScript ExportPS2Functions.java `"$Out\ghidra_export.toml`" `"$Out\ghidra_functions_raw.csv`"" +
            " -postScript ExportFunctionEntries.java `"entries=$Out\ghidra_function_entries.csv`" `"sdk=$SdkMap`""
    }
    'functions' {
        if (-not $List) { throw 'Pass -List <file> (tools\find_missing_starts.py writes it).' }
        $List = (Resolve-Path $List).Path
        $scripts = "-postScript CreateFunctionsAt.java `"$List`""
    }
    'unfunctions' {
        if (-not $List) { throw 'Pass -List <file> (tools\find_missing_starts.py --case-label-starts writes it).' }
        $List = (Resolve-Path $List).Path
        $scripts = "-postScript DeleteFunctionsAt.java `"$List`""
    }
}

$log = Join-Path $Out "headless_$Step.log"
$err = "$log.stderr"
$p = Start-Process -FilePath (Join-Path $Ghidra 'support\analyzeHeadless.bat') -ArgumentList "$common $scripts" `
    -NoNewWindow -Wait -PassThru -RedirectStandardOutput $log -RedirectStandardError $err
if (Test-Path $err) { Get-Content $err | Add-Content $log; Remove-Item $err -Force }
# Script output lines, plus anything that looks like a failure.
Select-String -Path $log -Pattern '\(GhidraScript\)|ERROR|Exception|REPORT: ' | ForEach-Object { $_.Line }
Write-Host "analyzeHeadless exit code $($p.ExitCode); full log: $log"
exit $p.ExitCode
