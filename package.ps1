# Puts what a release needs into dist. Run after build.ps1. With -Tag v1.2.3 it stops unless the tag is this version.
param([string]$Tag)
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
Set-Location $PSScriptRoot
$version = [regex]::Match((Get-Content package.blood -Raw), 'version: "(\d+\.\d+\.\d+)"').Groups[1].Value
if (!$version) { throw 'No version in package.blood' }
if ($Tag -and $Tag -cne "v$version") { throw "The tag is $Tag, but the program is version $version" }
$notes = "docs/releases/v$version.md"
if (!(Test-Path $notes)) { throw "Release notes are missing: $notes" }
if (!(Get-Content README.md -TotalCount 1).Contains($version)) { throw "The README does not name version $version" }
python inspect_exe.py Luma.exe LumaBench.exe
if (Test-Path dist) { Remove-Item dist -Recurse }
[void](New-Item dist -ItemType Directory)
Copy-Item Luma.exe dist
Copy-Item $notes dist/notes.md
# One file with every notice, because the program is one file and has none beside it.
$line = '-' * 80
Set-Content dist/LICENSES.txt -Encoding utf8 -Value ("Luma $version", '', (Get-Content LICENSE -Raw).TrimEnd(), '', $line, '', (Get-Content THIRD_PARTY.md -Raw).TrimEnd())
$hash = (Get-FileHash dist/Luma.exe -Algorithm SHA256).Hash.ToLower()
[IO.File]::WriteAllText("$PWD/dist/Luma.exe.sha256", "$hash  Luma.exe`n")
# The updater in every installed Luma looks for exactly these names. Let it install this very package.
$names = (Get-ChildItem dist -Name | Sort-Object) -join ' '
if ($names -cne 'LICENSES.txt Luma.exe Luma.exe.sha256 notes.md') { throw "The package holds $names" }
python update_test.py --dist packaged
Write-Output "OK package $version, SHA-256 $hash"
