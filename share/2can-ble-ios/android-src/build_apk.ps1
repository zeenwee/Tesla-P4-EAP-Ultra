# 2026-12-26：一键构建 2CAN 蓝牙控制 Android APK（重新生成内嵌控制页 + Gradle 离线打包）
$ErrorActionPreference = 'Stop'
$proj = $PSScriptRoot
$root = Split-Path -Parent $proj

# 1) 重新生成内嵌控制页（dashboard_source.html + ble_control_bridge_android.js）
python (Join-Path $root 'web\_make_ble_android_page.py')
if ($LASTEXITCODE -ne 0) { throw '生成内嵌控制页失败' }

# 2) 定位本机缓存的 Gradle 8.14.3 / JDK 17
$gradle = Join-Path $env:USERPROFILE '.gradle\wrapper\dists\gradle-8.14.3-all\10utluxaxniiv4wxiphsi49nj\gradle-8.14.3\bin\gradle.bat'
if (-not (Test-Path -LiteralPath $gradle)) { throw "未找到 Gradle: $gradle" }
if (-not $env:JAVA_HOME -or -not (Test-Path -LiteralPath (Join-Path $env:JAVA_HOME 'bin\java.exe'))) {
    $env:JAVA_HOME = 'C:\Users\zeenw\AppData\Local\Java\jdk-17.0.2'
}

# 3) 打包 release（debug 证书签名，可直接侧载安装）
& $gradle -p $proj assembleRelease --offline --console=plain
if ($LASTEXITCODE -ne 0) { throw "Gradle 构建失败 exit=$LASTEXITCODE" }

# 4) 输出到 release 目录
$src = Join-Path $proj 'app\build\outputs\apk\release\app-release.apk'
$dstDir = Join-Path $root 'release'
New-Item -ItemType Directory -Force -Path $dstDir | Out-Null
$dst = Join-Path $dstDir 'JIANG-2CAN-BLE控制-Android-v1.0.apk'
Copy-Item -LiteralPath $src -Destination $dst -Force
$hash = (Get-FileHash -LiteralPath $dst -Algorithm SHA256).Hash.ToLower()
$bytes = (Get-Item -LiteralPath $dst).Length
"APK     : $dst"
"bytes   : $bytes"
"sha256  : $hash"
