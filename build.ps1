# PowerShell 7 with Blood 0.0.22, Clang, VS C++ tools and Python 3 on PATH.
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
Set-Location $PSScriptRoot
blood check
blood test --release
blood build lens.main --release -o LumaBench.exe
$edit = Get-Command editbin.exe -ErrorAction SilentlyContinue
if (!$edit) {
  $edit = Get-ChildItem 'C:/Program Files*/Microsoft Visual Studio/*/*/VC/Tools/MSVC/*/bin/Hostx64/x64/editbin.exe' | Select-Object -Last 1
}
if (!$edit) { throw 'Run from a Visual Studio x64 developer shell.' }
$editor = if ($edit.Path) { $edit.Path } else { $edit.FullName }
foreach ($exe in 'LumaFile.exe','LumaTree.exe') {
  Copy-Item LumaBench.exe $exe -Force
  & $editor /nologo /subsystem:windows /stack:8388608 $exe
  python brand.py $exe
}

