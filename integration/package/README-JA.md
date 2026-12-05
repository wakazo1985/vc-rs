# Wave Link 3 RVC — Windows x64 実機検証用候補

正式完成版ではありません。公式last_rvcを利用する単一常駐Workerの候補です。GPU動作・音質・遅延・キーの実機入力・Wave Link・たぬえさ3での連携は未確認です。

1. 配布ZIPを1回解凍します。RVCRealtime.vst3 フォルダ内にPython・RVC・モデルを同梱しています。
2. Wave Linkを完全終了します。
3. RVCRealtime.vst3 フォルダ全体を C:\Program Files\Common Files\VST3 にコピーします。旧版はWave Link終了中に取り除いてください。フォルダを分解しないでください。コピー時にWindowsの権限確認が発生する場合があります。
4. Wave Linkを起動してRVC Realtimeを追加します。必要に応じてプラグインを再スキャンします。
5. RVC・Python・4モデルの場所は自動認識します。セットアップEXE・BAT・ターミナル・初回パス入力は不要です。起動時は原音のまま1つのWorkerを起動し、Python・CUDA・幼児モデルを事前準備します。準備中も原音を維持し、実マイク音声は推論に送信しません。最初の幼児選択では準備済みモデルを再利用し、他のボイスは公式last_rvc方式で切り替えます。設定画面で事前準備状態を確認できます。
6. F7原音 / F8幼児 / F9少女 / F10低音男性（James Earl Jones、Pitch -8） / F11ロボット（WALL-E、Pitch 0） / F12長押しエコー。Control.urlは任意の設定変更とログ確認用です。プラグインのロード後に開きます。http://127.0.0.1:18765/control.html
7. たぬえさ3のオペレーションのHTMLタブには、Control.url内「たぬえさ3連携用HTML」に表示されたフォルダの5ファイル（original/child/girl/male/robot.html）を登録します。HTML引数は空欄、表示時間1秒以上推奨。起動時にユーザー設定領域へ自動生成され、手動コピー・追加アプリ不要です。個別認証情報を含むのでファイルの共有は禁止。固定ポート18765、1インスタンスのみ制御。設定とログは従来どおりユーザー書込可能領域に保存します。VST3内部にログや設定を書き込む必要はありません。

エコーは250ms間隔・フィードバック45%・全体Wet40%の試験値で、減衰しながら反復します。F12を離すと即時解除します。実機での聴感は未確認です。モデルは原本SHA-256で照合。モデル再配布ライセンスは未確認のため個人検証用途に限定し、第三者に再配布しないでください。

公式RVC: https://github.com/RVC-Project/Retrieval-based-Voice-Conversion-WebUI/tree/81eed5e8f68b6bed1789f682fe78cdd324495afc
公式CUDA要件: requirments_cu128_py312.txt / torch 2.7.1+cu128 / torchaudio 2.7.1+cu128。
ボイス別切替HTML（Control.urlにも一覧表示）：
- 原音: http://127.0.0.1:18765/original.html
- 幼児: http://127.0.0.1:18765/child.html
- 少女: http://127.0.0.1:18765/girl.html
- 低音男性: http://127.0.0.1:18765/male.html
- ロボット: http://127.0.0.1:18765/robot.html

各URLをブラウザで開くと切替要求を送信します。準備中・自動再試行中・完了・再試行上限・エンジンOFFは画面に表示されます。音声コールバックまたは操作反映が15秒以上停止した場合は切替未確認を表示します（モデル読込の期限ではなく、要求も取り消しません）。エコーはF12長押しです。

自動診断ログ・Workerログ: %TEMP%\RVCRealtime\logs
通常使用中に自動記録します。記録開始・停止操作は不要です。「ログダウンロード」で保存済み診断ログ（最大12ファイル）・最新16 Workerログ（各末尾1MiBまで）・直近のメモリ履歴を1つの .log として取得できます。取得中も記録を継続し、直近の記録が保存済みログと重複する場合があります。Control.urlの「不具合診断ログ（自動保存）」から状態と直近ログを確認できます。診断履歴は1セッション約8MiB×4ファイルで循環保存し、過去8ファイルを保持。保存失敗・削除失敗・欠落件数を表示します。終了時にも保存を再試行しますが、保存先が復旧しない場合は未保存ログが失われることがあります。音声自体は録音しません。推論時間・無音疑い・音声不足・ピーク・異常値・切替・キー・設定・HTTP操作を記録します。無音疑い・フルスケール到達は確定した音質異常ではありません。
設定: %LOCALAPPDATA%\RVCRealtime\settings.ini（HTMLで保存したPathsセクションの設定はホストが古い状態を復元した場合にも優先されます。Hotkeysセクションは保持されます。）

複数インスタンス：同じWindowsセッションでは最初に制御権を取得した1インスタンスだけがWorker・キー監視・HTTP・INI保存を使用します。追加インスタンスは原音のみです。所有インスタンスを終了してから待機側の設定画面を開き直すと再取得を試みます。旧版との混在は対象外です。

交換モデル: James Earl Jones 445 epochs / WALL-E 300 epochs（両方RVC v2、32kHz）。配布者: @Th4t-Ai-Guy。個人検証用。配信利用・再配布権は未確認。

たぬえさ3用HTML: 操作受付中（HTTP 409）に限り最大10回再試行します。通信不能・認証拒否等はHTML画面にエラーを表示します。Streamlabsのたぬえさブラウザソース（forOBS3.html）が動作していることを確認してください。診断ログにはたぬえさPOSTとOPTIONSのHTTP状態・Origin分類（認証情報なし）を記録します。実機互換性は未確認です。

各モデルの個別設定はPitch・Formant・INDEX・RMS Mixの4項目（合計16項目）。Gate・Block・Crossfade・Context・F0 Method・Mix・Outputは全モデル共通の7項目に戻しました。初期値はGate -60dB、Block 130ms、Crossfade 80ms、Context 2000ms、RMVPE、Mix 100%、Output 0dB。旧版の保存済み共通値（旧Roo側のID）を引き継ぎます。各モデル切替でBlock・Crossfade・Contextが変わらない構成です。既存Pitch・INDEX・RMS Mixの保存値を維持します。原音・エコー・ショートカットは変更しません。

Formantの試験初期値：Roo +3、D +1、James Earl Jones -1、WALL-E 0（半音）。旧22/46項目の状態から移行する際もこのFormant初期値を適用します。HTMLで保存した新設定は以後保持します。既存のPitch・INDEX・RMS Mixの初期値と保存値は今回変更しません。旧46項目のホストID 30/38は新23/24へ変更されるため、旧Formantオートメーションは再割当が必要です。旧重複設定は使用しません。音質は実機未検証です。
