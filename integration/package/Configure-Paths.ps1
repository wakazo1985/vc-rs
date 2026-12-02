param([switch]$ReplaceExisting)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot 'RVC')).Path
$python = Join-Path $root 'runtime\python.exe'
if (-not (Test-Path -LiteralPath $python -PathType Leaf)) { throw 'Missing portable Python' }
$lines = @('[Paths]', "RvcRoot=$root", "PythonPath=$python")
$names = @('Roo','D','Russell','Joyca')
for ($i=0; $i -lt $names.Count; $i++) {
  $model = Join-Path $root ("models\" + $names[$i] + "\model.pth")
  $index = Join-Path $root ("models\" + $names[$i] + "\model.index")
  if (!(Test-Path -LiteralPath $model -PathType Leaf) -or !(Test-Path -LiteralPath $index -PathType Leaf)) { throw "Missing original assets: $($names[$i])" }
  $lines += "ModelPath$($i+1)=$model"
  $lines += "IndexPath$($i+1)=$index"
}
$dir = Join-Path $env:LOCALAPPDATA 'RVCRealtime'
$ini = Join-Path $dir 'settings.ini'
if (Test-Path -LiteralPath $ini) {
  if (!$ReplaceExisting) { throw 'Existing settings.ini preserved. Close Wave Link, then rerun with -ReplaceExisting only if you want to replace it (backup is created).' }
  $backup = $ini + '.' + (Get-Date -Format 'yyyyMMdd-HHmmssfff') + '.bak'
  Copy-Item -LiteralPath $ini -Destination $backup
  Write-Host "Previous configuration backed up: $backup"
}
New-Item -ItemType Directory -Force -Path $dir | Out-Null
Set-Content -LiteralPath $ini -Value $lines -Encoding Unicode
Write-Host "Configured: $ini"
Write-Host 'Copy the RVCRealtime.vst3 folder into the VST3 folder shown by Wave Link. Do not run two builds with the same plugin ID.'
