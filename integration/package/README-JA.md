# Wave Link 3 RVC — Windows x64 実機検証用候補

正式完成版ではありません。公式last_rvcを利用する単一常駐Workerの候補です。GPU動作・音質・遅延・キーの実機入力・Wave Link・たぬえさ3での連携は未確認です。

1. ZIPを解凍し、RVCフォルダを含む一式を固定の場所に置きます。
2. Wave Linkを完全終了します。
3. 初期設定にPowerShell・BAT・ターミナルは不要です。
4. VST3/RVCRealtime.vst3 フォルダ全体をWave LinkのVST3フォルダに入れます（既定 C:\Program Files\Common Files\VST3。書込時にはWindowsの権限確認が発生する場合があります）。同じプラグインIDの旧版と併用しないでください。通常使用は管理者権限不要の想定です。
5. Wave Linkを起動してRVC Realtimeを追加します。同梱の Control.url をダブルクリックするか、ブラウザで http://127.0.0.1:18765/control.html を開き、解凍先のRVCフォルダの絶対パスを入力します。「同梱モデル・Pythonのパスを自動入力」→「設定を保存・反映」。音声設定やキーも同じHTML画面で変更します。起動時は原音。最初のキャラクター選択でWorkerを起動し、以降は公式last_rvcを利用してモデルを変更します。モデル切替中は原音を出力し、変換準備完了後に自動切替します。原音選択時はWorkerを保持して推論を停止します。
6. F7原音 / F8幼児 / F9少女 / F10低音男性 / F11ロボット / F12長押しエコー。プラグイン画面のControl URLから設定を変更します。設定した6つのFキーのみをWindowsの押下・解放イベントで扱います。他アプリへの入力は遮断しません。キー監視を開始できない場合はプラグイン画面の状態欄にエラーを表示します。
7. 設定画面は http://127.0.0.1:18765/control.html 。たぬえさ3 HTTP POST http://127.0.0.1:18765/select (slot=0〜4)。ポート18765を固定し、他のポートには自動変更しません。接続先は1インスタンス専用です。ポート競合時はプラグイン画面にエラーが出ます。競合を解消してプラグインの設定画面（エディター）を開き直すと、同じポートで再試行します。プラグインの再読み込みでも再試行できます。実際のWave Link再起動後の接続は実機検証対象です。

エコー500ms / Mix60% は公開原本例の試験値。確定音質設定ではありません。モデルは原本SHA-256で照合。モデル再配布ライセンスは未確認のため個人検証用途に限定し、第三者に再配布しないでください。

公式RVC: https://github.com/RVC-Project/Retrieval-based-Voice-Conversion-WebUI/tree/81eed5e8f68b6bed1789f682fe78cdd324495afc
公式CUDA要件: requirments_cu128_py312.txt / torch 2.7.1+cu128 / torchaudio 2.7.1+cu128。
Workerログ: %TEMP%\RVCRealtime\logs
設定: %LOCALAPPDATA%\RVCRealtime\settings.ini（HTMLで保存したPathsセクションの設定はホストが古い状態を復元した場合にも優先されます。Hotkeysセクションは保持されます。）

複数インスタンス：同じWindowsセッションでは最初に制御権を取得した1インスタンスだけがWorker・キー監視・HTTP・INI保存を使用します。追加インスタンスは原音のみです。所有インスタンスを終了してから待機側の設定画面を開き直すと再取得を試みます。旧版との混在は対象外です。
