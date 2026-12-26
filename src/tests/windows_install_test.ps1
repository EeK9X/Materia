# windows_install_test.ps1 <build dir> -- runs windows_install_test.exe on real Windows with made-up downloads: a Luma zip
# (compressed, 60 MB, the layout of Luma 3.x) and a setup .exe with a zip inside, like ReShade's.
param([string]$Build)
$ErrorActionPreference = 'Stop'
$B = (Resolve-Path $Build).Path; $T = Join-Path $env:RUNNER_TEMP 'materia test'
New-Item -ItemType Directory -Force "$T\Materia", "$T\game\End\Binaries\Win64", "$T\docs", "$T\dl", "$T\src\Luma\Bin\DXC", "$T\src\Luma\Bin\DLSS", "$T\src\Luma\Shaders", "$T\src\Luma\Licenses", "$T\rs" | Out-Null
Copy-Item "$B\Materia.exe", "$B\version.dll" "$T\Materia"
Copy-Item "$B\windows_install_test.exe" "$T\game\End\Binaries\Win64\ff7remake_.exe"      # any program will do
$rnd = [Random]::new(1)
function Blob($path, $mb) { $b = [byte[]]::new([int]($mb * 1MB)); $rnd.NextBytes($b); [IO.File]::WriteAllBytes($path, $b) }
Blob "$T\src\dxgi.dll" 19; Blob "$T\src\Luma\Bin\DXC\dxcompiler.dll" 15; Blob "$T\src\Luma\Bin\DLSS\nvngx_dlss.dll" 26
1..200 | ForEach-Object { Set-Content "$T\src\Luma\Shaders\s$_.hlsl" ("float4 x;`n" * 50) }
Set-Content "$T\src\Luma\Licenses\a.txt" 'text'
$luma = "$T\dl\Luma-Final_Fantasy_VII_Remake 1974 3.1 2026-12-13T17-17Z gnFtWuDfr.zip"
Compress-Archive "$T\src\*" $luma
Blob "$T\rs\ReShade64.dll" 4; Blob "$T\rs\ReShade32.dll" 3; Set-Content "$T\rs\ReShade64.json" '{}'; Set-Content "$T\rs\ReShade32.json" '{}'
Compress-Archive "$T\rs\*" "$T\dl\rs.zip"
$setup = "$T\dl\ReShade_Setup_6.9.1_Addon.exe"
[IO.File]::WriteAllBytes($setup, [IO.File]::ReadAllBytes("$B\windows_install_test.exe") + [IO.File]::ReadAllBytes("$T\dl\rs.zip"))
New-Item -ItemType Directory -Force "$T\cache\sub", "$T\lad\NVIDIA" | Out-Null                      # a shader cache moved to $T\cache
Set-Content "$T\cache\sub\b.nvph" 'b'
New-Item -ItemType Junction "$T\lad\NVIDIA\DXCache" -Target "$T\cache" | Out-Null
New-Item -ItemType Directory -Force "$T\linked", "$T\picked" | Out-Null                                 # a picked Mods folder with a linked mod folder
Set-Content "$T\linked\dxgi.dll" 'luma'
New-Item -ItemType Junction "$T\picked\Luma" -Target "$T\linked" | Out-Null
$env:MATERIA_LOCALAPPDATA = "$T\lad"
$out = & "$B\windows_install_test.exe" "$T\Materia\Materia.exe" "$T\game\End\Binaries\Win64" "$T\docs" $luma $setup
$code = $LASTEXITCODE
$out
$hung = $out | Select-String '^HUNG (\d+)'
if ($hung) {
    Get-CimInstance Win32_Process | Where-Object { $_.Name -match 'tar|materia|conhost' } | Format-List Name, ProcessId, ParentProcessId, CommandLine
    Get-ChildItem "$T\Materia\Mods" -Recurse | Select-Object -First 30 FullName, Length | Format-Table -AutoSize | Out-String -Width 220
    $cdb = 'C:\Program Files (x86)\Windows Kits\10\Debuggers\x64\cdb.exe'
    if (Test-Path $cdb) { & $cdb -p $hung.Matches[0].Groups[1].Value -c '~*k 40;.detach;q' }
    Get-Process Materia -ErrorAction SilentlyContinue | Stop-Process -Force
}
exit $code
