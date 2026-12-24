# Baut Djing und legt eine weitergabefertige Kopie samt Zip unter dist\ ab. Nichts wird installiert.
#   scripts\package.ps1 [-Test]
param([switch]$Test)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
& "$PSScriptRoot\build.ps1" -Test:$Test

$version = [regex]::Match((Get-Content "$root\CMakeLists.txt" -Raw), 'project\(Djing VERSION ([\d.]+)').Groups[1].Value
$name = "Djing-$version"
$out  = "$root\dist\$name"
if (Test-Path $out) { Remove-Item -Recurse -Force $out }
New-Item -ItemType Directory -Force "$out\Lizenzen" | Out-Null
Copy-Item "$root\build\release\Djing_artefacts\Release\Djing.exe" $out
Copy-Item "$root\docs\ANLEITUNG.md" "$out\Anleitung.md"

Copy-Item "$root\LICENSE" "$out\Lizenzen\Djing.txt"
Copy-Item "$root\external\juce\LICENSE.md" "$out\Lizenzen\JUCE.md"
Copy-Item "$root\external\signalsmith-stretch\LICENSE.txt" "$out\Lizenzen\Signalsmith-Stretch.txt"
Copy-Item "$root\external\signalsmith-linear\LICENSE.txt" "$out\Lizenzen\Signalsmith-Linear.txt"
$m = "$root\external\juce\modules"
$parts = @{ 'ASIO' = 'juce_audio_devices\native\asio\LICENSE.txt'; 'FLAC' = 'juce_audio_formats\codecs\flac\Flac Licence.txt'
            'Ogg' = 'juce_audio_formats\codecs\ogg\COPYING'; 'Vorbis' = 'juce_audio_formats\codecs\vorbis\COPYING'
            'Opus' = 'juce_audio_formats\codecs\opus\opus\COPYING'; 'Opusfile' = 'juce_audio_formats\codecs\opus\opusfile\COPYING'
            'Libopusenc' = 'juce_audio_formats\codecs\opus\libopusenc\COPYING'; 'zlib' = 'juce_core\zip\zlib\LICENSE'
            'LunaSVG' = 'juce_graphics\drawables\lunasvg\LICENSE'; 'PlutoVG' = 'juce_graphics\drawables\lunasvg\plutovg\LICENSE'
            'HarfBuzz' = 'juce_graphics\fonts\harfbuzz\COPYING'; 'WebP' = 'juce_graphics\image_formats\libwebp\COPYING'
            'libpng' = 'juce_graphics\image_formats\pnglib\LICENSE'; 'SheenBidi' = 'juce_graphics\unicode\sheenbidi\LICENSE' }
foreach ($p in $parts.GetEnumerator()) { Copy-Item "$m\$($p.Value)" "$out\Lizenzen\$($p.Key).txt" }
@'
Djing steht unter der GNU AGPLv3, siehe Djing.txt. Benutzen und Weitergeben ist kostenlos.
Wer eine veraenderte Fassung weitergibt, muss ihren Quellcode unter derselben Lizenz offenlegen.
Quellcode: https://github.com/therion86/djing

Die uebrigen Dateien sind die Lizenzen der enthaltenen Bibliotheken. JUCE wird unter der AGPLv3 verwendet.
'@ | Set-Content "$out\Lizenzen\LIESMICH.txt" -Encoding utf8

$zip = "$root\dist\$name.zip"
Compress-Archive -Path $out -DestinationPath $zip -Force
Write-Host "Paket: $out"
Write-Host ("Zip:   $zip ({0:N1} MB)" -f ((Get-Item $zip).Length / 1MB))
