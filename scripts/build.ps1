# Richtet alles projektlokal ein, kompiliert und testet/startet optional.
#   scripts\build.ps1 [-Config Release|Debug] [-Test] [-Run] [-Clean] [-Asan]
param([ValidateSet('Release','Debug')][string]$Config = 'Release', [switch]$Test, [switch]$Run, [switch]$Clean, [switch]$TestsOnly, [switch]$Asan)
$ErrorActionPreference = 'Stop'
$root  = Split-Path $PSScriptRoot -Parent
$build = Join-Path $root "build\$(if ($Asan) { 'asan' } else { $Config.ToLower() })"

# Feste Abhaengigkeiten: Tag und erwarteter Commit.
$deps = @(@{ Dir = 'juce'; Url = 'https://github.com/juce-framework/JUCE'; Tag = '9.0.7'; Commit = 'ae9ad0d7bc5f7a96d11c69b23c1560132aadb99a' },
          @{ Dir = 'signalsmith-stretch'; Url = 'https://github.com/Signalsmith-Audio/signalsmith-stretch'; Tag = '1.4.0'; Commit = 'a670068d9aeb64913331d5cc29337b19a457a7df' },
          @{ Dir = 'signalsmith-linear'; Url = 'https://github.com/Signalsmith-Audio/linear'; Tag = '0.6.6'; Commit = '7bb1c8f36794d6980080ce817c91f8da8fe56a66' })

function Invoke-Checked([string]$exe, [string[]]$arguments) {
    & $exe @arguments
    if ($LASTEXITCODE -ne 0) { throw "$([IO.Path]::GetFileName($exe)) ist fehlgeschlagen (Code $LASTEXITCODE)." }
}

foreach ($d in $deps) {
    $dir = Join-Path $root "external\$($d.Dir)"
    if (-not (Test-Path "$dir\.git")) {
        Write-Host "Lade $($d.Dir) $($d.Tag) ..."
        Invoke-Checked 'git' @('-c','core.longpaths=true','-c','advice.detachedHead=false','clone','-q','--depth','1','--branch',$d.Tag,$d.Url,$dir)
    }
    $head = (& git -C $dir rev-parse HEAD)
    if ($head -ne $d.Commit) { throw "$($d.Dir): unerwarteter Stand $head (erwartet $($d.Commit))." }
}

# MSVC-Umgebung nur fuer diesen Prozess laden.
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) { throw 'Visual Studio Build Tools wurden nicht gefunden.' }
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'Die C++-Komponente der Visual Studio Build Tools wurde nicht gefunden.' }
$env:PATH = "$(Split-Path $vswhere);$env:PATH"   # vcvars64 ruft vswhere auf
if ($env:VSCMD_ARG_TGT_ARCH -ne 'x64') {
    cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && set" | ForEach-Object {
        if ($_ -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] }
    }
}
$cmakeRoot = "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake"
$cmake = "$cmakeRoot\CMake\bin\cmake.exe"
$ctest = "$cmakeRoot\CMake\bin\ctest.exe"

if ($Clean -and (Test-Path $build)) { Remove-Item -Recurse -Force $build }
Invoke-Checked $cmake @('-S',$root,'-B',$build,'-G','Ninja',"-DCMAKE_BUILD_TYPE=$Config","-DDJING_ASAN=$(if ($Asan) { 'ON' } else { 'OFF' })","-DCMAKE_MAKE_PROGRAM=$cmakeRoot\Ninja\ninja.exe",'-DCMAKE_C_COMPILER=cl','-DCMAKE_CXX_COMPILER=cl')
Invoke-Checked $cmake (@('--build',$build,'--target') + $(if ($TestsOnly) { 'DjingTests' } else { 'Djing','DjingTests' }))

$exe = Join-Path $build "Djing_artefacts\$Config\Djing.exe"
Write-Host "Fertig: $exe"
if ($Test) { Invoke-Checked $ctest @('--test-dir',$build,'--output-on-failure') }
if ($Run)  { Start-Process $exe }
