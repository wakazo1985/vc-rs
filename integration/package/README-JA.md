# Wave Link 3 RVC — Windows x64 実機検証用候補

正式完成版ではありません。公式last_rvcを利用する単一常駐Workerの候補です。GPU動作・音質・遅延・キーの実機入力・Wave Link・たぬえさ3での連携は未確認です。

1. 配布ZIPを1回解凍します。RVCRealtime.vst3 フォルダ内にPython・RVC・モデルを同梱しています。
2. Wave Linkを完全終了します。
3. RVCRealtime.vst3 フォルダ全体を C:\Program Files\Common Files\VST3 にコピーします。旧版はWave Link終了中に取り除いてください。フォルダを分解しないでください。コピー時にWindowsの権限確認が発生する場合があります。
4. Wave Linkを起動してRVC Realtimeを追加します。必要に応じてプラグインを再スキャンします。
5. RVC・Python・2モデルの場所は自動認識します。セットアップEXE・BAT・ターミナル・初回パス入力は不要です。起動時は原音のまま1つのWorkerを起動し、Python・CUDA・幼児モデルを事前準備します。準備中も原音を維持し、実マイク音声は推論に送信しません。最初の幼児選択では準備済みモデルを再利用し、少女は公式last_rvc方式で切り替えます。低音男性とロボットはVST3内DSPです。設定画面で事前準備状態を確認できます。
6. F7原音 / F8幼児 / F9少女 / F10低音男性（匿名インタビュー風DSP） / F11ロボット（固定キャリア・ボコーダー） / F12長押しエコー。Control.urlは任意の設定変更とログ確認用です。プラグインのロード後に開きます。http://127.0.0.1:18765/control.html
7. たぬえさ3のオペレーションのURLタブに、Control.urlの「たぬえさ3連携」に表示される各キャラクターのURLをコピーして登録します。認証情報もURLに含まれるため、追加の引数は不要です。表示時間は3秒以上を推奨します。URLは共有しないでください。HTMLタブで使用する場合は同じ欄のHTMLファイル方式を展開し、同梱HTMLと共通引数を登録できます。固定ポート18765。

エコーは8並列ダンプ付きコムフィルターと4段拡散フィルターによる残響。F12長押し中だけ有効、押下・解除は10msで滑らかに切り替えます。実機での聴感は未確認です。モデルは原本SHA-256で照合。モデル再配布ライセンスは未確認のため個人検証用途に限定し、第三者に再配布しないでください。

公式RVC: https://github.com/RVC-Project/Retrieval-based-Voice-Conversion-WebUI/tree/81eed5e8f68b6bed1789f682fe78cdd324495afc
公式CUDA要件: requirments_cu128_py312.txt / torch 2.7.1+cu128 / torchaudio 2.7.1+cu128。
たぬえさ3専用HTMLはoriginal.html / child.html / girl.html / male.html / robot.htmlの5種類。URLタブ専用の5つの操作URLはControlに表示します。通常の手動切替はControlのキャラクター選択を使用します。エコーはF12長押しです。

自動診断ログ・Workerログ: %TEMP%\RVCRealtime\logs
通常使用中に自動記録します。記録開始・停止操作は不要です。「ログダウンロード」で保存済み診断ログ（最大12ファイル）・最新16 Workerログ（各末尾1MiBまで）・直近のメモリ履歴を1つの .log として取得できます。取得中も記録を継続し、直近の記録が保存済みログと重複する場合があります。Control.urlの「不具合診断ログ（自動保存）」から状態と直近ログを確認できます。診断履歴は1セッション約8MiB×4ファイルで循環保存し、過去8ファイルを保持。保存失敗・削除失敗・欠落件数を表示します。終了時にも保存を再試行しますが、保存先が復旧しない場合は未保存ログが失われることがあります。音声自体は録音しません。推論時間・無音疑い・音声不足・ピーク・異常値・切替・キー・設定・HTTP操作を記録します。無音疑い・フルスケール到達は確定した音質異常ではありません。
設定: %LOCALAPPDATA%\RVCRealtime\settings.ini（HTMLで保存したPathsセクションの設定はホストが古い状態を復元した場合にも優先されます。Hotkeysセクションは保持されます。）

複数インスタンス：同じWindowsセッションでは最初に制御権を取得した1インスタンスだけがWorker・キー監視・HTTP・INI保存を使用します。追加インスタンスは原音のみです。所有インスタンスを終了してから待機側の設定画面を開き直すと再取得を試みます。旧版との混在は対象外です。


たぬえさ3用HTML: 同梱VNyanCommand.htmlと同様にWebSocketで送信します。認証済みの切替操作のみ受け付け、受付中（409）のときのみ最大10回再試行します。診断ログにslotと受付結果を記録します（認証情報は記録しません）。実機互換性は未検証です。

各モデルの個別設定はPitch・Formant・INDEX・RMS Mixの4項目（合計16項目）。Gate・Block・Crossfade・Context・F0 Method・Mix・Outputは全モデル共通の7項目に戻しました。初期値はGate -60dB、Block 130ms、Crossfade 80ms、Context 2000ms、RMVPE、Mix 100%、Output 0dB。旧版の保存済み共通値（旧Roo側のID）を引き継ぎます。各モデル切替でBlock・Crossfade・Contextが変わらない構成です。低音男性の今回の試験移行を除き、既存Pitch・INDEX・RMS Mixの保存値を維持します。原音・エコー・ショートカットは変更しません。

Formantの試験初期値：Roo +3、D +1、James Earl Jones 0、WALL-E 0（半音）。旧22/46項目の状態から移行する際もこのFormant初期値を適用します。HTMLで保存した新設定は以後保持します。低音男性のみ試験設定をPitch -8、Formant 0、INDEX 0.50、RMS Mix 0.25へ変更します。既存のHTML保存設定も初回だけこの4項目を移行し、以降の保存値は維持します。HTML保存がない構成では試験値を使用し、Controlで保存すれば次回から保持します。WALL-Eとその他の設定値は変更しません。音質改善は未確認です。診断ログには設定形式とパラメータ数を記録します。旧46項目のホストID 30/38は新23/24へ変更されるため、旧Formantオートメーションは再割当が必要です。旧重複設定は使用しません。音質は実機未検証です。


F10はSignalsmith Stretch MIT版をVST3へ静的組込み。Pitch -8、Formant基準 -4半音（旧Formant欄は補正値）。F11は固定100Hzキャリアの12帯域ボコーダーで人工雑音を加えません。RVCモデルは幼児・少女のみ、旧モデルの4ファイルは配布対象外。旧パラメータIDと保存値を互換性のため保持し、不要なDSP側項目はControlで非表示。音質・Wave Link実機は未検証です。
Signalsmith Stretch: https://github.com/Signalsmith-Audio/signalsmith-stretch/tree/88061fd4eda56a2353c5d65c74aa3f4ccf76f9da ; Linear: https://github.com/Signalsmith-Audio/linear/tree/7bb1c8f36794d6980080ce817c91f8da8fe56a66 。両MITライセンスは同梱ソース内。残響の構成参考: https://www.dsprelated.com/freebooks/pasp/Artificial_Reverberation.html 。
