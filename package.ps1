# Package explicit files only. Exclude build intermediates and earlier archives.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
$root = $PSScriptRoot
$dist = Join-Path $root 'dist'
$release = @('AIC8800Loader.exe','README.md','NOTICE.md','LICENSE',
    'Install-Dual.bat','Start-Dual.cmd','Start-Dual.ps1','Repair-Boot-200.cmd','Repair-Boot-200.ps1',
    'install.bat','uninstall.bat','install.ps1','diagnose.bat','diagnose.ps1','SHA256SUMS.txt',
    'drivers\boot\aicloadfw.inf','drivers\boot\aicloadfw.cat','drivers\boot\aicloadfw.sys',
    'drivers\wifi\aicusbwifi.inf','drivers\wifi\aicusbwifi.cat','drivers\wifi\aicusbwifi.sys',
    'drivers\UsbDk_1.0.22_x64.msi')

function Write-ReleaseArchive([string]$name,[string]$folder) {
    $path = Join-Path $root $name
    $temp = "$path.$([guid]::NewGuid().ToString('N')).tmp"
    $zip = [IO.Compression.ZipFile]::Open($temp, [IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($entry in $release) {
            $file = Join-Path $dist $entry
            $relative = "$folder/" + $entry.Replace('\','/')
            [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $file, $relative) | Out-Null
        }
    } finally { $zip.Dispose() }
    if ([IO.File]::Exists($path)) { [IO.File]::Replace($temp,$path,[NullString]::Value) }
    else { [IO.File]::Move($temp,$path) }
    Get-FileHash -Algorithm SHA256 -LiteralPath $path | Format-List Path,Hash
}
Write-ReleaseArchive 'AIC8800Loader-offline-x64.zip' 'AIC8800Loader-x64'
Write-ReleaseArchive 'AIC8800Loader-x64.zip' 'dist'
