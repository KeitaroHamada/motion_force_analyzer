# CLAUDE.md — プロジェクト引き継ぎメモ

このファイルは Claude Code が起動時に自動で読み込む、プロジェクトの背景・状況の共有用ドキュメント。
プロジェクトのルートに置くこと。

## プロジェクト概要

**モーションキャプチャと床反力計を用いた動作解析システムの構築**(卒業研究 / 伊藤研 / 濱田圭太朗）。

本研究の本来の目的は次の 2 つ:

1. **モーションキャプチャ (OptiTrack + Motive) と床反力計を同じ時間軸で正確に同期して計測する**こと
2. MC と床反力から**パワー・エネルギーなどの派生量をリアルタイムに計算し、グラフ等で描画する**こと

そのために、MC の身体座標と床反力計の出力を同一PC上で低遅延に受信し、リアルタイム表示・
記録・再生・相関解析を行うC++デスクトップアプリ `MotionForceAnalyzer` を開発している。

**心肺蘇生(胸骨圧迫)の動作評価はその応用先**であり、動作確認・検証も胸骨圧迫を用いて行う。
胸骨圧迫では、姿勢と発揮される力の関係を定量的に評価することで、力損失の少ない効果的な
圧迫動作の指標を明らかにすることを狙う。仕組みは汎用的なので、スクワットなど他の動作解析にも使える。

前史: かなり以前は、Motive の座標を Arduino の DAC で電圧として出力し、GL7000 で床反力と
一緒に記録する方式で同期していた。現在の「NatNet と GL7000 を PC 上で同じクロックにそろえる」
方式はその後継 (同期精度は下記の衝撃試験で検証済み)。

## システム構成

```
[被験者] --胸骨圧迫--> [光学式MC: OptiTrack/Motive] --NatNet(UDP,localhost)--> [PC]
[被験者] --荷重-------> [床反力計] --アナログ電圧--> [Graphtec GL7000: アンプ] --USB(gtcusbr.dll)--> [PC]
[PC]: 自作アプリ MotionForceAnalyzer (C++ / Dear ImGui + ImPlot)
      リアルタイム表示 / 記録(CSV) / 再生 / 相関解析
```

## 技術スタック

- 言語: C++17
- UI: Dear ImGui + ImPlot
- ウィンドウ/GL: GLFW + OpenGL3 + glad
- モーキャプ受信: NatNet SDK 4.x (C++)
- GL7000: Graphtec USB DLL (gtcusbr.dll, LoadLibrary で動的ロード)
- メトロノーム音: winmm
- ビルド: CMake + vcpkg + Visual Studio (フォルダを開く方式)
- バージョン管理: git + GitHub (private リポジトリ motion_force_analyzer)

## ディレクトリ構成

```
motion_force_analyzer/
├ CMakeLists.txt          vcpkg依存 + NatNet SDK手動リンク + gtcusbr.dll コピー
├ GL7000_SDK/             GL7000 SDK (gitignore 対象。各環境で手元に配置)
├ CLAUDE.md               このファイル
├ README.md               使い方
├ SETUP.md                git/GitHub/Claude Code移行手順
├ .gitignore
├ tests/
│  └ selftest.cpp         ハードウェア不要の自己テスト (MotionForceAnalyzerTests.exe / ctest)
└ src/
   ├ main.cpp             UI本体 (ImGui+ImPlot)。ウィンドウ名 "Motion Force Analyzer"
   ├ DataBus.h/.cpp       中央データストア (チャンネルごとのリングバッファ + 通し番号)
   ├ NatNetSource.h/.cpp  Motive受信 (アセット名取得、複数ターゲット、露光時刻補正)
   ├ GL7000Source.h/.cpp  GL7000 USB 受信スレッド (FIFO ":MEAS:OUTP:ACK?" / Poll ":MEAS:OUTP:ONECSV?")
   ├ Metronome.h/.cpp     CPR用メトロノーム (別スレッドでクリック音)
   ├ Recorder.h/.cpp      CSV記録 (別スレッド、v2 イベント行形式)
   ├ Player.h/.cpp        CSV再生 (v1/v2 両対応)
   ├ Sync.h/.cpp          2チャンネルを共通時刻グリッドに線形補間
   ├ ImpactAnalysis.h/.cpp 衝撃試験から MC と床反力の残留遅延を推定
   └ CprAnalysis.h/.cpp   胸骨圧迫 (ばね板): 変位・速度・パワー・仕事、F-d の線形性、サイクル
```

Arduino (GIGA R1) による床反力入力は 2026-11 に廃止した(SerialSource とスケッチは削除。
必要なら git 履歴 `f4cc85a` を参照)。

実行ファイル名 / CMakeプロジェクト名: **MotionForceAnalyzer**

## 重要な環境依存事項

- **NatNet SDK のパス**: CMakeLists.txt の `NATNET_ROOT` は
  `C:/Users/r04i28/Documents/NatNet_SDK_4.4_windows/NatNetSDK`。
  ライブラリ名 `NATNET_LIB_NAME` / DLL名 `NATNET_DLL_NAME` は CMake 変数で切替可能。
  既定は `NatNetLib.lib` / `NatNetLib.dll`。環境により `NatNetLibClient.lib` / `NatNetML.dll`
  が正しい場合があるので、リンクエラー時は CMake キャッシュでこれらを変更する。
- **vcpkg**: `C:/vcpkg`(ツールチェーン: `C:/vcpkg/scripts/buildsystems/vcpkg.cmake`)。
  依存: `glfw3 imgui[core,glfw-binding,opengl3-binding] implot glad`
- **Visual Studio**: 「フォルダを開く」でCMakeプロジェクトとして扱う。
  CMake設定でツールチェーンファイルにvcpkgを指定済み。
- **学校ネットワークはプロキシ経由**: `http://http-p.srv.cc.suzuka-ct.ac.jp:8080`
  git/npm/vcpkg などのダウンロードでプロキシ設定が必要な場合がある。
  PowerShell だと npm.ps1 実行がブロックされるので cmd を使うか実行ポリシーを変更。
- **GL7000 SDK**: CMake 変数 `GL7000_SDK_ROOT`(既定 `<repo>/GL7000_SDK`)。
  `USB/64bit DLL/gtcusbr.dll` をビルド後に出力先へコピーする。64bit版は import lib が
  無いため静的リンクせず、`GL7000Source.cpp` で LoadLibrary/GetProcAddress する。

## ハードウェア構成の実測メモ

- 床反力計の出力は 0〜約600mV(無負荷時ほぼ0V)。2026-12-09 実測 (CH2-3): 無負荷 約 0.040V (ノイズ ±2mV)、
  人が乗ると 0.8〜1.06V → 1V レンジを超えうるので **既定レンジを `2V`** にした。
- GL7000 での床反力計の実配線は **Analog Unit2 CH3 (`CH2-3`)**。UI 既定値: レンジ `2V`、サンプル間隔 `10MS`。
  床反力計は 4 枚あり、ほかに CH5-3 / CH4-3 にもつながっている (押すと約 +0.54V)。
  2026-12-09 は CH2-3 のケーブルが GL7000 から抜けていて ±50mV のノイズだけだった (挿して解決)。
  配線が分からなくなったら `--gl7000-scan SEC` (全 ch を ON にして読み、動いた ch を表示)。
- GL-Connection (Graphtec 純正ソフト) が起動していると USB を占有し、本アプリは
  「GL7000 が見つかりません」になる。
- GL7000 は fw 2.20、アナログ 70ch (7ユニット×10ch)。`:MEAS:OUTP:REC?` → 160 バイト/レコード
  (アナログ 70 word + アラーム 7 + AO + M + S)。OFF の CH は 32766 が入る。
- `:AMP:CH2-3?` の応答は `:AMP:CH2-3:INP DC;...` とユニット-CH 形式のまま返る
  (通し番号 13 にはならない)。通し番号は (unit-1)*10+ch で自前計算する。
- FIFO 方式の実測: 100Hz で取りこぼし無し、時刻推定の不確かさ幅 約 1ms。
  2026-12-09: 1MS / 2MS でも 15 秒間 FIFO のまま overflow 0・欠損 0・平均間隔ちょうど (不確かさ幅 0.7〜0.9ms)。
- Motive は **3.1.0 Beta 1**(同一 PC、127.0.0.1:1510/1511)。2026-12-09 時点:
  - Multicast では Connect が失敗し **Unicast で接続できる** → NatNetSource は Multicast → Unicast の順に試す
  - フレームの `CameraMidExposureTimestamp` が **0** で届く (CameraDataReceivedTimestamp / TransmitTimestamp は入る)
    → 露光時刻が 0 なら CameraDataReceivedTimestamp で代用する (カメラ稼働・剛体トラッキング中も 0 だった)
  - 登録済み剛体は `Rigid Body 001` (ID 1)。衝撃試験に使った

## アプリ (MotionForceAnalyzer) の現状 (Phase 1 完了 / Phase 2 進行中)

実装済み:
- Live モード: NatNet + GL7000 を別スレッド受信 → 時系列グラフ表示
- Replay モード: CSV読込 → Play/Pause/Speed/Seek
- X-Yプロット + 統計(平均/標準偏差/相関係数)

Phase 2 で追加:
- CPR メトロノーム: 既定 110 BPM (40〜180)、30拍ごとにアクセント音 (30:2)、拍の点滅表示
- NatNet: 接続時に GetDataDescriptionList() でスケルトン名・ボーン名・剛体名を取得し、
  UI のコンボで選んで**複数ターゲットを同時に**追跡。各ターゲットは `<label>.X/Y/Z`
  (label = ボーン名 / 剛体名。スケルトンが複数あれば `<スケルトン名>.<ボーン名>`)。
  ボーンはボーン ID (sRigidBodyData::ID の下位16bit) で照合。記録中はターゲット編集不可。
  スケルトンが Local 座標で配信されていそうなら警告 (ボーン位置 ≒ 記述の offset で判定)。
- 時刻同期:
  - MC のサンプル時刻 = 受信時刻 − SecondsSinceHostTimestamp(CameraMidExposureTimestamp)
    (0 で届いたら CameraDataReceivedTimestamp で代用。UI に `(mid-exposure)` / `(camera recv)`、
    status.json に `natnet_connection` / `natnet_frames` / `natnet_frames_exposure_time` /
    `natnet_frames_camera_recv_time` を出す)
    (カメラ露光中央時刻。Motive と同一 PC なので正確)
  - GL7000 FIFO: `:MEAS:OUTP:ACK?` で全サンプルを取得し、時刻 = t0 + 番号×dt。
    t0 は ACK? の送受信時刻から上限/下限を積み重ねて区間推定(ドリフト 100ppm 許容)。
    FIFO の準備に失敗したら Poll(ONECSV, 送受信の中点を時刻)へ自動フォールバック
  - ソースごとの残留遅延補正 `MC delay` / `Force delay` [ms] (衝撃試験で実測した値を入れる)
- 記録 CSV v2 (イベント行): 全サンプルを1回ずつ、各行はその時刻にサンプルのある
  チャンネルだけ値が入る。到着の遅いソースを 0.5s 待ってから時刻順に書く。
  先頭に `# key=value` のメタデータ(同期・校正・ターゲット)。時刻は µs まで。
  Player は v1 (一定周期で最新値を並べた旧形式、`_t` の重複を除去) も読める。
- X-Y / 統計は 2 チャンネルを共通時刻グリッド(既定 100Hz)に線形補間して計算
  (`Max gap` 0.1s を超える欠損はまたがない)
- Live 表示の遅延 `Display delay` [ms] (既定 200、CLI `--display-delay-ms`):
  時系列と X-Y は [現在 − 遅延 − Window, 現在 − 遅延] を描き、X 軸はこの区間に固定
  (Pause 中はバッファ全体 + AutoFit)。全ソースがそろった区間だけ描くので位相がずれない。
  各チャンネルの最新サンプルの遅れの最大を `lag max` として表示 (1 秒ごとにその間のピークに更新、遅延を超えるとオレンジ)。
  `Channel::snapshot(t, v, since, until)` で区間を切り出す。記録には影響しない
- 時系列プロットの Y 軸固定 (Fix Y range / Y min / Y max)
- 時系列プロットのチャンネル表示 ON/OFF (Show: チェックボックス + All/None)。
  チャンネル名で保持するので Live/Replay 間で設定が引き継がれる。非表示チャンネルは snapshot もしない。
- 力の校正 UI: `Force.N = (Force.V - V0) * k`。k [N/V] と V0 [V] を入力、Zero ボタンで
  直近 0.5 秒の Force.V 平均を V0 に設定。k=0 のときは Force.N を出さない。
  Force.V は生電圧のまま(オフセットを引かない)。
  **既定 k = 610 N/V、V0 = 0.033 V** (2026-12-09 体重校正: 55.05kg = 539.86N を CH2-3 / 2V で 2 回、
  k = 615.2 / 605.2 → 平均 610.2。立ち方で ±0.8%)。V0 は 0.0317〜0.0331V と乗り降りでも数 mV 動き、
  1V レンジのときは 0.040V だった → 計測前に無負荷で Zero を押す。データは mfa_data/2026-12-09/calib01
- ヘッドレス自動運転用 CLI 引数: `--target rb:<名前|ID>` / `--target sk:<スケルトン>:<ボーン>`
  (複数可。旧 `--track/--id/--bone` も互換) `--gl7000-channel` `--gl7000-range`
  `--gl7000-sample` `--gl7000-mode fifo|poll` `--no-exposure-time` `--mc-delay-ms`
  `--force-delay-ms` `--display-delay-ms` `--record path.csv` `--autostart` `--duration SEC`
  `--status path.json`(既定 `status.json`、`""` で無効) `--calib K` `--zero-offset V0`
  (`--serial` / `--record-hz` は廃止、警告して無視)。`--autostart` は GL7000 と NatNet が
  つながり、`--target` の解決が済んでから記録を始める。
- `status.json` に接続状況・記録状況・各チャンネル最新値・総サンプル数 (`sample_counts`)・
  GL7000 の取得方式と時刻の不確かさ・MC 遅延などを約5Hzで書き出す
  (Claude など外部プロセスから GUI の状態を確認するため)
- 衝撃試験の遅延解析 (Replay の Impact delay analysis / CLI `--impact CSV [--impact-mc CH] [--impact-force CH]`):
  力の onset (直前ベースライン + 10%×ピークの交差を線形補間) と、MC の衝突時刻
  (2階差分が最大の点の前後 3 点ずつの直線の交点) の差を衝撃ごとに出し、中央値を
  記録時の force_delay_ms に足して Live の MC/Force delay に反映できる (負なら MC 側へ回す)。
  合成データで 1kHz の力なら誤差 ~0.2ms、100Hz (10MS) だと sd ~3ms・偏り ~-3ms →
  衝撃試験は GL7000 を 1MS〜2MS で取るのが望ましい (FIFO で 1MS 動作は実機確認済み)
- **実機の衝撃試験 (2026-12-09)**: `Rigid Body 001` を CH2-3 の床反力計に落下、GL7000 1MS/2V、MC 100Hz。
  1 回目 (遅延 0): 23 回検出、force − MC の中央値 −8.35ms (sd 1.90)。2 回目 (MC delay 8.3): 11 回、
  中央値 +1.82ms (sd 1.97)。2 回分 34 回をまとめると必要な MC delay = 平均 7.65±0.38ms (中央値 7.08)。
  → **既定 MC delay = 7.5ms、Force delay = 0**。1 回ごとの sd ~2ms は MC 100Hz による。
  回ごとに ~1.8ms 違ったので、厳密にやるなら衝撃回数を増やすか MC のフレームレートを上げる。
  記録データはリポジトリ外の `C:/Users/r04i28/Documents/mfa_data/2026-12-09/` (内容は同フォルダの README.txt)
- `--gl7000-scan SEC`: 全アナログ ch を DC/指定レンジで ON にし、FIFO で SEC 秒読んで ch ごとの
  min/max/平均と 0.5s ごとのタイムラインを表示して終了 (`GL7000Source::scanChannels`)。配線確認用
- 自己テスト `MotionForceAnalyzerTests` (記録→再生往復、v1 読込、補間、衝撃遅延推定、上書き防止、CPR 解析)
- 2026-12-16 追加 (胸骨圧迫の本番準備):
  - 生データ保存: Recorder は既存ファイルを上書きせず `_2`… を付ける、親フォルダ作成、約 1 秒ごと flush、
    失敗を UI に表示、末尾に `# end_rows/end_samples_lost/end_gl7000_overflows/end_natnet_frames_dropped_total`。
    既定の記録先 `%USERPROFILE%/Documents/mfa_data/<日付>/cpr01.csv`
  - Motive Take 同時録画: 記録開始/停止で NatNet `SetRecordTakeName,<CSV名>` / `StartRecording` / `StopRecording`
    (UI チェック「Motive Take も録画」、CLI `--no-motive-record` で無効)。2026-12-16 実機で応答 0 (受理) を確認
  - `Motive.Frame` チャンネル (iFrame) を記録、iFrame の飛びを `natnet_frames_dropped` として数える
  - スケルトン全ボーン追加 (UI `Add all bones` / `--target sk:<名>:*`)。チャンネルが多いので Show / Targets は折り返し
  - メタデータに `natnet_rigid_bodies` `natnet_skeletons` `motive_take` `start_local_time` など
  - CPR analysis (Replay / CLI `--cpr`): 模型を CH2-3 の床反力計に載せ、板の剛体の位置を主成分軸に射影して d、
    4 次 zero-phase Butterworth (10Hz) 後の中心差分で v、P = F v、W = ∫P dt。F-d の回帰 (全体/圧迫中/戻り中)、
    2 次項の割合、F と d の相関最大の時間ずれ、サイクルごとの深さ・テンポ・W comp/recoil/net。
    合成データで k・ループ面積・時間ずれ (粘性で ~10ms) を再現することをテストで確認
  - 床反力計の複数 ch 同時取得: `--gl7000-channel` / UI Channel に `CH2-3=M1+,CH5-3=M2+,CH4-3=Knee,CH3-3=Foot`。
    板ごとに `Force.<label>.V/N`、`+` の板の合計を `Force.V/N` (同じ FIFO レコードなのでサンプルごとに同時刻)。
    1 ch・ラベル無しなら従来どおり `Force.V/N`。板ごとの k/V0 (UI 行、Zero は全板、`k from weight` で体重校正)、
    メタデータ `force_plates`。4 ch・FIFO 1MS で overflow 0・欠損 0・timing ±0.3ms (2026-12-16 実機)
  - `--gl7000-scan` は 70ch の設定に ~20 秒かかる。計測開始時に `=== SAMPLING STARTED ===` を出すので、
    それを見てから板を押してもらう (出る前に押すと記録されない。2026-12-16 に 3 回空振りした)
  - サイクル検出は相対ヒステリシス (谷から 0.3×p95 沈む → 山から 0.3×p95 戻る)。戻りきらない寄りかかり圧迫も数える

## 胸骨圧迫の実機計測 (2026-12-16) — データ: `C:/Users/r04i28/Documents/mfa_data/2026-12-16/` (README.txt あり)

- 床反力計 4 枚 (2×2)。救助者から見て **奥 = 模型、手前 = 膝と足**。Channel 指定:
  `CH4-3=ML+,CH5-3=MR+,CH3-3=R,CH2-3=L` (奥・左 ML / 奥・右 MR / 手前・右 R / 手前・左 L)
  各ユニットの CH1/CH2 は同じ板の水平分力らしい (CH3 が鉛直)。ユニット 1〜5 は 4ch、6・7 は 10ch (計 40ch)
- **板ごとの k [N/V]** (calib02: 62.3kg が各板の中央に立つ): **ML 990 / MR 994 / R 601 / L 614**。
  CH4-3・CH5-3 (~990) と CH2-3・CH3-3 (~600) で約 1.65 倍違う → 全板同じ k にしないこと。
  `k from weight` で R を 1021 と誤校正した (乗り切る前に押した等)。膝立ちでも R+L = 体重 −1% (位置依存なし)
- 床反力計のアンプは別電源。切れていると全 ch が平らで V0 が負側にずれる (CH2-3 が +0.040 → −0.050V)
- 模型 ≈ 134 N。足が少し床につくが、圧迫中の平均で ΔR+L / F = 0.975〜0.98 → 床への逃げは校正精度以下
- 結果 (k 補正後): ばね板は押す時 k ≈ 10.5〜10.9 N/mm (r 0.995)、戻る時 8.2〜8.6 N/mm。
  遅い押し (spring01) でも同じヒステリシス → 粘性でなく摩擦 (±50N 程度)。全体の r = 0.96〜0.975。
  深いほど k が ~15% 下がる。F が d より ~12ms 先行。cpr01: 58 回 / 110cpm / 44±5mm / W net 3.5 J/回、
  最初の 7 秒は寄りかかり (残留力 92N)、後半は深さ・力が低下。cpr02: 58 回 / 110cpm / 41±3mm / W net 3.1 J/回
- spring01 は R の k が誤り (1021) のまま記録。R の N は ×601/1021 で直す (生の V は正しい)。模型側は有効
- 瞬時には ΔR+L ≠ F (救助者の上半身の加速度)。体の使い方の解析に使える

チャンネル: `<ターゲット名>.X/Y/Z` (MC), Force.V/N (床反力)

## 既知の制約 / 今後やりたいこと (Phase 2+)

- 胸骨圧迫の評価指標(圧迫の深さ・テンポ・姿勢角度など)の算出
- 衝撃試験・力の校正・胸骨圧迫の記録 (2026-12-16、上記) は実施済み。未実施: cpr03 以降・別の被験者、
  姿勢 (関節角度) と力の関係の解析、実機での Live 表示遅延 (lag max) の確認
- spring02 (各深さで静止) は未実施。摩擦があるので静止 (押し込み/戻し) で k がどう見えるか確認したい
- NatNet: 接続 (Unicast)・フレーム受信 (100Hz)・剛体の座標取得 (時刻間隔 sd 0.08ms、静止ノイズ 0.017mm)
  は実機確認済み。カメラ稼働中も CameraMidExposureTimestamp は 0 (Motive 3.1.0 Beta 1)。
  スケルトン (Skeleton 001, 51 ボーン、Global) と複数ターゲットは 2026-12-16 に確認。Local 座標警告は未確認
- DataBus にチャンネル削除は無い。ターゲットを外してもチャンネルは残り、更新が止まるだけ

## コーディング方針

- 低遅延を最優先。受信は専用スレッド、UIをブロックしない。
- タイムスタンプは共通クロック(NowSeconds, steady_clock基準)で表す。受信時刻ではなく
  「計測された時刻」に近づける補正(露光時刻、FIFO 番号)をソース側で行う。
- 実行中のヒープ確保を避ける(リングバッファは固定長で確保済み)。

## 開発フロー

1. Claude Code でコード編集を依頼
2. Visual Studio で再ビルド(フォルダを開く方式, Ctrl+Shift+B)
   または Claude に CMake ビルドを依頼
3. 動作確認 → 良ければ git commit → push
