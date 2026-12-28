#requires -Version 5.1
# Guidance only. Windows Device Manager performs any user-selected update.
$ErrorActionPreference = 'Stop'
$bootDir = Join-Path $PSScriptRoot 'drivers\boot'
$inf = Join-Path $bootDir 'aicloadfw.inf'
$pins = @{
    'aicloadfw.inf' = '927FF1A408469F9231A6E07BA2B8D2111F230B80505B2B4A6032C9F97AE33DFD'
    'aicloadfw.sys' = '73F7ED1A6E6249C41A253B443DBF3D011862B88C83C2A6078F3DA2CD6C204BC1'
    'aicloadfw.cat' = 'E1C2B42D287F4B058949CA8A20C3A947CEC7B34DA12F1A4A17FEF04BC80091F6'
}

function Get-Port([string]$id) {
    (Get-PnpDeviceProperty -InstanceId $id -KeyName DEVPKEY_Device_LocationPaths).Data | Select-Object -First 1
}

function Get-RepairTarget {
    $devices = @(Get-CimInstance Win32_PnPEntity -Filter 'Present=TRUE' | Where-Object {
        $_.Service -in 'aicloadfw','aicusbwifi' -or $_.DeviceID -match '^USB\\VID_(A69C|368B)&PID_'
    })
    if ($devices.Count -ne 1 -or $devices[0].DeviceID -notmatch '^USB\\VID_A69C&PID_8D80\\[^\\]+$' -or
        $devices[0].Service -ne 'aicloadfw') {
        throw '需要单独接入一块持续停在 AIC Load Fw Driver 的成品卡。请先拔下自制板和其他 AIC 网卡。'
    }
    $id = $devices[0].DeviceID
    $port = Get-Port $id
    if (!$port) { throw '无法确认 USB 端口。' }
    $ver = (Get-PnpDeviceProperty -InstanceId $id -KeyName DEVPKEY_Device_DriverVersion).Data
    if ($ver -ne '12.60.30.214') { throw "当前加载驱动版本为 $ver。本向导仅用于从 12.60.30.214 切换到 12.60.30.200。" }
    if (Get-Process -Name AIC8800Loader -ErrorAction SilentlyContinue) { throw '加载器正在运行。请等它退出后再试。' }
    [pscustomobject]@{Id=$id; Port=$port; Version=$ver}
}

try {
    if ($args.Count -or $env:PROCESSOR_ARCHITECTURE -ne 'AMD64') { throw '请在 Windows x64 下双击 Repair-Boot-200.cmd。' }
    foreach ($name in $pins.Keys) {
        if ((Get-FileHash -LiteralPath (Join-Path $bootDir $name) -Algorithm SHA256).Hash -ne $pins[$name]) {
            throw "随包 .200 驱动文件校验失败 $name"
        }
    }
    $sig = Get-AuthenticodeSignature -LiteralPath (Join-Path $bootDir 'aicloadfw.cat')
    if ($sig.Status -ne 'Valid' -or $sig.SignerCertificate.Subject -notmatch '(^|,\s*)O=Microsoft Corporation(,|$)') {
        throw '.200 驱动目录未通过微软签名验证。'
    }
    $target = Get-RepairTarget
    Write-Host "设备实例 $($target.Id)`n位置路径 $($target.Port)`n当前加载驱动 $($target.Version)"
    Write-Host '仅当已拔下自制板、成品卡单独插入后仍持续停在 8D80 时继续。两块卡可能共用相同标识和系统驱动文件。'
    Write-Host '1. 在设备管理器中打开 AIC Load Fw Driver 的属性，在「详细信息」逐项核对设备实例路径和位置路径。若有差异请取消。'
    Write-Host '2. 仅对该设备选择「更新驱动程序」→「浏览我的电脑以查找驱动程序」→「让我从计算机上的可用驱动程序列表中选取」→「从磁盘安装」。'
    Write-Host "3. 选择下方 INF 和 AIC Load Fw Driver，确认签名有效。不要卸载设备、删除驱动或修改 Wi-Fi 接口。`n$inf"
    Write-Host '4. 在设备管理器完成操作后回到这里复查。期间不要插拔网卡。'
    if ((Read-Host '确认只有故障成品卡在线，复制 INF 路径到剪贴板并以管理员身份打开设备管理器？输入 Y 继续，其他键取消') -ne 'Y') {
        Write-Host '已取消。'
        exit 0
    }
    $current = Get-RepairTarget
    if ($target.Id -ne $current.Id -or $target.Port -ne $current.Port) { throw '目标设备或 USB 端口已变化。' }
    try { Set-Clipboard -Value $inf } catch { Write-Warning '剪贴板不可用，请手动复制上方路径。' }
    $sys = Join-Path $env:SystemRoot 'System32'
    Start-Process -FilePath (Join-Path $sys 'mmc.exe') -ArgumentList ('"' + (Join-Path $sys 'devmgmt.msc') + '"') -Verb RunAs -WindowStyle Normal
    [void](Read-Host '完成或取消操作后，请等待约 10 秒，按回车只读复查')
    $runtime = @(Get-PnpDevice -PresentOnly | Where-Object {
        $_.InstanceId -match '^USB\\VID_(A69C|368B)&PID_8D81\\' -and (Get-Port $_.InstanceId) -eq $target.Port
    })
    $version = (Get-PnpDeviceProperty -InstanceId $target.Id -KeyName DEVPKEY_Device_DriverVersion -ErrorAction SilentlyContinue).Data
    Write-Host "原 8D80 实例记录的加载驱动版本为 $version"
    if ($version -ne '12.60.30.200') { Write-Warning '尚未确认已切换至 .200。若系统提示需要重启，请重启后复查。' }
    if ($runtime.Count -eq 1) {
        Write-Host "同一端口已出现 $($runtime[0].InstanceId)。请运行 diagnose.bat 确认 WLAN 是否就绪。"
    } else {
        Write-Warning '原端口尚未确认切换到 8D81。请运行 diagnose.bat 检查当前设备和问题码。'
    }
} catch {
    [Console]::Error.WriteLine("向导已停止。$($_.Exception.Message)")
    exit 1
}
