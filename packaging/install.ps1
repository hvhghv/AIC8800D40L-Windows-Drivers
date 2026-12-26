#requires -Version 5.1
# Offline installer for the original 8D80 boot package and 8D81 MI_02 WLAN package.
# The service and its embedded firmware are managed by AIC8800Loader.exe.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2
$checkOnly = $false
$uninstall = $false
$quiet = $false
foreach ($argument in $args) {
    switch ($argument) {
        '-CheckOnly' { $checkOnly = $true }
        '-Uninstall' { $uninstall = $true }
        '-Quiet'     { $quiet = $true }
        '--quiet'    { $quiet = $true }
        default { [Console]::Error.WriteLine("不支持的参数 $argument"); exit 2 }
    }
}
if ($checkOnly -and $uninstall) { [Console]::Error.WriteLine('检查和卸载不能同时执行。'); exit 2 }

$package = $PSScriptRoot
$loader = Join-Path $package 'AIC8800Loader.exe'
$usbMsi = 'drivers\UsbDk_1.0.22_x64.msi'
$sys = Join-Path $env:SystemRoot 'System32'
$script:reboot = $false

# Pins identify the exact signed vendor packages. A clean Windows machine need
# not recognize loose INF files as signed until PnP imports their catalog.
$vendor = @{
    'drivers\boot\aicloadfw.inf' = '3683B1297DB07AE23398E4A80BAD36C966D08D7D292E8E2F7B398DC1B76E2887'
    'drivers\boot\aicloadfw.sys' = 'DB552A69DEB76C3E04809939E2637EDC6DB5B9A8A9EBB206F6901764FFC45DB7'
    'drivers\boot\aicloadfw.cat' = '043B7297EE0C24BD43D15915F4AC243357FA3616B5F87882A65E3FBABC3EBC1B'
    'drivers\wifi\aicusbwifi.inf' = '1BE9A6E52C3BA3AD9099AA69D3B5E9CB7E0D503981080D9B0E6EF2C043EE0B5F'
    'drivers\wifi\aicusbwifi.sys' = '26769D03AA031C4B7A10E275476E229772FD9E8657EF983902E83BBEFC6A9641'
    'drivers\wifi\aicusbwifi.cat' = 'A219C63F8302CDF9746EC01BA08C06B71FB1DAC76A74FC0A12A83B22B045E41B'
    $usbMsi = '91F6F695E1E13C656024E6D3B55620BF08D8835EF05EE0496935BA6BB62466A5'
}

function Confirm-OfflineFiles {
    $manifest = Join-Path $package 'SHA256SUMS.txt'
    $seen = @{}
    $required = @('AIC8800Loader.exe', 'install.ps1', 'uninstall.bat')
    if (!$uninstall) { $required += @('install.bat') + @($vendor.Keys) }
    foreach ($line in (Get-Content -LiteralPath $manifest -Encoding UTF8)) {
        if ($line -eq '') { continue }
        if ($line -notmatch '^([A-Fa-f0-9]{64})  (.+)$') { throw "清单格式错误，请重新解压安装包。" }
        $hash = $Matches[1]
        $name = $Matches[2]
        if ($name -match '(^|[\\/])\.\.?([\\/]|$)|[:/]|^\\' -or $seen.ContainsKey($name)) {
            throw "清单路径无效或重复 $name"
        }
        $seen[$name] = $true
        if ($uninstall -and $name -notin $required) { continue }
        $file = Join-Path $package $name
        if (!(Test-Path -LiteralPath $file -PathType Leaf)) { throw "安装包缺少文件 $name" }
        $actual = (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash
        if ($actual -ne $hash -or ($vendor.ContainsKey($name) -and $actual -ne $vendor[$name])) {
            throw "文件 SHA-256 不匹配 $name"
        }
    }
    foreach ($key in $required) {
        if (!$seen.ContainsKey($key)) { throw "清单缺少必要项目 $key" }
    }
    if ($uninstall) { return }
    foreach ($name in @('drivers\boot\aicloadfw.cat', 'drivers\wifi\aicusbwifi.cat', $usbMsi)) {
        $sig = Get-AuthenticodeSignature -LiteralPath (Join-Path $package $name)
        if ($sig.Status -ne 'Valid') { throw "签名验证失败 $name ($($sig.Status))。请检查系统时间和受信任的根证书。" }
    }
    Write-Host '离线包 SHA-256、AIC 驱动目录签名及 UsbDk MSI 签名均已通过。'
}

function Test-UsbDkRuntime {
    $service = Test-Path -LiteralPath 'HKLM:\SYSTEM\CurrentControlSet\Services\UsbDk'
    $dll = Test-Path -LiteralPath (Join-Path $sys 'UsbDkHelper.dll') -PathType Leaf
    $driver = Test-Path -LiteralPath (Join-Path $sys 'drivers\UsbDk.sys') -PathType Leaf
    if ($service -and $dll -and $driver) { return $true }
    $registered = @(Get-ItemProperty -Path 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\*',
        'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\*' -Name DisplayName -ErrorAction SilentlyContinue |
        Where-Object { $_.DisplayName -like 'UsbDk*' })
    if ($service -or $dll -or $driver -or $registered.Count) {
        throw '已有 UsbDk 安装不完整，已保留原有文件。请先修复原安装并重启后再试。'
    }
    return $false
}

function Install-UsbDkRuntime {
    if (Test-UsbDkRuntime) { Write-Host '保留现有 UsbDk。'; return }
    Write-Host '安装 UsbDk x64 1.0.22。'
    $file = Join-Path $package $usbMsi
    $proc = Start-Process -FilePath (Join-Path $sys 'msiexec.exe') -ArgumentList ('/i "' + $file + '" /qn /norestart') -WindowStyle Hidden -PassThru -Wait
    if ($proc.ExitCode -in 3010,1641) { $script:reboot = $true; return }
    if ($proc.ExitCode -ne 0) { throw "UsbDk 安装失败，Windows Installer 返回 $($proc.ExitCode)。" }
    if (!(Test-UsbDkRuntime)) { throw '未检测到 UsbDk 的驱动及运行库。' }
}

function Add-AicDriver([string]$relative, [string]$target) {
    # Both vendor INFs also support other vendors' adapters. /install would
    # affect every matched present device. Stage only if another ID matches.
    $file = Join-Path $package $relative
    $supported = foreach ($line in (Get-Content -LiteralPath $file)) {
        if ($line -match '^\s*%[^%]+%\s*=[^,]+,\s*(USB\\[^\s,;]+)') { $Matches[1] }
    }
    if ($target -notin $supported) { throw "INF 未找到目标 ID $target" }
    $found = $false
    $other = $false
    foreach ($item in (Get-CimInstance -ClassName Win32_PnPEntity -Filter 'Present = TRUE' -Property HardwareID)) {
        foreach ($id in $item.HardwareID) {
            if ($id -eq $target) { $found = $true }
            elseif ($id -in $supported) { $other = $true }
        }
    }
    $tool = Join-Path $sys 'pnputil.exe'
    Write-Host "添加驱动 $relative"
    if ($found -and !$other) {
        & $tool /add-driver $file /install
        if ($LASTEXITCODE -eq 259) {
            # Re-enumeration can remove the target during this command.
            & $tool /add-driver $file
        }
    } else {
        & $tool /add-driver $file
        if ($other) { Write-Host '另有匹配该包的设备，只将驱动放入驱动库。需要时请重新插入自制板。' }
    }
    if ($LASTEXITCODE -in 3010,3011,1641) { $script:reboot = $true; return }
    if ($LASTEXITCODE -ne 0) { throw "添加驱动失败 $relative (PnPUtil $LASTEXITCODE)。" }
}

function Invoke-LoaderSetup {
    if ($uninstall) {
        & $loader --uninstall
        if ($LASTEXITCODE -ne 0) { throw "服务卸载失败，返回 $LASTEXITCODE。" }
        return
    }
    Install-UsbDkRuntime
    if ($script:reboot) { return }
    & $loader --check
    if ($LASTEXITCODE -ne 0) { throw "加载器自检失败，请检查已有 UsbDk 兼容性。返回 $LASTEXITCODE。" }
    # Stage runtime first so firmware may switch USB identities immediately.
    Add-AicDriver 'drivers\wifi\aicusbwifi.inf' 'USB\VID_A69C&PID_8D81&MI_02'
    Add-AicDriver 'drivers\boot\aicloadfw.inf' 'USB\VID_A69C&PID_8D80'
    if ($script:reboot) { return }
    & $loader --install
    if ($LASTEXITCODE -ne 0) { throw "服务安装失败，返回 $LASTEXITCODE。" }
}

try {
    Confirm-OfflineFiles
    if ($checkOnly) { Write-Host 'PASS (-CheckOnly)'; exit 0 }
    if (![Environment]::Is64BitOperatingSystem -or $env:PROCESSOR_ARCHITECTURE -eq 'ARM64' -or $env:PROCESSOR_ARCHITEW6432 -eq 'ARM64') {
        throw '本包适用于 Windows x64。'
    }
    $principal = [Security.Principal.WindowsPrincipal]::new([Security.Principal.WindowsIdentity]::GetCurrent())
    if (!$principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator) -or ![Environment]::Is64BitProcess) {
        $shellDir = if ([Environment]::Is64BitProcess) { $sys } else { Join-Path $env:SystemRoot 'Sysnative' }
        $shell = Join-Path $shellDir 'WindowsPowerShell\v1.0\powershell.exe'
        $options = '-NoProfile -NonInteractive -File "' + $PSCommandPath + '"'
        if ($uninstall) { $options += ' -Uninstall' }
        if ($quiet) { $options += ' -Quiet' }
        $child = Start-Process -FilePath $shell -ArgumentList $options -Verb RunAs -WindowStyle Hidden -Wait -PassThru
        if ($child.ExitCode -eq 3010) { $script:reboot = $true }
        elseif ($child.ExitCode -ne 0) { throw "管理员进程返回 $($child.ExitCode)。请在管理员终端运行以查看详细错误。" }
    } else {
        Invoke-LoaderSetup
    }
    if ($script:reboot) { Write-Warning '系统需要重启。请自行重启后再次运行 install.bat 完成安装。'; exit 3010 }
    if ($uninstall) { Write-Host '已卸载加载服务，保留共享驱动和 UsbDk。' }
    else { Write-Host '已安装按需启动服务。可用 AIC8800Loader.exe --status 确认无线接口状态。' }
    exit 0
} catch {
    [Console]::Error.WriteLine("失败，$($_.Exception.Message)")
    if ($script:reboot) { Write-Warning '系统还需要重启，请自行重启后再试。' }
    exit 1
}
