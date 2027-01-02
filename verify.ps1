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
  $p=Start-Process -FilePath "$PWD/LumaBench.exe" -ArgumentList "--$test ""$bed"" $part" -WindowStyle Hidden -PassThru -RedirectStandardOutput "$bed.log" -RedirectStandardError "$bed.err"
  [void]$p.Handle # Without this the exit code is lost when the process ends early.
  @{name="$test $part";process=$p;log="$bed.log";errors="$bed.err";bed=$bed}
}
function Wait-Test($t){
  $done=$t.process.WaitForExit(120000)
  Get-Content $t.log
  Get-Content $t.errors # A crash says here what went wrong.
  if(!$done -or $t.process.ExitCode -ne 0){throw "Failed --$($t.name) $($t.process.ExitCode)"}
  # Left behind, these made-up worktrees would show up in Luma. Links in them are removed as links.
  if($t.name -match '^(grove|trees) '){Remove-Item -LiteralPath $t.bed -Recurse -Force}
}
# Run the file-writing fixtures one at a time on the Windows runner.
foreach($test in 'check','renew','history','clean','sweep','grove'){
  Wait-Test (Start-Test $test)
}
foreach($part in 1..3){
  Wait-Test (Start-Test 'trees' $part)
}
# Keep the log outside the fixture, or the scan counts it as an extra file.
$log="$fixture.log"
$errors="$fixture.err"
foreach($view in '',' --list'){
  foreach($arg in @("--smoke ""$fixture""","--million-ui")){
    $p=Start-Process -FilePath "$PWD/Luma.exe" -ArgumentList "$arg$view" -WindowStyle Hidden -PassThru -RedirectStandardOutput $log -RedirectStandardError $errors
    $done=$p.WaitForExit(30000)
    Get-Content $log,$errors
    if(!$done -or $p.ExitCode -ne 0){throw "Failed Luma $arg$view $($p.ExitCode)"}
    Remove-Item -LiteralPath $log,$errors
  }
}
