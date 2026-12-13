param([Parameter(Mandatory=$true)][string]$Zig,
      [Parameter(Mandatory=$true)][string]$ConsoleZip,
      [Parameter(Mandatory=$true)][string]$WorkDirectory)
$ErrorActionPreference='Stop'
$archive=(Resolve-Path -LiteralPath $ConsoleZip).Path
$work=(New-Item -ItemType Directory -Path $WorkDirectory -Force).FullName
$peer=Join-Path $work 'link-hub-fixture.exe'
$app=(New-Item -ItemType Directory -Path (Join-Path $work 'app') -Force).FullName
& "$PSScriptRoot/Test-LinkPagedSnapshot.ps1" -Zig $Zig -Output $peer
if($LASTEXITCODE -ne 0){exit $LASTEXITCODE}
Add-Type -AssemblyName System.IO.Compression.FileSystem
$zip=[IO.Compression.ZipFile]::OpenRead($archive)
try {
    foreach($entry in $zip.Entries){
        if($entry.FullName -match '^[^/]+/app/([A-Za-z0-9_.-]+[.]dll)$'){
            [IO.Compression.ZipFileExtensions]::ExtractToFile($entry,(Join-Path $app $entry.Name),$true)
        }
    }
} finally {$zip.Dispose()}
dotnet build "$PSScriptRoot/windows-console-smoke/ConsoleSmoke.csproj" --artifacts-path $work --nologo -v quiet
if($LASTEXITCODE -ne 0){exit $LASTEXITCODE}
$runtime=dotnet --list-runtimes | ForEach-Object {
    if($_ -match '^Microsoft[.]NETCore[.]App (10[.]0[.][0-9]+) '){[Version]$Matches[1]}
} | Sort-Object -Descending | Select-Object -First 1
if(!$runtime){throw 'The .NET 10 Windows Console runtime is not installed.'}
dotnet --fx-version $runtime "$work/bin/ConsoleSmoke/debug/ConsoleSmoke.dll" $app $peer
exit $LASTEXITCODE
