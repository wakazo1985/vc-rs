$ErrorActionPreference='Stop'
. "$PSScriptRoot/../src/Register-VoiceModels.ps1"
$root = Join-Path ([IO.Path]::GetTempPath()) ([guid]::NewGuid().ToString())
New-Item -ItemType Directory -Path $root | Out-Null
try {
    $spec = Get-Content -LiteralPath "$PSScriptRoot/../VoiceBank_Model_Originals.json" -Raw -Encoding UTF8 | ConvertFrom-Json
    if (($spec.controls.F7 -ne 'original') -or ($spec.controls.F12 -ne 'echo_hold')) { throw 'Incorrect keys' }
    $fixture = Join-Path $root 'fixture.json'
    foreach ($m in $spec.models.PSObject.Properties) {
        $folder = Join-Path $root $m.Value.folder
        New-Item -ItemType Directory -Path $folder -Force | Out-Null
        foreach ($ext in @('pth','index')) {
            $file = Join-Path $folder "test [$($m.Name)].$ext"
            [IO.File]::WriteAllText($file, "fixture/$($m.Name)/$ext")
            $m.Value.fingerprints."$($ext)_sha256" = (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash.ToLowerInvariant()
        }
    }
    $toddlerFolder = Join-Path $root $spec.models.toddler.folder
    $archive = Join-Path $toddlerFolder $spec.models.toddler.source_files[0]
    $members = @(Get-ChildItem -LiteralPath $toddlerFolder -File | Select-Object -ExpandProperty FullName)
    Compress-Archive -LiteralPath $members -DestinationPath $archive
    $spec.models.toddler.source.archive_sha256 = (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash.ToLowerInvariant()
    $spec.models.toddler.fingerprints.pth_sha256 = $null
    $spec.models.toddler.fingerprints.index_sha256 = $null
    $spec | ConvertTo-Json -Depth 30 | Set-Content -LiteralPath $fixture -Encoding UTF8
    $result = Get-RegisteredVoiceModels -Root $root -Specification $fixture
    if ($result.Count -ne 4 -or $result.toddler.parameters.pitch_shift_semitones -ne 12 -or $result.girl.parameters.index_rate -ne 1) { throw 'Incorrect registration' }
    $target=$result.girl.model_path
    function Expect-Rejection([string]$Message) {
        $failure = $null
        try { $null = Get-RegisteredVoiceModels -Root $root -Specification $fixture }
        catch { $failure = $_.Exception.Message }
        if ($null -eq $failure -or $failure -notlike "*$Message*") { throw "Expected $Message; got $failure" }
    }
    [IO.File]::AppendAllText($target,'altered')
    Expect-Rejection 'SHA256 mismatch'
    [IO.File]::WriteAllText($target,'fixture/girl/pth')
    $extra=Join-Path (Split-Path -Parent $target) 'extra.pth'
    Copy-Item -LiteralPath $target -Destination $extra
    Expect-Rejection 'expected one .pth'
    Remove-Item -LiteralPath $extra
    Remove-Item -LiteralPath $target
    Expect-Rejection 'expected one .pth'
    [IO.File]::WriteAllText($target,'fixture/girl/pth')
    $rooPth=$result.toddler.model_path
    [IO.File]::AppendAllText($rooPth,'altered')
    Expect-Rejection 'SHA256 mismatch'
    [IO.File]::WriteAllText($rooPth,'fixture/toddler/pth')
    [IO.File]::AppendAllText($archive,'altered')
    Expect-Rejection 'Original archive SHA256 mismatch'
    Write-Host 'Registration, original parameters, archive member hashes, archive corruption, hash mismatch, duplicate and missing file tests passed. Fixture bytes only.'
} finally {
    Remove-Item -LiteralPath $root -Recurse -Force
}
