$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$root = Split-Path -Parent (Split-Path -Parent $here)
$build = Join-Path $here 'build'
New-Item -ItemType Directory -Force $build | Out-Null

$vc = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
if (-not (Test-Path $vc)) { throw "vcvars64.bat not found: $vc" }

Write-Host 'CAN scheduling guards'
python -B (Join-Path $here 'check_can_priority.py')
if ($LASTEXITCODE -ne 0) { throw 'CAN scheduling guard failed' }

Write-Host '[1/4] extract runtime blocks'
python (Join-Path $here 'extract_runtime.py')
if ($LASTEXITCODE -ne 0) { throw 'extract_runtime failed' }

function Build-And-Run([string]$src, [string]$exe) {
  $cmd = "call `"$vc`" >nul && cd /d `"$build`" && cl /nologo /utf-8 /std:c++17 /EHsc /I `"$here\stub`" /I `"$build`" /Fe:`"$exe`" `"$here\$src`""
  cmd /c $cmd
  if ($LASTEXITCODE -ne 0) { throw "compile failed: $src" }
  & (Join-Path $build $exe)
  if ($LASTEXITCODE -ne 0) { throw "tests failed: $exe" }
}

Write-Host '[2/4] build + run pure logic tests'
Build-And-Run 'test_away_park_pure.cpp' 'test_away_park_pure.exe'
Build-And-Run 'test_blackbox_pure.cpp' 'test_blackbox_pure.exe'
Build-And-Run 'test_vehicle_detect_pure.cpp' 'test_vehicle_detect_pure.exe'
Build-And-Run 'test_fsd_policy_pure.cpp' 'test_fsd_policy_pure.exe'
# 2026-12-30 车辆电源状态机（T01-T22 + 视频场景回归，虚拟时间离线）
Build-And-Run 'test_vehicle_power_fsm_pure.cpp' 'test_vehicle_power_fsm_pure.exe'

Write-Host '[3/4] build + run runtime/web harness'
Build-And-Run 'runtime_harness.cpp' 'runtime_harness.exe'

Write-Host '[3b/4] offline replay: real capture CSVs -> extracted runtime (no hardware)'
foreach ($cap in @('capture\door_open_20261218_2347.csv',
                   'capture\live_autopark_ready_20261218.csv',
                   'capture\live_p_to_d_slot_ready_20261218.csv')) {
  $capPath = Join-Path $root $cap
  if (-not (Test-Path -LiteralPath $capPath)) { throw "capture CSV missing: $cap" }
  Write-Host "replay $cap"
  & (Join-Path $build 'runtime_harness.exe') --replay $capPath
  if ($LASTEXITCODE -ne 0) { throw "offline replay failed: $cap" }
}

Write-Host '[4/4] dashboard JS syntax check'
python (Join-Path $here 'check_dashboard_js.py')
if ($LASTEXITCODE -ne 0) { throw 'dashboard JS check failed' }

python -B (Join-Path (Split-Path -Parent $here) '_sim_ui.py')
if ($LASTEXITCODE -ne 0) { throw 'dashboard state test failed' }
node (Join-Path $here 'check_settings.cjs')
if ($LASTEXITCODE -ne 0) { throw 'board-specific settings test failed' }
node (Join-Path $here 'check_pins.cjs')
if ($LASTEXITCODE -ne 0) { throw 'pin editor test failed' }
Write-Host 'ALL HOST TESTS PASSED'
