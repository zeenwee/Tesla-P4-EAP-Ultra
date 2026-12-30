[CmdletBinding()]
param(
    [ValidateSet('rev3', 'legacy', 'both')]
    [string]$SiliconRevision = 'rev3',
    # c6 = 原厂 stock ESP-Hosted（ETH-M / C6 通用，默认）；
    # c5 = 链接 tools/patch_c5_hosted.py 生成的 transport_drv_c5.o，接受 ESP32-C5 从机（ESP32-P4-WIFI6-DB）。
    [ValidateSet('c6', 'c5')]
    [string]$HostedSlave = 'c6',
    [switch]$Clean
)

# p4can-pure-edition-ethm build script
# Reference: ldchenzee/P4CAN-PureEdition (src/P4-CAN-Universal-v3.29.3)
# Target   : Waveshare ESP32-P4-ETH-M (ESP32-P4, 32MB flash, IP101 RJ45, 3x SN65HVD230)
# Runtime board dispatch: ETH-M / Wi-Fi C6 / Wi-Fi C5. Both variants share a build stamp.
# 注：核心 3.3.12 预编译 esp_hosted 只接受 C6（chip id 13）；C5 板（ESP32-P4-WIFI6-DB）需用
#     -HostedSlave c5 编出 rev3-c5 变体（替换 transport_drv.c.obj，旧版 C6 会走不匹配分支）。
# Flash（2026-12-27 起分变体）：
#   rev3-c5（ETH-M 32MB / WIFI6-DB C5 32MB）→ FlashSize=32M + app5M_fat24M_32MB（4.8MB APP ×2 / 22MB FAT）
#   rev3 / legacy（C6 无线板 16MB，原厂 stock ESP-Hosted）→ FlashSize=16M + app3M_fat9M_16MB（3MB APP ×2 / 9.9MB FAT，含 OTA）
#   32MB 版的 rev3（C6）已废弃：C6 板只有 16MB Flash，32MB 整片镜像刷不进去。

$ErrorActionPreference = 'Stop'
$toolchain = Join-Path (Split-Path $PSScriptRoot -Parent) 'toolchain'
$cli = Join-Path $toolchain 'arduino-cli.exe'
$dataDirectory = Join-Path $toolchain 'arduino15'
if (!(Test-Path -LiteralPath $cli -PathType Leaf) -or
    !(Test-Path -LiteralPath $dataDirectory -PathType Container)) {
    throw 'Workspace Arduino CLI and ESP32 platform required in ..\toolchain'
}

$sketch = Join-Path $PSScriptRoot 'P4-CAN-Universal-v3.29.3'
$variants = if ($SiliconRevision -eq 'both') { @('rev3', 'legacy') } else { @($SiliconRevision) }
if ($HostedSlave -eq 'c5') {
    if ($SiliconRevision -ne 'rev3') { throw 'HostedSlave=c5 只支持 -SiliconRevision rev3' }
    $variants = @('rev3-c5')
}
$trace = Join-Path $PSScriptRoot 'tools/build_identity.py'
& python -B (Join-Path $sketch 'tools/build_dashboard.py')
if ($LASTEXITCODE) { throw 'Dashboard build failed' }
$stamp = & python -B $trace stamp
if ($LASTEXITCODE -or $stamp -notmatch '^B\d{8}_\d{6}_\d{3}_[0-9a-f]{12}$') { throw 'Build stamp generation failed' }
Write-Host "Build: $stamp (UTC+08:00)"
$previousDataDirectory = $env:ARDUINO_DIRECTORIES_DATA
try {
    $env:ARDUINO_DIRECTORIES_DATA = $dataDirectory
    # C5 从机：用上游同款补丁对象覆盖 esp_hosted 库里的 transport_drv.c.obj（接受 chip id 23 / esp32c5）
    $c5Object = $null
    if ($HostedSlave -eq 'c5') {
        $c5Object = Join-Path $PSScriptRoot 'build/c5_hosted/transport_drv_c5.o'
        & python -B (Join-Path $PSScriptRoot 'tools/patch_c5_hosted.py') --out $c5Object
        if ($LASTEXITCODE) { throw 'C5 hosted patch failed' }
    }
    foreach ($v in $variants) {
        $chipVariant = if ($v -like 'rev3*') { 'postv3' } else { 'prev3' }
        # rev3-c5 = ETH-M(32MB) + C5 无线板(32MB)；rev3 / legacy（C6 无线板）= 16MB Flash
        if ($v -eq 'rev3-c5') {
            $flashSize = '32M'; $partitionScheme = 'app5M_fat24M_32MB'
        } else {
            $flashSize = '16M'; $partitionScheme = 'app3M_fat9M_16MB'
        }
        $board = "esp32:esp32:esp32p4:ChipVariant=$chipVariant,FlashSize=$flashSize,PartitionScheme=$partitionScheme,PSRAM=enabled,USBMode=hwcdc,CDCOnBoot=cdc,FlashMode=qio,DebugLevel=none"
        $buildDirectory = Join-Path $PSScriptRoot "build/cache/$v"
        $outputDirectory = Join-Path $PSScriptRoot "build/local/$v"
        Write-Host "FQBN: $board (HostedSlave=$HostedSlave)"
        # 编译提速（2026-12-19）：
        # 1) 并行编译全部 CPU 核心（之前默认单线程，16 核只用到 1 核）
        # 2) 不再把每次变化的 -DP4_BUILD_STAMP 塞进 compiler.cpp.extra_flags：
        #    那会让 build.options.json 每次变化，arduino-cli 判定缓存全失效 → 全量重编 core。
        #    改为每次只重写独立的 src/build_stamp.c（极小 C 文件），只重编它 + 链接。
        & python -B $trace write-stamp $stamp $v
        if ($LASTEXITCODE) { throw "Write build stamp failed: $v" }
        # 通用固件把 ESP-Hosted SDIO 配置写入包一层 --wrap，以便 C5 板运行时覆盖 20MHz SDIO 时钟
        # （原参考工程 C5 版用外部补丁对象实现；见 src/p4_hosted_clock.c / hosted_clock_patch.h）。
        # c5 变体再额外把 transport_drv_c5.o 加到链接命令末尾，覆盖库内同名成员。
        $elfExtra = '-Wl,--wrap=esp_hosted_sdio_set_config'
        if ($c5Object) { $elfExtra = $elfExtra + ' ' + ($c5Object -replace '\\', '/') }
        $compileArgs = @('compile', '--fqbn', $board, '--build-path', $buildDirectory, '--output-dir', $outputDirectory, '--warnings', 'none',
            '--jobs', '0',
            '--build-property', "compiler.c.elf.extra_flags=$elfExtra")
        if ($Clean) { $compileArgs += '--clean' }
        & $cli @compileArgs $sketch
        if ($LASTEXITCODE) { exit $LASTEXITCODE }
        & python -B $trace record $v $stamp $board
        if ($LASTEXITCODE) { throw "Identity check failed: $v" }
        Write-Host "Build outputs ($v): $outputDirectory"
    }
} finally {
    $env:ARDUINO_DIRECTORIES_DATA = $previousDataDirectory
}
