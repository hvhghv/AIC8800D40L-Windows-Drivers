#requires -Version 5.1
# Read-only. Never start the loader service, redirect a USB device or scan networks.
$ErrorActionPreference = 'Stop'
$loader = Join-Path $PSScriptRoot 'AIC8800Loader.exe'
$log = Join-Path $env:ProgramFiles 'AIC8800Loader\AIC8800Loader.log'

function Get-DeviceAdvice([string[]]$StatusLines, $Devices) {
    $ready = @($StatusLines -match '^8D81 MI_02 WLAN ready:').Count
    $boot = @($Devices | Where-Object { $_.DeviceID -match '&PID_8D80\\' })
    $runtime = @($Devices | Where-Object { $_.DeviceID -match '&PID_8D81\\' })
    # A ready sibling must never hide a waiting adapter, even if --status missed it.
    if ($boot.Count -or $StatusLines -match '^8D80 bootloader present') {
        if ($boot.Count -gt 1) {
            return "已有 $ready 个 WLAN 就绪，另有 $($boot.Count) 个 8D80。请先让成品卡独立启动，确认已切换为 8D81 后再接入自制板。"
        }
        return "已有 $ready 个 WLAN 就绪，仍有网卡处于 8D80 加载模式。请核对下方端口、加载驱动版本和设备问题码。"
    }
    if ($StatusLines -match '^8D81 present' -or $runtime.Count -gt $ready) {
        return "已有 $ready 个 WLAN 就绪，另有 8D81 尚未确认就绪。最多等 90 秒后复查 MI_02 驱动和 WLAN AutoConfig 服务。"
    }
    if ($StatusLines -match '^Previous 8D83' -or ($Devices | Where-Object { $_.DeviceID -match '&PID_8D83\\' })) {
        return "已有 $ready 个 8D81 WLAN 就绪，另检测到 8D83 固件。若为自制板，请给板子完全断电约 10 秒后再接回。"
    }
    if ($ready) {
        return "Windows 已注册 $ready 个 8D81 WLAN。请按端口确认目标网卡。服务完成后会停止，无需手动启动。"
    }
    if ($StatusLines -match '^No matching AIC board') {
        return '未检测到匹配的网卡。请检查供电和 USB 数据连接。'
    }
    return '无法确认网卡状态，请检查下方自检结果。'
}

function Get-UsbDetails($Device) {
    $props = @{}
    try {
        $keys = 'DEVPKEY_Device_LocationPaths','DEVPKEY_Device_DriverVersion','DEVPKEY_Device_DriverInfPath'
        foreach ($p in (Get-PnpDeviceProperty -InstanceId $Device.DeviceID -KeyName $keys)) {
            $props[$p.KeyName] = $p.Data
        }
    } catch { Write-Warning "无法读取 $($Device.DeviceID) 的驱动或位置。$($_.Exception.Message)" }
    $path = $props.DEVPKEY_Device_LocationPaths | Select-Object -First 1
    if ($path) { $path = $path -replace '#USBMI\(\d+\)$','' } else { $path = '未知端口' }
    [pscustomobject]@{
        Port = $path
        DeviceID = $Device.DeviceID
        IsChild = $Device.DeviceID -match '&MI_02\\'
        Driver = "$($Device.Service) $($props.DEVPKEY_Device_DriverVersion) $($props.DEVPKEY_Device_DriverInfPath)".Trim()
        Problem = $Device.ConfigManagerErrorCode
    }
}

function Show-Component($name, $service) {
    if (!$service) { Write-Warning "未找到 $name。"; return }
    "$name  $($service.State)  启动方式 $($service.StartMode)"
    if ($service.State -ne 'Running') { Write-Warning "$name 当前未运行，请检查该组件。" }
}

Write-Host 'AIC8800Loader 只读诊断'
# --status prints the target WLAN state independently of its process exit code.
[Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)
$status = @(& $loader --status)
$checkCode = $LASTEXITCODE
$devices = @()
try {
    $filter = "Present=TRUE AND (DeviceID LIKE 'USB%VID_A69C&PID_8D8%' OR DeviceID LIKE 'USB%VID_368B&PID_8D8%')"
    $devices = @(Get-CimInstance Win32_PnPEntity -Filter $filter |
        Where-Object { $_.DeviceID -match '^USB\\VID_(A69C&PID_8D8[03]|(A69C|368B)&PID_8D81(&MI_02)?)\\' })
} catch { Write-Warning "无法查询 USB 设备。$($_.Exception.Message)" }
Write-Host (Get-DeviceAdvice $status $devices)
$status
if ($status -match '^Registered peer: missing') {
    Write-Warning '已登记的成品卡未就绪，双卡模式将拒绝上传。请先让成品卡进入 WLAN。'
}
if ($status -match '^Registered peer: online') { Write-Host '已识别登记的成品卡。' }
if ($checkCode -ne 0) { Write-Warning "加载器自检失败，退出码 $checkCode。请检查以上错误。" }
if ($status -match '^Service not installed|USB trigger: missing') {
    Write-Warning '服务未安装或 USB 触发器配置异常。如需自动加载，请按 README 的安装说明操作。'
}
try {
    $sysDriver = Join-Path $env:SystemRoot 'System32\drivers\aicloadfw.sys'
    if (Test-Path -LiteralPath $sysDriver -PathType Leaf) {
        $hash = (Get-FileHash -LiteralPath $sysDriver -Algorithm SHA256).Hash
        switch ($hash) {
            '73F7ED1A6E6249C41A253B443DBF3D011862B88C83C2A6078F3DA2CD6C204BC1' { Write-Host '磁盘上的加载驱动与随包 .200 一致。' }
            'DB552A69DEB76C3E04809939E2637EDC6DB5B9A8A9EBB206F6901764FFC45DB7' { Write-Host '磁盘上的加载驱动为 .214。成品卡已正常工作时无需切换。' }
            default { Write-Host '磁盘上的加载驱动与随包版本不同。请以设备实际绑定版本为准。' }
        }
    }
    $installed = Join-Path $env:ProgramFiles 'AIC8800Loader\AIC8800Loader.exe'
    if ((Test-Path -LiteralPath $installed) -and
        (Get-FileHash -LiteralPath $loader).Hash -ne (Get-FileHash -LiteralPath $installed).Hash) {
        Write-Warning '已安装的服务与此目录不是同一版本。以上设备状态由当前目录的程序读取。'
    }
} catch { Write-Warning "无法核对系统文件。$($_.Exception.Message)" }
foreach ($d in ($devices | ForEach-Object { Get-UsbDetails $_ } | Sort-Object Port,IsChild)) {
    "端口 $($d.Port)  $($d.DeviceID)"
    "  驱动 $($d.Driver)  设备问题码 $($d.Problem)"
    if ($d.DeviceID -match '&PID_8D80\\' -and $d.Driver -match '\b12\.60\.30\.214\b') {
        Write-Warning '曾有成品卡在 .214 下停留在 8D80。若持续不切换，请先单独验证该卡的原厂加载驱动。'
    }
}
try {
    $svc = Get-CimInstance Win32_Service -Filter "Name='AIC8800Loader'"
    if ($svc) {
        "加载服务  $($svc.State)  启动方式 $($svc.StartMode)  退出码 $($svc.ExitCode) / $($svc.ServiceSpecificExitCode)"
        if ($svc.StartMode -eq 'Disabled') { Write-Warning '加载服务已禁用。请运行 install.bat 恢复按需启动。' }
    }
    Show-Component 'UsbDk' (Get-CimInstance Win32_SystemDriver -Filter "Name='UsbDk'")
    Show-Component 'WlanSvc' (Get-CimInstance Win32_Service -Filter "Name='WlanSvc'")
} catch { Write-Warning "无法查询驱动或系统服务。$($_.Exception.Message)" }

Write-Host ''
Write-Host "最近一次运行记录  $log"
try {
    $tail = @(Get-Content -LiteralPath $log -Encoding UTF8 -Tail 32)
    $last = $tail | Select-String ' \| Started$' | Select-Object -Last 1
    if ($last) { $tail = @($tail | Select-Object -Skip ($last.LineNumber - 1)) }
    $tail
    if ($tail -match ' \| Stopped with error$') {
        Write-Warning '上次任务未成功。请查看 Error 行。若有 Suppressed，请等待 60 秒后再断电重插。'
    } elseif ($tail -match ' \| Loaded \| 8D81 MI_02 WLAN:') {
        Write-Host '上次任务已上传固件，Windows 已注册 WLAN 接口。服务正常退出。'
    } elseif ($tail -match ' \| Already ready, skipped upload \| 8D81 MI_02 WLAN:') {
        Write-Host '上次检查时至少有一个 WLAN 已就绪，服务跳过了上传。请逐个核对当前端口。'
    } elseif ($tail -match ' \| Skipped:') {
        Write-Host '上次任务跳过了上传。请对照上方的当前设备标识和 Skipped 原因。'
    }
} catch { Write-Warning '暂时没有可读取的服务日志。请确认已安装服务，并在插入网卡后复查。' }
