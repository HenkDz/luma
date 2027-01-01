# Builds and runs the two C tests in a new temporary folder. Needs clang on PATH.
$ErrorActionPreference='Stop'
$PSNativeCommandUseErrorActionPreference=$true
$out=Join-Path $env:TEMP ("Luma-ctest-"+[guid]::NewGuid())
[void][IO.Directory]::CreateDirectory($out)
$libs='user32','gdi32','comctl32','ole32','oleaut32','oleacc','shell32','shlwapi','uuid','psapi','dwrite','dwmapi','advapi32','cabinet','winsqlite3'|ForEach-Object{"-l$_"}
clang++ -O2 -c "$PSScriptRoot/gfx.cpp" -o "$out/gfx.o"
foreach($name in 'order_test','action_test'){
  clang -Wno-deprecated-declarations -O2 -ffunction-sections "$PSScriptRoot/$name.c" "$out/gfx.o" -o "$out/$name.exe" -Xlinker /opt:ref @libs
  Push-Location $out
  try{& "./$name.exe"}finally{Pop-Location}
}
Write-Output 'OK C tests'
