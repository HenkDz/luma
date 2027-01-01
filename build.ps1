# PowerShell 7 with Blood 0.0.22, Clang, VS C++ tools and Python 3 on PATH.
# Makes Luma.exe, the program, and LumaBench.exe, the same code as a console program, with test options.
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
Set-Location $PSScriptRoot
$edit = Get-Command editbin.exe -ErrorAction SilentlyContinue
if (!$edit) {
  $edit = Get-ChildItem 'C:/Program Files*/Microsoft Visual Studio/*/*/VC/Tools/MSVC/*/bin/Hostx64/x64/editbin.exe' | Select-Object -Last 1
}
if (!$edit) { throw 'Run from a Visual Studio x64 developer shell.' }
$editor = if ($edit.Path) { $edit.Path } else { $edit.FullName }
blood check
blood test --release
# Blood links the C runtime of Visual C++ as a DLL, which many PCs do not have. The linker reads LINK, so put the
# compiler's part into the program instead. The rest, the Universal CRT, is part of Windows 10 and later.
$before = $env:LINK
$env:LINK = '/nodefaultlib:msvcrt.lib /nodefaultlib:vcruntime.lib /nodefaultlib:libucrt.lib libcmt.lib libvcruntime.lib ucrt.lib'
# This file turns the test options on. Luma.exe is built while it does not exist, LumaBench.exe while it does.
$switch = "$PSScriptRoot/testbuild.h"
try {
  if (Test-Path $switch) { Remove-Item $switch }
  blood build lens.main --release -o Luma.exe
  Set-Content $switch '#define LUMA_TEST 1'
  blood build lens.main --release -o LumaBench.exe
} finally {
  $env:LINK = $before
  if (Test-Path $switch) { Remove-Item $switch }
}
& $editor /nologo /subsystem:windows /stack:8388608 Luma.exe
& $editor /nologo /stack:8388608 LumaBench.exe
python brand.py Luma.exe
python inspect_exe.py Luma.exe LumaBench.exe
