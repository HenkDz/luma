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
# Shared space, saved scans, damaged files and comparisons. Everything stays inside the folder given.
foreach($test in 'check','renew','clean','sweep'){
  # Cleanup never suggests project folders inside AppData, where the temp folder is, so its tests run beside the program.
  $bed=if($test -in 'clean','sweep'){"$PSScriptRoot/out/$(Split-Path $fixture -Leaf)-$test"}else{"$fixture-$test"}
  [void][IO.Directory]::CreateDirectory($bed)
  $log="$bed.log"
  $p=Start-Process -FilePath "$PWD/LumaBench.exe" -ArgumentList "--$test ""$bed""" -WindowStyle Hidden -PassThru -RedirectStandardOutput $log
  $done=$p.WaitForExit(120000)
  Get-Content $log
  if(!$done -or $p.ExitCode -ne 0){throw "Failed --$test $($p.ExitCode)"}
}
# Keep the log outside the fixture, or the scan counts it as an extra file.
$log="$fixture.log"
foreach($name in 'LumaFile','LumaTree'){
  foreach($arg in @("--smoke ""$fixture""","--million-ui")){
    $p=Start-Process -FilePath "$PWD/$name.exe" -ArgumentList $arg -WindowStyle Hidden -PassThru -RedirectStandardOutput $log
    if(!$p.WaitForExit(30000) -or $p.ExitCode -ne 0){throw "Failed $name $arg $($p.ExitCode)"}
    Get-Content $log
    Remove-Item -LiteralPath $log
  }
}
