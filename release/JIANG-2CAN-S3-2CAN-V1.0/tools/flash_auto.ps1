# JIANG-2CAN-S3-2CAN-V1.0 一键刷机（自动找串口 / 自动识别 ESP32-S3 / 整片刷入统一固件）
# 兼容 Windows PowerShell 5.1 与 PowerShell 7；文件保存为 UTF-8 with BOM。
[CmdletBinding()]
param(
    [string]$Port = '',
    [int]$Baud = 921600,
    [switch]$DetectOnly,
    [string]$Firmware = ''
)

$ErrorActionPreference = 'Stop'
try { [Console]::OutputEncoding = [System.Text.Encoding]::UTF8 } catch {}
$root = Split-Path -Parent $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($Firmware)) { $Firmware = Join-Path $root 'firmware\merged.bin' }
$esptool = Join-Path $PSScriptRoot 'esptool.exe'
if (!(Test-Path -LiteralPath $esptool -PathType Leaf)) { Write-Host "[错误] 找不到 $esptool"; exit 1 }
if (!(Test-Path -LiteralPath $Firmware -PathType Leaf)) { Write-Host "[错误] 找不到固件 $Firmware"; exit 1 }

function Run-Capture {
    param([string]$Exe, [string[]]$ArgList, [int]$TimeoutMs = 40000)
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $Exe
    $quoted = @()
    foreach ($a in $ArgList) {
        if ($a -match '[\s"]') { $quoted += ('"' + ($a -replace '"', '\"') + '"') } else { $quoted += $a }
    }
    $psi.Arguments = ($quoted -join ' ')
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.CreateNoWindow = $true
    $p = New-Object System.Diagnostics.Process
    $p.StartInfo = $psi
    [void]$p.Start()
    $outTask = $p.StandardOutput.ReadToEndAsync()
    $errTask = $p.StandardError.ReadToEndAsync()
    if (-not $p.WaitForExit($TimeoutMs)) {
        try { $p.Kill() } catch {}
        return @{ Code = -1; Text = 'TIMEOUT' }
    }
    $text = ''
    try { $text = $outTask.Result } catch {}
    try { if ($errTask.Result) { $text = $text + "`n" + $errTask.Result } } catch {}
    return @{ Code = $p.ExitCode; Text = $text }
}

Write-Host '============================================================'
Write-Host ' JIANG-2CAN · S3-2CAN-V1.0 一键刷机（自动识别串口与芯片）'
Write-Host '============================================================'

# ── 1. 找候选串口（优先 USB 串口：USB 串行设备 / CH340 / CP210 等）──
$allPorts = @([System.IO.Ports.SerialPort]::GetPortNames() | Sort-Object -Unique)
$friendly = @{}
try {
    Get-CimInstance Win32_PnPEntity -ErrorAction Stop | Where-Object { $_.Name -match '\(COM\d+\)' } | ForEach-Object {
        if ($_.Name -match '\((COM\d+)\)') { $friendly[$Matches[1]] = $_.Name }
    }
} catch {
    try {
        Get-WmiObject Win32_PnPEntity -ErrorAction Stop | Where-Object { $_.Name -match '\(COM\d+\)' } | ForEach-Object {
            if ($_.Name -match '\((COM\d+)\)') { $friendly[$Matches[1]] = $_.Name }
        }
    } catch {}
}
if ($allPorts.Count -gt 0) {
    $desc = @()
    foreach ($p in $allPorts) {
        if ($friendly.ContainsKey($p)) { $desc += ($p + ' (' + $friendly[$p] + ')') } else { $desc += $p }
    }
    Write-Host ('检测到串口: ' + ($desc -join '; '))
} else {
    Write-Host '检测到串口: （无）'
}

$usbPattern = 'USB 串行设备|USB-SERIAL|USB Serial|USB-Enhanced-SERIAL|CH343|CH340|CH341|CP210|Silicon Labs|FT232|FTDI|Prolific|PL2303|ESP32'
$candidates = New-Object System.Collections.Generic.List[string]
foreach ($p in $allPorts) {
    $name = ''
    if ($friendly.ContainsKey($p)) { $name = $friendly[$p] }
    if ($name -match $usbPattern) { $candidates.Add($p) }
}
if ($candidates.Count -eq 0) { foreach ($p in $allPorts) { $candidates.Add($p) } }
if ($candidates.Count -eq 0) {
    Write-Host '[错误] 没找到任何串口，请检查 USB 线/驱动（设备管理器里应有 COMx）。'
    exit 1
}

function Test-Esp32S3 {
    param([string]$Com)
    $r = Run-Capture -Exe $esptool -ArgList @('--chip', 'esp32s3', '--port', $Com, '--before', 'usb-reset', '--baud', '460800', '--connect-attempts', '2', 'flash-id') -TimeoutMs 30000
    $ok = ($r.Text -match 'Connected to ESP32-S3')
    return @{ Ok = $ok; Text = $r.Text; Code = $r.Code }
}

# ── 2. 自动探测 ESP32-S3（不靠 COM 号写死）──
$found = New-Object System.Collections.Generic.List[object]
if ($Port) {
    Write-Host ('探测指定串口 ' + $Port + ' ...')
    $r = Test-Esp32S3 $Port
    if ($r.Ok) { $found.Add(@{ Port = $Port; Text = $r.Text }) }
    else { Write-Host ('[错误] ' + $Port + ' 上没有检测到 ESP32-S3'); Write-Host $r.Text; exit 1 }
} else {
    foreach ($c in $candidates) {
        Write-Host ('探测 ' + $c + ' ...')
        $r = Test-Esp32S3 $c
        if ($r.Ok) { $found.Add(@{ Port = $c; Text = $r.Text }) }
    }
}
if ($found.Count -eq 0) {
    Write-Host '[错误] 没有在候选串口上发现 ESP32-S3。'
    Write-Host '提示：确认 USB 插稳/驱动已装；若仍连不上，按住板上 BOOT 再点一下 RESET，松开 BOOT 后重试。'
    exit 1
}

if ($found.Count -gt 1) {
    Write-Host ''
    Write-Host '发现多块 ESP32-S3，请选择要刷的串口：'
    for ($i = 0; $i -lt $found.Count; $i++) {
        Write-Host ('  ' + ($i + 1) + ') ' + $found[$i].Port)
    }
    $sel = Read-Host '输入序号 [默认 1]'
    if ($sel -is [System.Array]) { $sel = $sel[$sel.Count - 1] }
    $idx = 1
    if ($sel -match '^\d+$') { $idx = [int]$sel }
    if ($idx -lt 1 -or $idx -gt $found.Count) { Write-Host '无效选择'; exit 1 }
    $selected = $found[$idx - 1]
} else {
    $selected = $found[0]
}

$targetPort = $selected.Port
Write-Host ''
Write-Host ('已识别到 ESP32-S3：串口 ' + $targetPort)
foreach ($ln in ($selected.Text -split "`r?`n")) {
    if ($ln -match 'Chip type|Connected to|Crystal frequency|MAC:|Detected flash size|USB mode') {
        Write-Host ('  ' + $ln.Trim())
    }
}
if ($DetectOnly) {
    Write-Host ''
    Write-Host ('[检测完成] 将使用串口 ' + $targetPort + '，固件 ' + $Firmware)
    exit 0
}

Write-Host ''
Write-Host ('即将整片刷入: ' + $Firmware)
Write-Host ('串口: ' + $targetPort + '   地址: 0x0   波特率: ' + $Baud)
Write-Host '整片镜像自带引导程序/分区表/APP，无需选择板型；NVS 会被清空，刷后需在网页重新选车型。'
Write-Host '刷写约 30~60 秒，期间请勿拔线/断电。'
Write-Host ''

$bauds = @()
if ($Baud -ne 460800) { $bauds += $Baud }
$bauds += 460800
$flashOk = $false
foreach ($b in $bauds) {
    Write-Host ('>> esptool --chip esp32s3 -p ' + $targetPort + ' -b ' + $b + ' write-flash 0x0 ' + $Firmware)
    & $esptool --chip esp32s3 --port $targetPort --before usb-reset --after hard-reset --baud $b write-flash 0x0 $Firmware
    $rc = $LASTEXITCODE
    if ($rc -eq 0) { $flashOk = $true; break }
    if ($b -ne 460800) {
        Write-Host ('[警告] 波特率 ' + $b + ' 刷写失败（exit=' + $rc + '），改用 460800 重试...')
        $again = Test-Esp32S3 $targetPort
        if (-not $again.Ok) {
            Write-Host '[错误] 板子已不在线（可能掉线/复位）；请重新插拔 USB 后重试。'
            break
        }
    } else {
        Write-Host ('[错误] 烧录失败（exit=' + $rc + '）')
    }
}
if (-not $flashOk) {
    Write-Host ''
    Write-Host '[失败] 烧录未完成，请检查串口/线缆/供电后重试。'
    exit 1
}
Write-Host ''
Write-Host '[完成] 固件写入成功并已重启。'
Write-Host '  - 连热点 JIANG-2CAN（默认密码 12345678），打开 http://192.168.4.1/'
Write-Host '  - 首次启动（NVS 已清空）：请在网页选择车型（如 Model Y Legacy），选完自动重启。'
exit 0
