# Windows original-asset registration. No audio processing or model conversion.
# Reference: Microsoft Get-FileHash, -LiteralPath -Algorithm SHA256.
function Get-RegisteredVoiceModels {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)][string]$Root,
        [Parameter(Mandatory)][string]$Specification
    )
    $ErrorActionPreference = 'Stop'
    $spec = Get-Content -LiteralPath $Specification -Raw -Encoding UTF8 | ConvertFrom-Json
    $rootPath = (Get-Item -LiteralPath $Root).FullName
    $registered = [ordered]@{}
    foreach ($model in $spec.models.PSObject.Properties) {
        $profile = $model.Value
        if ($profile.status -eq "pending_original_file_hashes_and_unspecified_settings" -and ($null -eq $profile.fingerprints.pth_sha256 -or $null -eq $profile.fingerprints.index_sha256 -or $null -eq $profile.parameters.index_rate -or $null -eq $profile.parameters.rms_mix_rate -or $null -eq $profile.parameters.speaker_id)) {
            throw "$($model.Name): original file hashes and model settings not established"
        }
        $folder = Join-Path $rootPath $profile.folder
        if (!(Test-Path -LiteralPath $folder -PathType Container)) {
            throw "Missing character directory: $($model.Name)"
        }
        $files = @(Get-ChildItem -LiteralPath $folder -File)
        $assets = [ordered]@{}
        foreach ($ext in @('pth','index')) {
            $candidates = @($files | Where-Object Extension -EQ ".$ext")
            if ($candidates.Count -ne 1) {
                throw "$($model.Name): expected one .$ext file, got $($candidates.Count)"
            }
            $file = $candidates[0]
            $expected = $profile.fingerprints."$($ext)_sha256"
            if ($expected -notmatch '^[0-9a-f]{64}$') {
                throw "Invalid original fingerprint: $($model.Name)/$ext"
            }
            $actual = (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash
            if ($actual -ne $expected) {
                throw "SHA256 mismatch: $($model.Name)/$ext"
            }
            $assets[$ext] = $file.FullName
        }
        $registered[$model.Name] = [ordered]@{
            key = $profile.key
            model_path = $assets.pth
            index_path = $assets.index
            reference_engine = $profile.reference_engine
            reference_engine_commit = $profile.reference_engine_commit
            parameters = $profile.parameters
        }
    }
    return $registered
}
