# Package explicit files only. Exclude build intermediates and earlier archives.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
$root = $PSScriptRoot
$dist = Join-Path $root 'dist'
$release = @('AIC8800Loader.exe','README.md','NOTICE.md','LICENSE',
    'install.bat','uninstall.bat','install.ps1','SHA256SUMS.txt',
    'drivers\boot\aicloadfw.inf','drivers\boot\aicloadfw.cat','drivers\boot\aicloadfw.sys',
    'drivers\wifi\aicusbwifi.inf','drivers\wifi\aicusbwifi.cat','drivers\wifi\aicusbwifi.sys',
    'drivers\UsbDk_1.0.22_x64.msi')
$project = @('build.ps1','compile.cmd','package.ps1','README.md','NOTICE.md','LICENSE',
    'firmware\fw_patch_table_8800d80_u02.bin','firmware\fw_adid_8800d80_u02.bin',
    'firmware\fw_patch_8800d80_u02.bin','firmware\fw_patch_8800d80_u02_ext0.bin',
    'firmware\fmacfw_8800d80_u02_ipc.bin',
    'packaging\install.bat','packaging\install.ps1','packaging\uninstall.bat',
    'tests\verify.ps1','tests\scan.ps1','tests\board_tests.cpp','tests\rom_tests.cpp')
$project += @(Get-ChildItem -LiteralPath "$root\src" -File |
    Where-Object { $_.Extension -in '.hpp','.cpp' } |
    Sort-Object Name | ForEach-Object { "src\$($_.Name)" })
foreach ($file in $release) {
    if ($file.StartsWith('drivers\')) { $project += $file }
    $project += "dist\$file"
}
if (Test-Path -LiteralPath "$root\tests\hotplug.txt") { $project += 'tests\hotplug.txt' }

function Write-ReleaseArchive([string]$source,[string]$name,[string]$folder,[string[]]$files) {
    $path = Join-Path $root $name
    $temp = "$path.$([guid]::NewGuid().ToString('N')).tmp"
    $zip = [IO.Compression.ZipFile]::Open($temp, [IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($entry in $files) {
            $file = Join-Path $source $entry
            $relative = "$folder/" + $entry.Replace('\','/')
            [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $file, $relative) | Out-Null
        }
    } finally { $zip.Dispose() }
    if ([IO.File]::Exists($path)) { [IO.File]::Replace($temp,$path,[NullString]::Value) }
    else { [IO.File]::Move($temp,$path) }
    Get-FileHash -Algorithm SHA256 -LiteralPath $path | Format-List Path,Hash
}
Write-ReleaseArchive $dist 'AIC8800Loader-offline-x64.zip' 'AIC8800Loader-x64' $release
Write-ReleaseArchive $root 'AIC8800Loader-x64.zip' 'AIC8800Loader' $project
