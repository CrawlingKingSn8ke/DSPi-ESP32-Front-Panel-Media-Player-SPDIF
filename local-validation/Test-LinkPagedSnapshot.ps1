param([Parameter(Mandatory=$true)][string]$Zig,
      [Parameter(Mandatory=$true)][string]$Output)
$ErrorActionPreference='Stop'
$zigPath=(Resolve-Path -LiteralPath $Zig).Path
$project=Split-Path -Parent $PSScriptRoot
$workspace=Split-Path -Parent $project
$vendor=Join-Path $project 'firmware/DSPi_ESP32_Front_Panel_v1_1_2/src/dspi_link_vendor'
$fake=Join-Path $workspace 'dspi-link-reference/bridge/esp32/test/host'
$json=Join-Path $workspace 'StreamCore32-dlna-reference-20261105/components/bell/external/cJSON'
$units=@('hub','hub_admin','hub_commands','hub_config','hub_device','hub_update','hub_auth',
         'hub_polls','link_frames','link_base64','link_policy','link_policy_table','settings_model',
         'board_tables') | ForEach-Object { Join-Path $vendor "$_.c" }
& $zigPath cc -std=c11 -DCJSON_NESTING_LIMIT=8 "-I$vendor" "-I$fake" "-I$json" @units "$fake/fake_hub_io.c" "$fake/check.c" "$fake/fake_crypto.c" "$fake/test_hub.c" "$json/cJSON.c" "$PSScriptRoot/Test-LinkPagedSnapshot.c" -o $Output
if($LASTEXITCODE -ne 0){exit $LASTEXITCODE}
& $Output
exit $LASTEXITCODE
