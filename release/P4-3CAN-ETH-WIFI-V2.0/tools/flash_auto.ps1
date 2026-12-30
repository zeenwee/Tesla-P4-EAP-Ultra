# P4-3CAN-ETH-WIFI-V2.0 一键刷机（板型三选一：C5 无线 / C6 无线 / ETH-M 有线；自动找串口 / 自动识别 ESP32-P4 / 整片刷入）
# 兼容 Windows PowerShell 5.1 与 PowerShell 7；文件需保存为 UTF-8 with BOM 以正确显示中文。
[CmdletBinding()]
param(
    [Parameter(Position = 0)]
    [string]$Variant = '',
    [string]$Port = '',
    [int]$Baud = 921600,
    [switch]$DetectOnly,
    [string]$Firmware = ''
)

$ErrorActionPreference = 'Stop'
try { [Console]::OutputEncoding = [System.Text.Encoding]::UTF8 } catch {}
$root = Split-Path -Parent $PSScriptRoot

Write-Host '============================================================'
Write-Host ' P4-3CAN-ETH-WIFI-V2.0 一键刷机（自动识别串口与芯片）'
Write-Host '============================================================'
Write-Host ''

# ── 板型选择（C5 无线板 / C6 无线板 / ETH-M 有线板）──
# 用法：直接双击「一键刷机.bat」→ 进入下方菜单；或 一键刷机.bat c5 / c6 / eth；也支持 -Variant c6
$variantDefs = @{
    c5  = @{ Dir = 'rev3-c5'; Label = 'C5 无线板（ESP32-P4-WIFI6-DB，板载 ESP32-C5，32MB Flash）' }
    c6  = @{ Dir = 'rev3';    Label = 'C6 无线板（板载 ESP32-C6，16MB Flash）' }
    eth = @{ Dir = 'rev3-c5'; Label = 'ETH-M 有线板（RJ45 网口，32MB Flash）' }
}
$v = $Variant.Trim().ToLowerInvariant()
if ($v -eq 'rev3-c5') { $v = 'c5' }
if ($v -eq 'rev3') { $v = 'c6' }
if ($v -eq 'ethm' -or $v -eq 'eth-m') { $v = 'eth' }
# 包内是否有 C6/rev3 固件（16MB Flash）；C5-only 包没有 rev3 → 隐藏 C6 选项。
# ETH-M 有线板固定用 rev3-c5（32MB Flash，rev3-c5 同样支持 ETH-M）；rev3 自 2026-12-27 起只给 C6 无线板（16MB）。
$pkgHasC6 = Test-Path -LiteralPath (Join-Path $root 'firmware\rev3\merged.bin') -PathType Leaf
if ($v -eq '') {
    Write-Host '请选择要刷的板子（不确定就看板子：无线模块型号 / 有没有网口）：'
    Write-Host '  1) C5 无线板   - ESP32-P4-WIFI6-DB（板载 ESP32-C5）  → firmware\rev3-c5'
    if ($pkgHasC6) {
        Write-Host '  2) C6 无线板   - 板载 ESP32-C6（16MB Flash）        → firmware\rev3'
        Write-Host '  3) ETH-M 有线板 - RJ45 网口（无无线模块，32MB Flash）→ firmware\rev3-c5'
    } else {
        Write-Host '  2) C6 无线板   - 本包只含 C5 固件，不含 C6 固件（选 2 会提示重新选）'
        Write-Host '  3) ETH-M 有线板 - RJ45 网口（无无线模块）           → firmware\rev3-c5'
    }
    while (-not $v) {
        $selBoard = Read-Host '输入序号 [默认 1]'
        if ([string]::IsNullOrWhiteSpace($selBoard)) { $selBoard = '1' }
        $selBoard = $selBoard.Trim()
        if ($selBoard -eq '1') { $v = 'c5' }
        elseif ($selBoard -eq '2') {
            if ($pkgHasC6) { $v = 'c6' }
            else { Write-Host '[提示] 本包只含 C5 固件（firmware\rev3-c5），不含 C6 固件；请选 1（C5 无线板）或 3（ETH-M 有线板）。' }
        }
        elseif ($selBoard -eq '3') { $v = 'eth' }
        else { Write-Host '[错误] 无效选择，请输入 1 / 2 / 3' }
    }
}
if (-not $variantDefs.ContainsKey($v)) {
    Write-Host ('[错误] 未知板型 "' + $Variant + '"（可选：c5 / c6 / eth）')
    exit 1
}
if ($v -eq 'c6' -and -not $pkgHasC6) {
    Write-Host '[错误] 本包只含 C5 固件（firmware\rev3-c5），不含 C6 无线板固件（firmware\rev3）。'
    Write-Host '       C5 无线板请选 1（或 c5）；ETH-M 有线板请选 3（或 eth）；C6 板请使用含 rev3 的完整包。'
    exit 1
}
$variantDir = $variantDefs[$v].Dir
$variantLabel = $variantDefs[$v].Label
if ([string]::IsNullOrWhiteSpace($Firmware)) { $Firmware = Join-Path $root ("firmware\{0}\merged.bin" -f $variantDir) }
$esptool = Join-Path $PSScriptRoot 'esptool.exe'
if (!(Test-Path -LiteralPath $esptool -PathType Leaf)) { Write-Host "[错误] 找不到 $esptool"; exit 1 }
if (!(Test-Path -LiteralPath $Firmware -PathType Leaf)) { Write-Host "[错误] 找不到固件 $Firmware"; exit 1 }
# 2026-12-27：C6 无线板固件（firmware\rev3）改为 16MB Flash 整片镜像；C5/ETH（firmware\rev3-c5）是 32MB。
$fwBytes = (Get-Item -LiteralPath $Firmware).Length
if ($variantDir -eq 'rev3' -and $fwBytes -ne 16MB) {
    Write-Host ('[警告] firmware\rev3 镜像 ' + [math]::Round($fwBytes / 1MB, 1) + ' MB，C6 无线板应为 16MB 整片镜像（可能是旧的 32MB 版 C6 固件），继续可能刷写失败')
} elseif ($variantDir -eq 'rev3-c5' -and $fwBytes -ne 32MB) {
    Write-Host ('[警告] firmware\rev3-c5 镜像 ' + [math]::Round($fwBytes / 1MB, 1) + ' MB，C5/ETH-M 板应为 32MB 整片镜像，继续可能刷写失败')
}

# ── 2026-12-27 追加：刷前自检（镜像内嵌构建号 + 包内 SHA256SUMS 校验 + 与 build-info.json 比对）──
function Get-FirmwareBuildId {
    param([string]$Path)
    $fs = [System.IO.File]::OpenRead($Path)
    try {
        $chunk = New-Object byte[] (4MB)
        $carry = ''
        while ($true) {
            $n = $fs.Read($chunk, 0, $chunk.Length)
            if ($n -le 0) { break }
            $txt = [System.Text.Encoding]::ASCII.GetString($chunk, 0, $n)
            $m = [regex]::Matches($carry + $txt, 'B20\d{6}_\d{6}_\d{3}_[0-9a-f]{12}-rev3(?:-c5)?')
            if ($m.Count -gt 0) { return $m[0].Value }
            if ($txt.Length -gt 128) { $carry = $txt.Substring($txt.Length - 128) }
        }
    } finally { $fs.Close() }
    return ''
}
$fwBuildId = Get-FirmwareBuildId $Firmware
if ($fwBuildId) {
    Write-Host ('镜像内嵌构建号: ' + $fwBuildId)
} else {
    Write-Host '[警告] 没在镜像里找到内嵌构建号（镜像可能不是本工程产物）'
}
$pkgInfoPath = Join-Path $root 'build-info.json'
if ($fwBuildId -and ($variantDir -eq 'rev3-c5') -and (Test-Path -LiteralPath $pkgInfoPath -PathType Leaf)) {
    $pkgInfo = $null
    try { $pkgInfo = Get-Content -LiteralPath $pkgInfoPath -Raw -Encoding UTF8 | ConvertFrom-Json } catch {}
    if ($pkgInfo -and $pkgInfo.buildId -and ($fwBuildId -ne $pkgInfo.buildId)) {
        Write-Host ('[警告] 镜像内嵌构建号与包内 build-info.json（' + $pkgInfo.buildId + '）不一致，请确认 firmware 文件是否被替换过')
    }
}
if ($fwBuildId) {
    if ($variantDir -eq 'rev3' -and $fwBuildId -notlike '*-rev3') { Write-Host '[警告] 所选是 C6 无线板（firmware\rev3），但镜像构建号不是 -rev3 结尾' }
    if ($variantDir -eq 'rev3-c5' -and $fwBuildId -notlike '*-rev3-c5') { Write-Host '[警告] 所选是 C5 无线板 / ETH-M（firmware\rev3-c5），但镜像构建号不是 -rev3-c5 结尾' }
}
$sumsPath = Join-Path $root 'SHA256SUMS.txt'
$relFw = $Firmware
if ($relFw.ToLowerInvariant().StartsWith($root.ToLowerInvariant())) {
    $relFw = $relFw.Substring($root.Length).TrimStart([char[]]@('\', '/'))
}
if (Test-Path -LiteralPath $sumsPath -PathType Leaf) {
    $want = ''
    foreach ($ln in @(Get-Content -LiteralPath $sumsPath -Encoding UTF8)) {
        if ($ln -match '^([0-9a-fA-F]{64})\s+(.+)$') {
            if ($Matches[2].Trim() -eq $relFw) { $want = $Matches[1].ToLowerInvariant() }
        }
    }
    if ($want) {
        $have = (Get-FileHash -LiteralPath $Firmware -Algorithm SHA256).Hash.ToLowerInvariant()
        if ($have -ne $want) {
            Write-Host '[错误] 固件 SHA-256 与包内 SHA256SUMS.txt 不一致，文件可能损坏或传错包，已中止刷写。'
            Write-Host ('       期望: ' + $want)
            Write-Host ('       实际: ' + $have)
            exit 1
        }
        Write-Host ('固件 SHA-256 校验通过: ' + $have)
    }
}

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

# ── 1. 找候选串口（优先 CH343/CH340/CP210 等 USB 串口）──
$allPorts = @([System.IO.Ports.SerialPort]::GetPortNames() | Sort-Object -Unique)
$friendly = @{}
try {
    Get-CimInstance Win32_PnPEntity | Where-Object { $_.Name -match '\(COM\d+\)' } | ForEach-Object {
        if ($_.Name -match '\((COM\d+)\)') { $friendly[$Matches[1]] = $_.Name }
    }
} catch {}
if ($allPorts.Count -gt 0) {
    $desc = @()
    foreach ($p in $allPorts) {
        if ($friendly.ContainsKey($p)) { $desc += ($p + ' (' + $friendly[$p] + ')') } else { $desc += $p }
    }
    Write-Host ('检测到串口: ' + ($desc -join '; '))
} else {
    Write-Host '检测到串口: （无）'
}

$usbPattern = 'CH343|CH340|CH341|CP210|USB-Enhanced-SERIAL|USB-SERIAL|USB Serial|Silicon Labs|FT232|FTDI|Prolific|PL2303'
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

function Test-Esp32P4 {
    param([string]$Com)
    $r = Run-Capture -Exe $esptool -ArgList @('--chip', 'esp32p4', '--port', $Com, '--baud', '460800', 'flash-id') -TimeoutMs 30000
    $ok = ($r.Text -match 'Connected to ESP32-P4')
    return @{ Ok = $ok; Text = $r.Text; Code = $r.Code }
}

# ── 2. 自动探测 ESP32-P4（不靠 COM 号写死）──
$found = New-Object System.Collections.Generic.List[object]
if ($Port) {
    Write-Host ('探测指定串口 ' + $Port + ' ...')
    $r = Test-Esp32P4 $Port
    if ($r.Ok) { $found.Add(@{ Port = $Port; Text = $r.Text }) }
    else { Write-Host ('[错误] ' + $Port + ' 上没有检测到 ESP32-P4'); Write-Host $r.Text; exit 1 }
} else {
    foreach ($c in $candidates) {
        Write-Host ('探测 ' + $c + ' ...')
        $r = Test-Esp32P4 $c
        if ($r.Ok) { $found.Add(@{ Port = $c; Text = $r.Text }) }
    }
}
if ($found.Count -eq 0) {
    Write-Host '[错误] 没有在候选串口上发现 ESP32-P4。'
    Write-Host '提示：确认 USB 插稳/驱动已装；若仍连不上，按住板上 BOOT 再点一下 RESET，松开 BOOT 后重试。'
    exit 1
}

if ($found.Count -gt 1) {
    Write-Host ''
    Write-Host '发现多块 ESP32-P4，请选择要刷的串口：'
    for ($i = 0; $i -lt $found.Count; $i++) {
        Write-Host ('  ' + ($i + 1) + ') ' + $found[$i].Port)
    }
    $sel = Read-Host '输入序号 [默认 1]'
    $idx = 1
    if ($sel -match '^\d+$') { $idx = [int]$sel }
    if ($idx -lt 1 -or $idx -gt $found.Count) { Write-Host '无效选择'; exit 1 }
    $selected = $found[$idx - 1]
} else {
    $selected = $found[0]
}

$targetPort = $selected.Port
Write-Host ''
Write-Host ('已识别到 ESP32-P4：串口 ' + $targetPort)
foreach ($ln in ($selected.Text -split "`r?`n")) {
    if ($ln -match 'Chip type|Connected to|Crystal frequency|MAC:|Detected flash size') {
        Write-Host ('  ' + $ln.Trim())
    }
}
if ($DetectOnly) {
    Write-Host ''
    Write-Host ('[检测完成] 将使用串口 ' + $targetPort + '，固件 ' + $Firmware)
    exit 0
}

Write-Host ''
Write-Host ('已选板型: ' + $variantLabel)
if ($fwBuildId) { Write-Host ('固件构建号: ' + $fwBuildId) }
Write-Host ('即将整片刷入: ' + $Firmware)
Write-Host ('串口: ' + $targetPort + '   地址: 0x0   波特率: ' + $Baud)
if ($pkgHasC6) {
    Write-Host '固件开机自动识别板型（ETH-M 有线 / WIFI-C5 / WIFI-C6），但 C5 与 C6 无线板必须刷各自变体：'
    Write-Host '  C5 无线板 → firmware\rev3-c5（32MB）；C6 无线板 → firmware\rev3（16MB）；ETH-M 有线板 → firmware\rev3-c5（32MB）。'
} else {
    Write-Host '固件开机自动识别板型（ETH-M 有线 / WIFI-C5）：'
    Write-Host '  本包只含 C5 变体：C5 无线板 / ETH-M 有线板 → firmware\rev3-c5。'
}
Write-Host '刷写约 1~3 分钟，期间请勿拔线/断电；NVS 会被清空，刷后需在网页重新选车型。'
Write-Host ''

# 2026-12-27：检测用的 flash-id 结束时 esptool 会复位芯片；ESP32-P4 原生 USB 串口复位后会短暂断开/重新枚举，
# 紧接着打开串口写 flash 就会报 "Could not open COMx, the port is busy or doesn't exist"。
# 对策：写前等串口重新出现（最多 15 s）+ 同一波特率失败自动重试，不再立即重跑 flash-id（那会再复位一次）。
$plan = @()
if ($Baud -ne 460800) { $plan += @{ Speed = $Baud; Tries = 3 } }
$plan += @{ Speed = 460800; Tries = 2 }
$flashOk = $false
$rc = -1
foreach ($step in $plan) {
    for ($try = 1; $try -le $step.Tries; $try++) {
        # 等串口重新出现；3 秒还没自动回来就提示用户重新插拔 USB（脚本后面还有重试，不会退出）
        $waited = 0
        $hinted = $false
        while ($waited -lt 15000 -and (@([System.IO.Ports.SerialPort]::GetPortNames()) -notcontains $targetPort)) {
            if ($waited -eq 0) { Write-Host ('等待串口 ' + $targetPort + ' 重新出现（芯片复位后 USB 串口需要重新枚举）...') }
            if (-not $hinted -and $waited -ge 3000) {
                Write-Host ('[提示] 串口还没回来：请现在重新插拔一次 USB 线（脚本会继续等待并自动重试，不用关窗口）。')
                $hinted = $true
            }
            Start-Sleep -Milliseconds 300
            $waited += 300
        }
        Start-Sleep -Milliseconds 500
        Write-Host ('>> esptool --chip esp32p4 -p ' + $targetPort + ' -b ' + $step.Speed + ' write-flash 0x0 ' + $Firmware)
        & $esptool --chip esp32p4 -p $targetPort -b $step.Speed write-flash 0x0 $Firmware
        $rc = $LASTEXITCODE
        if ($rc -eq 0) { $flashOk = $true; break }
        if ($try -lt $step.Tries) {
            Write-Host ('[警告] 第 ' + $try + ' 次写入失败（exit=' + $rc + '，多为芯片刚复位/串口被短暂占用），1.5 秒后重试...')
            Start-Sleep -Milliseconds 1500
        }
    }
    if ($flashOk) { break }
    if ($step.Speed -ne 460800) {
        Write-Host ('[警告] 波特率 ' + $step.Speed + ' 刷写失败，改用 460800 重试...')
    } else {
        Write-Host ('[错误] 烧录失败（exit=' + $rc + '）')
    }
}
if (-not $flashOk) {
    Write-Host ''
    Write-Host '[失败] 烧录未完成。排查顺序：① 确认没有其他程序占用该串口（串口监视器/Arduino IDE/终端）；② 重新插拔 USB 再跑一次；③ 换一个 USB 口或数据线；④ 按住板上 BOOT 再点一下 RESET 松开后重试。'
    exit 1
}
Write-Host ''
Write-Host '[完成] 固件写入成功并已重启。'
if ($fwBuildId) { Write-Host ('  - 刷后核对：网页设置页 / GET /api/system/build 的 buildId 应为 ' + $fwBuildId) }
Write-Host '  - 无线板（ESP32-P4-WIFI6-DB）：连热点 JIANG-P4-3can（默认密码 12345678），打开 http://192.168.4.1/'
Write-Host '  - 有线板（ESP32-P4-ETH-M）  ：打开 http://192.168.77.1/ 或串口日志里的 DHCP IP'
Write-Host '  - 首次启动（NVS 已清空）：请在网页选择车型（Model Y Legacy），选完自动重启。'
exit 0
