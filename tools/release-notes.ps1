# release-notes.ps1 — saca de CHANGELOG.md la sección de una versión y le añade cómo instalar.
#   .\tools\release-notes.ps1 0.2.0 [-Out notas.md]
# Falla si CHANGELOG.md no tiene sección "## v0.2.0" o si está vacía: así no sale una Release sin notas.
param([Parameter(Mandatory, Position = 0)][string]$Version, [string]$Out = "")

$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $PSScriptRoot
$lines = [System.IO.File]::ReadAllLines((Join-Path $Root "CHANGELOG.md"), [System.Text.Encoding]::UTF8)
$v = $Version.TrimStart("v")

$start = -1
for ($i = 0; $i -lt $lines.Count; $i++) {
    if ($lines[$i] -match "^## v$([regex]::Escape($v))(\s|$)") { $start = $i; break }
}
if ($start -lt 0) { throw "CHANGELOG.md no tiene la sección '## v$v'. Escríbela antes de publicar." }
$end = $lines.Count
for ($i = $start + 1; $i -lt $lines.Count; $i++) { if ($lines[$i] -match "^## ") { $end = $i; break } }
$body = ($lines[($start + 1)..($end - 1)] -join "`n").Trim()
if (-not $body) { throw "La sección '## v$v' de CHANGELOG.md está vacía." }

$notes = @"
$body

---

**Instalar / Install:** descarga el zip, descomprímelo y abre ``ki1.exe``. Necesitas tus propios volcados del juego (no se incluyen); ver el [README](https://github.com/MatiasSeb/Killer-Recomped-Arcade/blob/main/README.md). / Unzip and open ``ki1.exe``. You need your own game dumps (not included); see [README.en.md](https://github.com/MatiasSeb/Killer-Recomped-Arcade/blob/main/README.en.md).
"@

if ($Out) { [System.IO.File]::WriteAllText($Out, $notes + "`n", (New-Object System.Text.UTF8Encoding $false)) }
else { $notes }
