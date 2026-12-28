# Run from any working directory. An existing verified firmware copy works offline.
[CmdletBinding()]
param([switch]$CheckOnly, [switch]$FetchFirmware)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$root = $PSScriptRoot
$revision = '3d00b5396bd1a177dfb94e0cd34aee876aa235fd'
$firmwareDir = Join-Path $root 'firmware'
$firmwareUri = "https://raw.githubusercontent.com/gtxaspec/aic8800-wifi/$revision/USB/driver_fw/fw/aic8800D80"
# The order is also the byte layout expected by the ROM loader.
$firmware = [ordered]@{
    'fw_patch_table_8800d80_u02.bin' = 'fc1cb49136b840ec60f18d363ccd82621ef0f462db71cf8bc670b85525e2eaa8'
    'fw_adid_8800d80_u02.bin'        = 'a526cbd02fcdc495f049f3ad6b5933cb08cd984b16790c716a060d582fee1a56'
    'fw_patch_8800d80_u02.bin'       = '8249567fdeb544e963fd4579bcff52e623c02a06b4392aecb1e2662b11392903'
    'fw_patch_8800d80_u02_ext0.bin'  = 'b463647ae1f4aaac8ab72b5af24137c02da844aba0eced0668eb09eec2d5b14a'
    'fmacfw_8800d80_u02_ipc.bin'       = '0e558ca064cffadb8d2b5f3c34a00f284c5731d6a28c6e4148cd0f1a1a479028'
}
$bundleHash = '11b93e8ee52604195dd8308b40fa08098e01f90287cfaac36bca0af9d0e8a3dd'

function Read-FirmwareBundle([hashtable]$staged) {
    $stream = [IO.MemoryStream]::new()
    try {
        foreach ($name in $firmware.Keys) {
            $path = Join-Path $firmwareDir $name
            if ($staged.ContainsKey($name)) { $path = $staged[$name] }
            if (![IO.File]::Exists($path)) { throw "Missing $path. Run .\build.ps1 -FetchFirmware -CheckOnly." }
            if ((Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ne $firmware[$name]) {
                throw "Firmware SHA-256 mismatch for $name (gtxaspec/aic8800-wifi $revision)"
            }
            $bytes = [IO.File]::ReadAllBytes($path)
            $stream.Write($bytes, 0, $bytes.Length)
        }
        $stream.Position = 0
        if ($stream.Length -ne 384668 -or (Get-FileHash -InputStream $stream -Algorithm SHA256).Hash -ne $bundleHash) {
            throw 'Unexpected U02 IPC firmware bundle length or SHA-256'
        }
        return ,$stream.ToArray()
    } finally {
        $stream.Dispose()
    }
}

function Get-FirmwareBundle {
    # Stage all downloads on the same volume. Validate the full set before replacing any file.
    $staged = @{}
    $protocol = [Net.ServicePointManager]::SecurityProtocol
    try {
        foreach ($name in $firmware.Keys) {
            $path = Join-Path $firmwareDir $name
            if (!$FetchFirmware -and ($CheckOnly -or [IO.File]::Exists($path))) { continue }
            [IO.Directory]::CreateDirectory($firmwareDir) | Out-Null
            [Net.ServicePointManager]::SecurityProtocol = $protocol -bor [Net.SecurityProtocolType]::Tls12
            $staged[$name] = "$path.$([guid]::NewGuid().ToString('N')).tmp"
            Write-Host "Fetching $firmwareUri/$name"
            Invoke-WebRequest -UseBasicParsing -Uri "$firmwareUri/$name" -MaximumRedirection 0 -TimeoutSec 60 -OutFile $staged[$name]
        }
        $bundle = Read-FirmwareBundle $staged
        foreach ($name in $staged.Keys) {
            $path = Join-Path $firmwareDir $name
            if ([IO.File]::Exists($path)) {
                [IO.File]::Replace($staged[$name], $path, [NullString]::Value)
            } else {
                [IO.File]::Move($staged[$name], $path)
            }
        }
        return ,$bundle
    } finally {
        [Net.ServicePointManager]::SecurityProtocol = $protocol
        foreach ($temp in $staged.Values) {
            if ([IO.File]::Exists($temp)) { Remove-Item -LiteralPath $temp -Force }
        }
    }
}

$drivers = [ordered]@{
    'boot\aicloadfw.inf'       = '927ff1a408469f9231a6e07ba2b8d2111f230b80505b2b4a6032c9f97ae33dfd'
    'boot\aicloadfw.cat'       = 'e1c2b42d287f4b058949ca8a20c3a947cec7b34da12f1a4a17fef04bc80091f6'
    'boot\aicloadfw.sys'       = '73f7ed1a6e6249c41a253b443dbf3d011862b88c83c2a6078f3da2cd6c204bc1'
    'wifi\aicusbwifi.inf'      = '1be9a6e52c3ba3ad9099aa69d3b5e9cb7e0d503981080d9b0e6ef2c043ee0b5f'
    'wifi\aicusbwifi.cat'      = 'a219c63f8302cdf9746ec01ba08c06b71fb1dac76a74fc0a12a83b22b045e41b'
    'wifi\aicusbwifi.sys'      = '26769d03aa031c4b7a10e275476e229772fd9e8657ef983902e83bbefc6a9641'
    'UsbDk_1.0.22_x64.msi'    = '91f6f695e1e13c656024e6d3b55620bf08d8835ef05ee0496935ba6bb62466a5'
}
function Assert-InputHashes([string]$dir, $expected) {
    foreach ($key in $expected.Keys) {
        $file = Join-Path $dir $key
        if (!(Test-Path -LiteralPath $file -PathType Leaf) -or
            (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ne $expected[$key]) {
            throw "Missing or modified input: $file"
        }
    }
}
$bundle = Get-FirmwareBundle
Assert-InputHashes "$root\drivers" $drivers
Write-Output "Verified 5 gtxaspec/aic8800-wifi U02 IPC files ($revision), 2 signed driver packages and the UsbDk x64 MSI."
if ($CheckOnly) {return}

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (!(Test-Path -LiteralPath $vswhere)) { throw 'Install Visual Studio 2019 or later with the MSVC x64 tools and Windows SDK.' }
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'Visual Studio C++ x64 tools not found' }
$build = Join-Path $root 'build'
$dist = Join-Path $root 'dist'
[IO.Directory]::CreateDirectory($build) | Out-Null
# The resource compiler and ROM tests read the same ordered bundle.
$image = Join-Path $build 'firmware.bin'
[IO.File]::WriteAllBytes($image, $bundle)
if ((Get-FileHash -LiteralPath $image -Algorithm SHA256).Hash -ne $bundleHash) { throw 'Firmware bundle write failed' }
'101 RCDATA "firmware.bin"' | Set-Content -LiteralPath "$build\firmware.rc" -Encoding ascii
$oldVc = $env:AIC_VCVARS
Push-Location -LiteralPath $root
try {
    $env:AIC_VCVARS = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
    & $env:ComSpec /d /c 'compile.cmd'
    if ($LASTEXITCODE -ne 0) {throw "Build failed ($LASTEXITCODE)"}
} finally {
    $env:AIC_VCVARS = $oldVc
    Pop-Location
}
# Only explicitly listed inputs go into the deployable bundle.
$files = [ordered]@{
    'AIC8800Loader.exe' = "$build\AIC8800Loader.exe"
    'Install-Dual.bat' = "$root\packaging\Install-Dual.bat"
    'Start-Dual.cmd' = "$root\packaging\Start-Dual.cmd"
    'Start-Dual.ps1' = "$root\packaging\Start-Dual.ps1"
    'Repair-Boot-200.cmd' = "$root\packaging\Repair-Boot-200.cmd"
    'Repair-Boot-200.ps1' = "$root\packaging\Repair-Boot-200.ps1"
    'install.bat' = "$root\packaging\install.bat"
    'install.ps1' = "$root\packaging\install.ps1"
    'diagnose.bat' = "$root\packaging\diagnose.bat"
    'diagnose.ps1' = "$root\packaging\diagnose.ps1"
    'uninstall.bat' = "$root\packaging\uninstall.bat"
    'README.md' = "$root\README.md"
    'NOTICE.md' = "$root\NOTICE.md"
    'LICENSE' = "$root\LICENSE"
}
foreach($key in $drivers.Keys) { $files["drivers\$key"] = "$root\drivers\$key" }
$lines = foreach ($key in $files.Keys) {
    $dest = Join-Path $dist $key
    [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($dest)) | Out-Null
    [IO.File]::Copy($files[$key], $dest, $true)
    '{0}  {1}' -f (Get-FileHash -Algorithm SHA256 -LiteralPath $dest).Hash, $key
}
[IO.File]::WriteAllLines("$dist\SHA256SUMS.txt", [string[]]$lines, [Text.Encoding]::ASCII)
# Run checks in a separate process so an installer exit never ends the build host.
& "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe" -NoLogo -NoProfile -NonInteractive -File "$dist\install.ps1" -CheckOnly
if ($LASTEXITCODE -ne 0) {throw 'Deployment package check failed'}
& "$root\package.ps1"

