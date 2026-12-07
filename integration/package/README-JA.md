# Wave Link 3 RVC — Windows x64 実機検証用候補

正式完成版ではありません。公式last_rvcを利用する単一常駐Workerの候補です。GPU動作・音質・遅延・キーの実機入力・Wave Link・たぬえさ3での連携は未確認です。

1. 配布ZIPを1回解凍します。RVCRealtime.vst3 フォルダ内にPython・RVC・モデルを同梱しています。
2. Wave Linkを完全終了します。
3. RVCRealtime.vst3 フォルダ全体を C:\Program Files\Common Files\VST3 にコピーします。旧版はWave Link終了中に取り除いてください。フォルダを分解しないでください。コピー時にWindowsの権限確認が発生する場合があります。
4. Wave Linkを起動してRVC Realtimeを追加します。必要に応じてプラグインを再スキャンします。
5. RVC・Python・2モデルの場所は自動認識します。セットアップEXE・BAT・ターミナル・初回パス入力は不要です。起動時は原音のまま1つのWorkerを起動し、Python・CUDA・幼児モデルを事前準備します。準備中も原音を維持し、実マイク音声は推論に送信しません。最初の幼児選択では準備済みモデルを再利用し、少女は公式last_rvc方式で切り替えます。低音男性とロボットはVST3内DSPです。設定画面で事前準備状態を確認できます。
6. F7原音 / F8幼児 / F9少女 / F10低音男性（匿名インタビュー風DSP） / F11ロボット（固定キャリア・ボコーダー） / F12長押しエコー。Control.urlは任意の設定変更とログ確認用です。プラグインのロード後に開きます。http://127.0.0.1:18765/control.html
7. たぬえさ3のオペレーションのURLタブに、Control.urlの「たぬえさ3連携」に表示される各キャラクターのURLをコピーして登録します。認証情報もURLに含まれるため、追加の引数は不要です。表示時間は3秒以上を推奨します。URLは共有しないでください。HTMLタブで使用する場合は同じ欄のHTMLファイル方式を展開し、同梱HTMLと共通引数を登録できます。固定ポート18765。


公式RVC: https://github.com/RVC-Project/Retrieval-based-Voice-Conversion-WebUI/tree/81eed5e8f68b6bed1789f682fe78cdd324495afc
公式CUDA要件: requirments_cu128_py312.txt / torch 2.7.1+cu128 / torchaudio 2.7.1+cu128。
たぬえさ3専用HTMLはoriginal.html / child.html / girl.html / male.html / robot.htmlの5種類。URLタブ専用の5つの操作URLはControlに表示します。通常の手動切替はControlのキャラクター選択を使用します。エコーはF12長押しです。

自動診断ログ・Workerログ: %TEMP%\RVCRealtime\logs
通常使用中に自動記録します。記録開始・停止操作は不要です。「ログダウンロード」で保存済み診断ログ（最大12ファイル）・最新16 Workerログ（各末尾1MiBまで）・直近のメモリ履歴を1つの .log として取得できます。取得中も記録を継続し、直近の記録が保存済みログと重複する場合があります。Control.urlの「不具合診断ログ（自動保存）」から状態と直近ログを確認できます。診断履歴は1セッション約8MiB×4ファイルで循環保存し、過去8ファイルを保持。保存失敗・削除失敗・欠落件数を表示します。終了時にも保存を再試行しますが、保存先が復旧しない場合は未保存ログが失われることがあります。音声自体は録音しません。推論時間・無音疑い・音声不足・ピーク・異常値・切替・キー・設定・HTTP操作を記録します。無音疑い・フルスケール到達は確定した音質異常ではありません。
設定: %LOCALAPPDATA%\RVCRealtime\settings.ini（HTMLで保存したPathsセクションの設定はホストが古い状態を復元した場合にも優先されます。Hotkeysセクションは保持されます。）

複数インスタンス：同じWindowsセッションでは最初に制御権を取得した1インスタンスだけがWorker・キー監視・HTTP・INI保存を使用します。追加インスタンスは原音のみです。所有インスタンスを終了してから待機側の設定画面を開き直すと再取得を試みます。旧版との混在は対象外です。


たぬえさ3用HTML: 同梱VNyanCommand.htmlと同様にWebSocketで送信します。認証済みの切替操作のみ受け付け、受付中（409）のときのみ最大10回再試行します。診断ログにslotと受付結果を記録します（認証情報は記録しません）。実機互換性は未検証です。




F10はSignalsmith Stretch MIT版をVST3へ静的組込み。Pitch -8、Formant基準 -4半音（旧Formant欄は補正値）。F11は固定100Hzキャリアの12帯域ボコーダーで人工雑音を加えません。RVCモデルは幼児・少女のみ、旧モデルの4ファイルは配布対象外。旧パラメータIDと保存値を互換性のため保持し、不要なDSP側項目はControlで非表示。音質・Wave Link実機は未検証です。
Signalsmith Stretch: https://github.com/Signalsmith-Audio/signalsmith-stretch/tree/88061fd4eda56a2353c5d65c74aa3f4ccf76f9da ; Linear: https://github.com/Signalsmith-Audio/linear/tree/7bb1c8f36794d6980080ce817c91f8da8fe56a66 。両MITライセンスは同梱ソース内。

幼児・少女の個別設定はPitch・Formant・INDEX・RMS Mix。Gate・Block・Crossfade・Context・F0 MethodはRVC用、Mix・Outputは共通。F10のPitch・Formant補正だけがDSP個別設定として有効です。旧ホストIDは互換性のため維持し、不要な項目はControl上に表示しません。既存の保存済み設定は維持します（旧版からの既存移行処理を除く）。

F10切替中は変換器の準備が終わるまで原音を出力し、準備後は8msのフェードで変換音に移行します。Controlの出力表示は準備中も原音となります。全ホストブロックの無音検査を追加。

DSPの過大入力に対する滑らかなピーク保護、Mix/Outputの10ms平滑化、フィルターの微小状態抑制を追加。ロボットの開始時も8msで原音から加工音へ移行します。数値検査は過大入力、無音入力、エコー再起動、定常RMSと全ブロックを対象とします。実際の声での聴感確認は別途必要です。
参考: https://signalsmith-audio.com/code/stretch/ ; https://docs.juce.com/master/classjuce_1_1dsp_1_1DryWetMixer.html ; https://www.dsprelated.com/freebooks/pasp/Artificial_Reverberation.html

追加監査修正：原音・DSP間の出力切替には旧音声を再生せず短い不連続補正を適用。低音男性の定常Mixは同じ遅延の信号で混合。原音・ロボットの通知遅延は0。F12の新規押下・実出力切替時にエコー履歴を消去。RVC設定エラーはDSPから分離。旧ホストIDは保持。ホストの動的遅延通知対応と実際の音質は未検証。旧DelayソースはGit履歴・過去の監査にのみ保持し、現行ビルドへのコピーおよび完全版ZIPへの収録から除外します。ライセンスの記録は保持します。現行単体試験はHoldEchoを使用します。

再監査：切替補正を有界な補間へ変更、エコー消去を含む最終出力段で補正。RVC変換ブロックに非有限値があれば原音へ退避し、加工音は過大振幅を制限。Steinberg公式仕様とiPlug2 SetLatencyに従い、選択モードの公称遅延を通知する検証候補へ変更。原音・ロボットは0、RVCは公式VSTの2ブロック値、低音男性はSignalsmithの入力＋出力遅延。RVC実測遅延、切替時の一時原音、およびWave Linkの再初期化時の動作は未検証です。

完全版の分割配布は同一ビルドの全検査合格後に実行し、検査報告のSHA-256から元ZIPを確認します。過去の配布ブランチの固定artifact IDは使用しません。分割ファイルは最大300MiB、全18個。復元HTMLはChromiumで通常結合・欠損・破損・書込み失敗・キャンセル・非対応ブラウザを検査します（保存先選択と書込みはテスト代替であり、4.7GB実保存は未検証）。

公式根拠: https://steinbergmedia.github.io/vst3_doc/vstinterfaces/classSteinberg_1_1Vst_1_1IAudioProcessor.html ; https://iplug2.github.io/docs/_i_plug_v_s_t3_8cpp_source.html ; https://github.com/Signalsmith-Audio/signalsmith-stretch/blob/88061fd4eda56a2353c5d65c74aa3f4ccf76f9da/README.md 。RVC推論ASTは固定公式VSTと比較し、公式GUIの10ms重複リサンプル代入だけ許容します。GPU実推論は別途必須です。

音質修正候補: F10はSignalsmith公式presetDefault (split computation有効)とPitch -8を使用。Formant=0は独立フォルマント補正なし、非ゼロはピッチ連動の声質からの相対補正。旧版の隠れた-4加算を廃止し、既存の個別設定値・キー・モデル構成は保持。F11は18帯域、最大8kHzの帯域制限付き100Hz搬送波、Schroeder位相、1/sqrt(k)倍音振幅、RMS .40、処理ゲイン3.5へ変更。これは比較検査で帯域音量差を縮小した候補であり、聴感・実機検査の合格を意味しない。資料: https://github.com/Signalsmith-Audio/signalsmith-stretch/blob/88061fd4eda56a2353c5d65c74aa3f4ccf76f9da/README.md ; https://www.dsprelated.com/freebooks/sasp/Dudley_s_Channel_Vocoder.html ; https://doi.org/10.1088/0967-3334/36/5/895 。


ロボット設定修正：ControlでPitch（既存ID19、0=100Hz、±24半音）とFormant（既存ID24、共鳴シフト±12半音）を表示し、F11のDSPへ接続。Pitchに応じた帯域制限付き搬送波、Formantによるスペクトル包絡移動。共通Mix 100%は加工音のみ、0%は原音のみ。既存保存値、他キャラ、エコーは維持。旧RVC専用INDEX/RMSは使わないため非表示。公式参考 https://www.ableton.com/en/manual/live-audio-effect-reference/ ; https://tal-software.com/products/tal-vocoder 。実機の聴感は未検証。


幼児たぬえさ診断: control_select に要求・反映前後・実出力・準備状態・世代、worker_select にモデル選択・事前準備再利用・世代を追加。認証トークンは記録しない。GPUなしの統合検査では幼児・少女の操作受付と実変換を区別し、audio_verified=falseと記録。実機での幼児不反応の原因はログで特定する必要がある。

入力経路診断: 音声データ自体は保存せず、モノラル化前の左右別ピーク、入力チャンネル数、入力バスなしのフレーム数、左右相殺疑いフレーム数、ホストOnReset累計、遅延通知累計を追加。提供ログの幼児切替は受付・変換出力成功だが、その前にモノラル入力ピークがゼロになった。原因の断定はせず、音声処理・マイクミュート・切替動作は変更しない。検査は左右別・逆相・無音・モノラル・入力なし。


2026-12-07再構築: F11は旧18バンド処理を廃止。mda TalkBox (Paul Kellett/mda、MIT port Shane Dunne, 66d0536c142af567bb2fe4f547aa61379faaca00) のLPC/Durbin再合成、50%重複窓、半レート処理を利用。Pitchは搬送波0=100Hz、Formantは分析窓再サンプリング。新DSPはWALL-E学習モデルではなく、ロボット風再合成。既存のF10 Signalsmith処理は維持。F12は独立した調整可能なエコー（時間30–500ms、レベル0–100%、反復0–85%、候補初期値120ms/55%/50%）。リバーブなし。F12の実際のエコー加算ピークを診断に記録。25個の旧IDは維持し、3個追加。実機音質は未確認。
参考: https://github.com/pluginguru/mda-effects/tree/66d0536c142af567bb2fe4f547aa61379faaca00 ; https://cdn.roland.com/assets/media/pdf/COSM_EffectsList_E_.pdf#page=15 ; https://manual.audacityteam.org/man/echo.html 。

mda TalkBox MIT license (bundled notice):
MIT License

Copyright (c) 2019 Shane Dunne

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

