# VoiceBank — Wave Link 3 実機検証用
1. ZIPをすべて解凍し、RVCフォルダとSetup.exeを同じ場所に置きます。
2. Wave Linkを完全終了します。
3. Setup.exeをダブルクリックし、「はい」を押します。4モデルとPythonのパスが自動設定されます。既存設定はバックアップし、ショートカット等のPaths以外の設定を維持します。
4. VST3が未導入の場合は、VST3/RVCRealtime.vst3フォルダ全体をWave LinkのVST3フォルダ（既定 C:\Program Files\Common Files\VST3）にエクスプローラーでコピーします。Windowsの書込権限確認が出る場合があります。同じIDの旧版と併用しないでください。既に同じ版を導入済みの場合はコピー不要です。
5. Wave Linkを起動し、RVC Realtimeを追加します。起動時は原音。F7原音、F8幼児、F9少女、F10低音男性、F11ロボット、F12長押しエコー。プラグインのControl URLからキーを変更できます。

ターミナル操作、PowerShell実行、Pythonの手動起動は不要です。Setup.exeはGUIアプリで、通常権限で動作します。RVC Workerは既存のCREATE_NO_WINDOWで起動します。
音声処理・モデル・初期値は前のlast_rvc版と同じです。GPU・Wave Link実機検証は未完了。HTTPポートの固定化も未完了です。
