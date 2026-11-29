param(
 [Parameter(Mandatory=$true)][string]$NativeBuild,
 [Parameter(Mandatory=$true)][string]$HostDll,
 [Parameter(Mandatory=$true)][string]$TorchRoot,
 [Parameter(Mandatory=$true)][string]$DiagnosticExe,
 [Parameter(Mandatory=$true)][string]$Dumpbin,
 [Parameter(Mandatory=$true)][string]$Output,
 [Parameter(Mandatory=$true)][string]$SharedCheckpointRoot
)
$ErrorActionPreference='Stop'
$bundle=Join-Path $Output 'VoiceBank.vst3'
$bin=Join-Path $bundle 'Contents/x86_64-win'
$models=Join-Path $bundle 'models'
$engine=Join-Path $bundle 'engine'
$diag=Join-Path $Output 'Diagnostics'
$licenses=Join-Path $Output 'Licenses'
foreach($p in @($bin,$models,$engine,$diag,$licenses)){New-Item -ItemType Directory -Force $p | Out-Null}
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
The three original shared inference checkpoints are bundled and SHA-256 verified. Only the four character PTH/INDEX pairs must be supplied from the already-held originals. No conversion.
Do not install over an existing plugin before passing the GPU and audio quality acceptance tests.
No Python runtime or ONNX models are used.
To verify all original files without starting Wave Link, run Diagnostics/Verify_Models.cmd.
'@ | Set-Content (Join-Path $Output 'README.txt')
# Each directory has a placement guide so artifact ZIPs retain it.
$placement=[ordered]@{
 'models/toddler'='F6 Maxwell: place original .pth and .index directly here.'
 'models/girl'='F7 D: place D.pth and D.index directly here.'
 'models/male'='F8 Russell Archey: place original .pth and .index directly here.'
 'models/robot'='F9 Joyca High: place original .pth and .index directly here.'
 'engine/hubert_base'='Original RVC pytorch_model.bin: https://huggingface.co/lj1995/VoiceConversionWebUI/resolve/1be9d36/hubert_base/pytorch_model.bin ; SHA-256 cc8c20f4b90a520757260197a3ff2505705a7adbd20ad9eeaa4e1a9b38442ef5'
 'engine/applio_contentvec'='Original Applio pytorch_model.bin: https://huggingface.co/IAHispano/Applio/resolve/af1e177/Resources/embedders/contentvec/pytorch_model.bin ; SHA-256 d8dd400e054ddf4e6be75dab5a2549db748cc99e756a097c496c099f65a4854e'
 'engine/predictors'='Original rmvpe.pt: https://huggingface.co/lj1995/VoiceConversionWebUI/resolve/0d7ebae/rmvpe.pt ; SHA-256 6d62215f4306e3ca278246188607209f09af3dc77ed4232efdd069798c4ec193'
}
$sharedHashes=[ordered]@{
 'hubert_base/pytorch_model.bin'='cc8c20f4b90a520757260197a3ff2505705a7adbd20ad9eeaa4e1a9b38442ef5'
 'applio_contentvec/pytorch_model.bin'='d8dd400e054ddf4e6be75dab5a2549db748cc99e756a097c496c099f65a4854e'
 'predictors/rmvpe.pt'='6d62215f4306e3ca278246188607209f09af3dc77ed4232efdd069798c4ec193'
}
foreach($entry in $sharedHashes.GetEnumerator()){
 $src=Join-Path $SharedCheckpointRoot $entry.Key
 $dest=Join-Path $engine $entry.Key
 if(!(Test-Path -LiteralPath $src -PathType Leaf)){throw "Required shared checkpoint missing: $src"}
 New-Item -ItemType Directory -Force (Split-Path $dest -Parent) | Out-Null
 Copy-Item -LiteralPath $src -Destination $dest
 if((Get-FileHash -LiteralPath $dest -Algorithm SHA256).Hash -ine $entry.Value){throw "Packaged checkpoint hash mismatch: $dest"}
 Write-Host "PACKAGED_SHARED_ASSET_OK $($entry.Key) $($entry.Value)"
}
foreach($entry in $placement.GetEnumerator()){
 $dir=Join-Path $bundle $entry.Key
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
Shared inference checkpoints are already bundled separately in ../engine. No additional downloads are required.
'@ | Set-Content (Join-Path $models 'original-files.txt') -Encoding utf8
@'
@echo off
cd /d "%~dp0"
VoiceBank_Diagnostic.exe --verify-models
if errorlevel 1 echo Model verification failed. See the errors above.
pause
'@ | Set-Content (Join-Path $diag 'Verify_Models.cmd') -Encoding ascii
Copy-Item crates/vc-vst3/src/control.html (Join-Path $Output 'control.html')
@'
[InternetShortcut]
URL=http://127.0.0.1:18765/control.html
'@ | Set-Content (Join-Path $Output 'Open_HTML_Settings.url') -Encoding ascii
@'
VoiceBank 使用方法
1. ZIPを展開し、VoiceBank.vst3のフォルダ全体を C:\Program Files\Common Files\VST3 に配置します。既存版はバックアップしてください。
2. VoiceBank.vst3/models の toddler / girl / male / robot に各原本.pthと.indexを配置。共通推論モデル3ファイルは VoiceBank.vst3/engine に同梱済みです。追加取得不要。旧版からはキャラクター4フォルダの原本だけコピーしてください。engine は旧版で上書きしないでください。名前変更・変換不要。
3. Wave Link 3を起動し、マイクの音声エフェクトにVoiceBank (Native RVC)を追加します。
4. VST3の設定画面で読み込み済みを確認。未準備なら Load / verify original models を実行。
5. Open_HTML_Settings.url を開くか、VST3の Open HTML control を押す。control.html を直接開いた場合も、上部の「VoiceBankを操作する」から同じ設定画面に接続できます。操作・キー設定、音声設定、HTTP連携、診断は別タブです。
6. Wave Link起動時は必ず原音・エコーOFF。入力はモノラル化し左右同一に出力、エコー間隔220ms。初期キーはF5原音、F6幼児、F7少女、F8男性低音、F9ロボット、F12エコー。キャラクターは1回押すと選択を維持し、F5で原音に戻ります。エコーのみ押している間だけ有効。保存済みのキー設定がある場合はそちらが優先されます。HTMLで変更・保存できます。
7. HTMLのキー検知回数・読み込み済み数・音声処理状態・エラーを確認してください。モデル未読み込み・変換欠損時はキャラクター選択を維持し、原音に自動復帰せず無音となります。
8. 現版の変換条件は48kHz、リアルタイム、最大ホストブロック512サンプル以下です。512の場合は内部伝送992サンプル（20.67ms）で、総遅延20ms目標は未達です。条件外ではキャラクター選択時に変換音を出力できません。Wave Linkの実機動作は未検証です。
9. たぬえさ3のHTTP POST URLはHTMLのHTTP連携欄に表示されます。
10. 診断はVST3で自動実行。HTMLの診断欄でキー・モデル・GPU・波形異常・ホスト条件を確認し、診断データを保存できます。原本11件の照合結果とGPU試験推論は別に表示されます。正常なキャラクターは他の原本の不一致があっても利用可能です。原本交換後はWave Linkを再起動してください。EXE・CMDはWave Linkを起動しない場合の補助診断専用です。通常使用では起動不要です。
'@ | Set-Content (Join-Path $Output '使い方.txt') -Encoding utf8
# SHA256 manifest for delivered files including all three verified shared checkpoints.
Get-ChildItem $Output -File -Recurse | Where-Object {$_.Name -ne 'package-sha256.json'} | ForEach-Object {
 $rel=$_.FullName.Substring((Resolve-Path $Output).Path.Length+1)
 [pscustomobject]@{Path=$rel;SHA256=(Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant();Bytes=$_.Length}
} | ConvertTo-Json -Depth 3 | Set-Content (Join-Path $Output 'package-sha256.json')
