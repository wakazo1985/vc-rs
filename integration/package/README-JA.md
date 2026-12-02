# Wave Link 3 RVC — Windows x64 実機検証用候補

正式完成版ではありません。工程07のCPU検査に合格したコードを使用します。GPU動作・音質・遅延・キーの実機入力・Wave Link・たぬえさ3での連携は未確認です。

1. ZIPを解凍し、RVCフォルダを含む一式を固定の場所に置きます。
2. Wave Linkを完全終了します。
3. PowerShellで Configure-Paths.ps1 を実行します。既存settings.iniがある場合は停止し、明示的に -ReplaceExisting を指定した場合のみバックアップを作成して設定します。
4. VST3/RVCRealtime.vst3 フォルダ全体をWave LinkのVST3フォルダに入れます（既定 C:\Program Files\Common Files\VST3。書込時にはWindowsの権限確認が発生する場合があります）。同じプラグインIDの旧版と併用しないでください。通常使用は管理者権限不要の想定です。
5. Wave Linkを起動してRVC Realtimeを追加します。起動時は原音。モデルが読み込まれるまで変換音は出ない場合があります。
6. F7原音 / F8幼児 / F9少女 / F10低音男性 / F11ロボット / F12長押しエコー。プラグイン画面のControl URLから設定を変更します。
7. たぬえさ3 HTTP POST /select (slot=0〜4)。ポートはOS自動割当のため再起動時に変わる可能性があります。固定URLでの連携は未確定です。

エコー500ms / Mix60% は公開原本例の試験値。確定音質設定ではありません。モデルは原本SHA-256で照合。モデル再配布ライセンスは未確認のため個人検証用途に限定し、第三者に再配布しないでください。

公式RVC: https://github.com/RVC-Project/Retrieval-based-Voice-Conversion-WebUI/tree/81eed5e8f68b6bed1789f682fe78cdd324495afc
公式CUDA要件: requirments_cu128_py312.txt / torch 2.7.1+cu128 / torchaudio 2.7.1+cu128。
Workerログ: %TEMP%\RVCRealtime\logs
設定: %LOCALAPPDATA%\RVCRealtime\settings.ini
