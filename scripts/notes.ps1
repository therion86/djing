# Gibt den Abschnitt einer Version aus CHANGELOG.md aus.
param([Parameter(Mandatory)][string]$Version)
$ErrorActionPreference = 'Stop'
$text = [IO.File]::ReadAllText("$(Split-Path $PSScriptRoot -Parent)\CHANGELOG.md", [Text.Encoding]::UTF8)
$m = [regex]::Match($text, "(?ms)^## $([regex]::Escape($Version))\b[^\n]*\n(.*?)(?=^## |\z)")
if (-not $m.Success -or -not $m.Groups[1].Value.Trim()) { throw "CHANGELOG.md hat keinen Abschnitt fuer $Version." }
$m.Groups[1].Value.Trim()
