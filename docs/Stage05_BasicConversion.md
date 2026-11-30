# 工程05 — 基本音声変換（公式原本）
対象: RVC公式 81eed5e8f68b6bed1789f682fe78cdd324495afc。

公式 VST3 と公式 worker_smoke.cpp を無改変でビルドする。モデル・インデックス・HuBERT・RMVPE・Python環境は同梱せず、Windowsに存在する原本を利用する。追加ダウンロードはこの検証パッケージから実行しない。

公式資料:
- https://github.com/RVC-Project/Retrieval-based-Voice-Conversion-WebUI/blob/81eed5e8f68b6bed1789f682fe78cdd324495afc/RVCRealtimeVST/README.en.md
- https://github.com/RVC-Project/Retrieval-based-Voice-Conversion-WebUI/blob/81eed5e8f68b6bed1789f682fe78cdd324495afc/RVCRealtimeVST/tools/worker_smoke.cpp
- https://docs.github.com/en/actions/reference/runners/github-hosted-runners
- https://docs.pytorch.org/docs/stable/generated/torch.cuda.is_available.html

## 検証データ
RVCRealtime.vst3: 公式 VST3 のフォルダ一式。
worker-test/rvc-worker-smoke.exe: 公式単体テスト。
worker-test/RVCRealtime.resources/worker/rvc_worker.py: 公式テスト用リソース。

## Windows上での検証
既存の公式 RVC ソースルート、Python exe、PTH、INDEX の実際のパスを指定する。例（PowerShell、展開先に移動済み）:
```powershell
& .\worker-test\rvc-worker-smoke.exe "RVC_ROOT" "PYTHON_EXE" "MODEL_PTH" "MODEL_INDEX"
```
INDEX は公式仕様で任意。追加の Block / Crossfade / Block count の引数は指定しない（公式初期値を維持）。公式テストの 48 kHz、220 Hz 正弦波入力、非ゼロ RMS 判定は元のコードに存在する検証条件であって製品設定ではない。出力行の frames, latency, infer_ms, output_rms, drops, status を確認する。終了コードだけでは CUDA 動作、声質、連続音声、ドロップなしを保証できない。工程03の GPU 検証と Wave Link の実マイク試験を別に確認する必要がある。音声の合格基準を新規設定しない。

Wave Link 側の確認は既存環境に公式 VST3 を読み込み、公式 UI で既存 RVC ルート、Python、モデル、INDEX を指定して Engine を有効にする。元の公式パラメータのまま基本変換の確認を行う。現在の配信用データを上書きする必要はない。公式版には今回の追加キャラクター制御機能は未実装。

## 状態
Windows CI はフォーマット検証、ビルド、worker リソースの SHA-256 同一性を確認する。CI にモデル原本や RTX 5070 Ti がないため、実際の音声変換、GPU、Wave Link、声質は未検証。工程04のモデル原本照合も残っている。最終配布物ではない。コード、DSP、依存関係、モデル・設定値を変更しない。新規追加は CI とこの説明のみ。
