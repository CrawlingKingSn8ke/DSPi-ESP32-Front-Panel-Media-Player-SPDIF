[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Zig,
    [Parameter(Mandatory)][string]$OutputDirectory
)

$ErrorActionPreference = 'Stop'
$zigExe = (Resolve-Path -LiteralPath $Zig).Path
$out = (New-Item -ItemType Directory -Path $OutputDirectory -Force).FullName
$sketch = Join-Path (Split-Path -Parent $PSScriptRoot) 'firmware/DSPi_ESP32_Front_Panel_v1_1_2'
$frameSource = Join-Path $sketch 'src/dspi_link_vendor/dspi_frame.c'
$frameObject = Join-Path $out 'dspi_frame.obj'

& $zigExe cc -c $frameSource -o $frameObject
if ($LASTEXITCODE -ne 0) { throw 'Failed to compile the shared DSPi frame encoder.' }

$failures = @()
$cases = @(Get-ChildItem -LiteralPath $PSScriptRoot -Filter 'Test-*.cpp' -File | Sort-Object Name)
foreach ($test in $cases) {
    $exe = Join-Path $out ($test.BaseName + '.exe')
    $argsForTest = @('c++', '-std=c++17', $test.FullName)
    if ($test.Name -eq 'Test-DspiProtocolProfile.cpp') { $argsForTest += $frameObject }
    $argsForTest += @('-o', $exe)
    & $zigExe @argsForTest
    if ($LASTEXITCODE -ne 0) {
        $failures += "$($test.Name) (compile)"
        continue
    }
    & $exe
    if ($LASTEXITCODE -ne 0) { $failures += "$($test.Name) (run)" }
}

Write-Host "$($cases.Count - $failures.Count)/$($cases.Count) host executables passed."
if ($failures.Count) { throw ("Failed: " + ($failures -join ', ')) }
