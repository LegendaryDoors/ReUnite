# Configures and builds ReUnite on Windows inside the VS x64 environment (tools/win/vsenv.cmd). Logs go to the build dir.
#   powershell -File tools\build.ps1                          # ReUnite.exe and Unite.exe (or only ps2_recomp before tools/generate.py)
#   powershell -File tools\build.ps1 -Target ps2_recomp
#   powershell -File tools\build.ps1 -Compiler clang-cl -GameCodeOnly -BuildDir build\clangcl   # generated code only
#   powershell -File tools\build.ps1 -GameCodeLib build\clangcl                                  # link that game code
#   powershell -File tools\build.ps1 -BuildDir build\tools -Tools -Target ps2x_tests             # runtime unit tests
param(
    [string]$Target = "",
    [string]$BuildDir = "build\windows",
    [ValidateSet("cl", "clang-cl")][string]$Compiler = "cl",
    [switch]$GameCodeOnly,
    [switch]$Tools,
    [string]$GameCodeLib = "",
    [int]$Jobs = 28
)
$ErrorActionPreference = "Stop"
$root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$bld = if ([IO.Path]::IsPathRooted($BuildDir)) { $BuildDir } else { Join-Path $root $BuildDir }
New-Item -ItemType Directory -Force $bld | Out-Null
$env:VSCMD_SKIP_SENDTELEMETRY = "1"
$vsenv = Join-Path $root "tools\win\vsenv.cmd"

function Invoke-VsEnv([string]$CmdLine, [string]$Log) {
    $t = Get-Date
    # cmd /c ""<vsenv with spaces>" args": the outer quotes survive cmd's quote stripping.
    $p = Start-Process cmd.exe -ArgumentList "/c `"`"$vsenv`" $CmdLine`"" -WorkingDirectory $bld `
        -RedirectStandardOutput "$bld\$Log.out.log" -RedirectStandardError "$bld\$Log.err.log" -NoNewWindow -PassThru
    $null = $p.Handle  # without it ExitCode stays empty
    $p.WaitForExit()   # not -Wait: that also waits for mspdbsrv.exe
    Write-Host "$Log exit=$($p.ExitCode) secs=$([int]((Get-Date) - $t).TotalSeconds) (log: $bld\$Log.out.log)"
    return $p.ExitCode
}

$opts = @("-G Ninja", "-DCMAKE_BUILD_TYPE=RelWithDebInfo")
if ($Compiler -eq "clang-cl") { $opts += "-DCMAKE_C_COMPILER=clang-cl", "-DCMAKE_CXX_COMPILER=clang-cl" }
$opts += "-DREUNITE_GAME_CODE_ONLY=$(if ($GameCodeOnly) { 'ON' } else { 'OFF' })"
if ($Tools) { $opts += "-DREUNITE_BUILD_TOOLS=ON" }
if ($GameCodeLib) {
    $lib = if ([IO.Path]::IsPathRooted($GameCodeLib)) { $GameCodeLib } else { Join-Path $root $GameCodeLib }
    $opts += "`"-DREUNITE_GAME_CODE_LIBRARY_DIR=$lib`""
} else {
    $opts += "-DREUNITE_GAME_CODE_LIBRARY_DIR="
}
$rc = Invoke-VsEnv "cmake -S `"$root`" -B `"$bld`" $($opts -join ' ')" "configure"
if ($rc -ne 0) { exit 1 }
$tgt = if ($Target) { "--target $Target" } else { "" }
$rc = Invoke-VsEnv "cmake --build `"$bld`" $tgt -- -j $Jobs" "build"
exit $rc
