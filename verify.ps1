# Run after build.ps1 in PowerShell 7. All scans use a fresh local test folder.
$ErrorActionPreference='Stop'
$PSNativeCommandUseErrorActionPreference=$true
Set-Location $PSScriptRoot
$fixture=Join-Path $env:TEMP ("Luma-test-"+[guid]::NewGuid())
[void][IO.Directory]::CreateDirectory($fixture)
for($i=0;$i -lt 100;$i++){
  $d=Join-Path $fixture "Data-$i-文件"
  [void][IO.Directory]::CreateDirectory($d)
  for($j=0;$j -lt 100;$j++){
    $name=if($j -eq 0){'Invoice.txt'}else{"photo-$j.jpg"}
    [IO.File]::WriteAllBytes((Join-Path $d $name),[byte[]]::new($j+1))
  }
}
Write-Output "Generated 10,000 test files under $fixture"
./LumaBench.exe --bench 1000000
./LumaBench.exe --bench $fixture
./LumaBench.exe --find-check "$fixture-find"
# Shared space, saved scans, damaged files and comparisons. Everything stays inside the folder given.
function Start-Test($test,$part){
  # Cleanup never suggests project folders inside AppData, where the temp folder is, so its tests run beside the program.
  $bed=if($test -in 'clean','sweep'){"$PSScriptRoot/out/$(Split-Path $fixture -Leaf)-$test"}else{"$fixture-$test$part"}
  [void][IO.Directory]::CreateDirectory($bed)
  $p=Start-Process -FilePath "$PWD/LumaBench.exe" -ArgumentList "--$test ""$bed"" $part" -WindowStyle Hidden -PassThru -RedirectStandardOutput "$bed.log"
  [void]$p.Handle # Without this the exit code is lost when the process ends early.
  @{name="$test $part";process=$p;log="$bed.log";bed=$bed}
}
function Wait-Test($t){
  $done=$t.process.WaitForExit(120000)
  Get-Content $t.log
  if(!$done -or $t.process.ExitCode -ne 0){throw "Failed --$($t.name) $($t.process.ExitCode)"}
  # Left behind, these made-up worktrees would show up in Luma. Links in them are removed as links.
  if($t.name -match '^(grove|trees) '){Remove-Item -LiteralPath $t.bed -Recurse -Force}
}
# Worktrees are found, previewed and removed in repositories made for this run, never beside a real one. They need Git.
# These use folders of their own and run side by side. Only check, renew and history share the lock on saved scans.
$side=@(Start-Test 'clean';Start-Test 'sweep';Start-Test 'grove';Start-Test 'trees' 1;Start-Test 'trees' 2;Start-Test 'trees' 3)
Wait-Test (Start-Test 'check')
Wait-Test (Start-Test 'renew')
Wait-Test (Start-Test 'history')
$side|ForEach-Object{Wait-Test $_}
# Keep the log outside the fixture, or the scan counts it as an extra file.
$log="$fixture.log"
foreach($view in '',' --list'){
  foreach($arg in @("--smoke ""$fixture""","--million-ui")){
    $p=Start-Process -FilePath "$PWD/Luma.exe" -ArgumentList "$arg$view" -WindowStyle Hidden -PassThru -RedirectStandardOutput $log
    if(!$p.WaitForExit(30000) -or $p.ExitCode -ne 0){throw "Failed Luma $arg$view $($p.ExitCode)"}
    Get-Content $log
    Remove-Item -LiteralPath $log
  }
}
