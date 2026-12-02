# Wave Link 3 RVC — ターミナル不要版（実機検証候補）

1. GitHubのZIPを解凍し、中の製品ZIPも解凍します。
2. Wave Linkを完全終了します。
3. VST3/RVCRealtime.vst3 フォルダ全体を C:\Program Files\Common Files\VST3 にコピーします。同じプラグインIDの旧版は取り除いてください。コピー時はWindowsの権限確認が発生する場合があります。
4. Wave Linkを起動してマイクのエフェクトに RVC Realtime を追加します。Python・4モデルのパスはプラグインの実際の位置から自動取得します。ターミナル、PowerShell、初期設定スクリプトは不要です。
5. F7原音 / F8幼児 / F9少女 / F10低音男性 / F11ロボット / F12長押しエコー。既存のキー設定は保持されます。プラグイン画面のControl URLから変更できます。

RVC環境はVST3/Contents/Resources/RVC内に同梱しています。フォルダの中身を分割・移動しないでください。完全な同梱環境がある場合、古いINI・ホスト保存状態のモデルパスより同梱モデルを優先します。起動時は原音、切替中は原音、変換準備完了後に自動切替します。通常使用は管理者権限不要の想定です。

たぬえさ3 HTTP POST /select (slot=0〜4)。ポートはOS自動割当で変わる場合があります。設定: %LOCALAPPDATA%\RVCRealtime\settings.ini。Workerログ: %TEMP%\RVCRealtime\logs。
GPU・音質・遅延・Wave Link実機は未確認。エコー500ms / Mix60% は試験値。モデル再配布ライセンスは未確認のため個人検証用に限定してください。
公式RVC: https://github.com/RVC-Project/Retrieval-based-Voice-Conversion-WebUI/tree/81eed5e8f68b6bed1789f682fe78cdd324495afc
