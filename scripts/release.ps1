# Setzt den Tag fuer die Version aus CMakeLists.txt und schickt ihn zu GitHub. Dort baut .github/workflows/release.yml
# das Paket und legt einen Release-Entwurf an.
#   scripts\release.ps1 [-Check]      -Check prueft nur und aendert nichts
param([switch]$Check)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
function Git { $r = & git.exe -C $root @args; if ($LASTEXITCODE -ne 0) { throw "git $args ist fehlgeschlagen." }; $r }

$version = [regex]::Match((Get-Content "$root\CMakeLists.txt" -Raw), 'project\(Djing VERSION ([\d.]+)').Groups[1].Value
$tag = "v$version"
& "$PSScriptRoot\notes.ps1" -Version $version | Out-Null
if (Git status --porcelain) { throw 'Es gibt nicht committete Aenderungen.' }
if ((Git rev-parse --abbrev-ref HEAD) -ne 'main') { throw 'Releases entstehen nur aus dem Zweig main.' }
Git fetch -q origin main
if ((Git rev-parse HEAD) -ne (Git rev-parse origin/main)) { throw 'main stimmt nicht mit GitHub ueberein. Erst pullen oder pushen.' }
if ((Git tag --list $tag) -or (Git ls-remote --tags origin "refs/tags/$tag")) { throw "$tag gibt es schon. Version in CMakeLists.txt erhoehen und CHANGELOG.md ergaenzen." }
if ($Check) { Write-Host "Alles bereit fuer $tag."; return }

Git tag $tag
Git push -q origin "refs/tags/$tag"
Write-Host "$tag ist bei GitHub. Der Bau dauert einige Minuten, danach liegt der Entwurf unter:"
Write-Host 'https://github.com/therion86/djing/releases'
