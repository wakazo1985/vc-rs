param(
 [Parameter(Mandatory=$true)][string]$NativeBuild,
 [Parameter(Mandatory=$true)][string]$HostDll,
 [Parameter(Mandatory=$true)][string]$TorchRoot,
 [Parameter(Mandatory=$true)][string]$DiagnosticExe,
 [Parameter(Mandatory=$true)][string]$Dumpbin,
 [Parameter(Mandatory=$true)][string]$Output
)
$ErrorActionPreference='Stop'
$bundle=Join-Path $Output 'VoiceBank.vst3'
$bin=Join-Path $bundle 'Contents/x86_64-win'
$models=Join-Path $bundle 'models'
$diag=Join-Path $Output 'Diagnostics'
$licenses=Join-Path $Output 'Licenses'
foreach($p in @($bin,$models,$diag,$licenses)){New-Item -ItemType Directory -Force $p | Out-Null}
Copy-Item $HostDll (Join-Path $bin 'VoiceBank.vst3')
Copy-Item (Join-Path $NativeBuild 'Release/voicebank_core.dll') $bin
Copy-Item $DiagnosticExe $diag
# LibTorch official distribution bundles CUDA runtime dependencies. No torch_python.dll.
Get-ChildItem (Join-Path $TorchRoot 'lib') -Filter '*.dll' | Where-Object {$_.Name -notmatch 'python'} | Copy-Item -Destination $bin
Get-ChildItem $NativeBuild -Filter '*.dll' -Recurse | Where-Object {$_.FullName -match '[\\/]Release[\\/]' -and $_.Name -notmatch 'python'} | Copy-Item -Destination $bin -Force
$vcpkgBin=Join-Path $NativeBuild 'vcpkg_installed/x64-windows/bin'
$classicBin=Join-Path $env:VCPKG_INSTALLATION_ROOT 'installed/x64-windows/bin'
$search=@($bin,$vcpkgBin,$classicBin)
if($env:CUDA_PATH){$search+=Join-Path $env:CUDA_PATH 'bin'}
# Include direct and recursive static / delay-loaded dependencies, without
# copying system DLLs or the display driver's nvcuda.dll.
$seen=@{};$missing=@();$driver=@()
$queue=[System.Collections.Generic.Queue[string]]::new()
$queue.Enqueue((Join-Path $bin 'VoiceBank.vst3'))
$queue.Enqueue((Join-Path $bin 'voicebank_core.dll'))
Get-ChildItem $bin -Filter '*.dll' | ForEach-Object {$queue.Enqueue($_.FullName)}
while($queue.Count){
 $file=$queue.Dequeue();$name=[IO.Path]::GetFileName($file)
 if($seen.ContainsKey($name)){continue};$seen[$name]=$true
 $dump=& $Dumpbin /dependents $file
 if($LASTEXITCODE){throw "dumpbin failed: $file"}
 foreach($line in $dump){
  if($line -notmatch '^\s+([A-Za-z0-9_.+-]+\.dll)\s*$'){continue}
  $dep=$Matches[1]
  if($dep -match 'python[0-9_]*\.dll|torch_python\.dll'){throw "Unexpected Python dependency: $name -> $dep"}
  if($dep -match '^api-ms-|^ext-ms-'){continue}
  if($dep -ieq 'nvcuda.dll' -or $dep -ieq 'nvapi64.dll'){$driver+=$dep;continue}
  $dest=Join-Path $bin $dep
  if(!(Test-Path $dest)){
   foreach($dir in $search){if($dir){$candidate=Join-Path $dir $dep;if(Test-Path $candidate){Copy-Item $candidate $dest;break}}}
  }
  if(Test-Path $dest){$queue.Enqueue($dest)}
  elseif(!(Test-Path (Join-Path "$env:SystemRoot/System32" $dep))){$missing+="$name -> $dep"}
 }
}
$missing | Set-Content (Join-Path $Output 'missing-dependencies.txt')
$driver | Sort-Object -Unique | Set-Content (Join-Path $Output 'driver-dependencies.txt')
if($missing.Count){throw "Missing runtime dependencies: $($missing -join '; ')"}
Get-ChildItem $TorchRoot -File | Where-Object {$_.Name -match 'license|notice|copying'} | Copy-Item -Destination $licenses
$ports=Join-Path $env:VCPKG_INSTALLATION_ROOT 'installed/x64-windows/share'
foreach($port in @('openblas','lapack-reference','lapack','openssl')){
 $notice=Join-Path $ports "$port/copyright"
 if(Test-Path $notice){Copy-Item $notice (Join-Path $licenses "$port.txt")}
}
foreach($name in @('LICENSE','THIRD_PARTY_NOTICES.md')){
 if(Test-Path $name){Copy-Item $name $licenses}
}
if(Test-Path 'native/faiss-src/LICENSE'){Copy-Item 'native/faiss-src/LICENSE' (Join-Path $licenses 'FAISS-LICENSE')}
git rev-parse HEAD | Set-Content (Join-Path $Output 'source-commit.txt')
@'
Windows 11 x64 / Wave Link 3: pre-verification bundle.
Contains native host and original-checkpoint inference DLL, dependencies and optional diagnostics.
Original model files are not distributed in this CI artifact. They must be supplied from the already-held originals and checked against the pinned SHA-256 manifest at runtime.
Do not install over an existing plugin before passing the GPU and audio quality acceptance tests.
No Python runtime or ONNX models are used.
To verify all original files without starting Wave Link, run Diagnostics/Verify_Models.cmd.
'@ | Set-Content (Join-Path $Output 'README.txt')
# Each directory has a placement guide so artifact ZIPs retain it.
$placement=[ordered]@{
 'toddler'='F6 Maxwell: place original .pth and .index directly here.'
 'girl'='F7 D: place D.pth and D.index directly here.'
 'male'='F8 Russell Archey: place original .pth and .index directly here.'
 'robot'='F9 Joyca High: place original .pth and .index directly here.'
 'common/hubert_base'='Place original RVC pytorch_model.bin here.'
 'common/applio_contentvec'='Place original Applio ContentVec pytorch_model.bin here.'
 'common/predictors'='Place original rmvpe.pt here.'
}
foreach($entry in $placement.GetEnumerator()){
 $dir=Join-Path $models $entry.Key
 New-Item -ItemType Directory -Force $dir | Out-Null
 $entry.Value | Set-Content (Join-Path $dir 'PLACE_ORIGINAL_FILES_HERE.txt') -Encoding utf8
}
@'
Place each original model in its own directory. Do not rename or convert models.
Extract model archives before placing the .pth and .index files.
The original SHA-256 is checked by the native engine.
toddler: F6 Maxwell
girl: F7 D
male: F8 Russell Archey
robot: F9 Joyca High
common/hubert_base: original RVC pytorch_model.bin
common/applio_contentvec: original Applio pytorch_model.bin
common/predictors: original rmvpe.pt
'@ | Set-Content (Join-Path $models 'original-files.txt') -Encoding utf8
@'
@echo off
cd /d "%~dp0"
VoiceBank_Diagnostic.exe --verify-models
if errorlevel 1 echo Model verification failed. See the errors above.
pause
'@ | Set-Content (Join-Path $diag 'Verify_Models.cmd') -Encoding ascii
# SHA256 manifest for delivered binaries, not a substitute for the model manifest.
Get-ChildItem $Output -File -Recurse | Where-Object {$_.Name -ne 'package-sha256.json'} | ForEach-Object {
 $rel=$_.FullName.Substring((Resolve-Path $Output).Path.Length+1)
 [pscustomobject]@{Path=$rel;SHA256=(Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant();Bytes=$_.Length}
} | ConvertTo-Json -Depth 3 | Set-Content (Join-Path $Output 'package-sha256.json')
