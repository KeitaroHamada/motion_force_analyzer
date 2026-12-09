# Motion Force Analyzer

モーションキャプチャ(OptiTrack Motive / NatNet)と床反力計(Graphtec GL7000 経由)の
データを低遅延で同期受信し、リアルタイム表示・記録・再生・相関解析を行う C++ デスクトップアプリ。

**主目的は心肺蘇生(胸骨圧迫)の動作評価**。姿勢と発揮される力の関係を定量化し、
力損失の少ない効果的な圧迫動作の指標を探る。動作と力を同期計測する汎用的な仕組みのため、
スクワットなど他の動作解析にも応用できる。

- UI: Dear ImGui + ImPlot(高FPSリアルタイムグラフ)
- ウィンドウ/GL: GLFW + OpenGL3 + glad
- Full HD / 4K 両対応(DPIスケーリング)
- スレッド分離で低遅延(NatNet受信 / GL7000受信 / 記録を別スレッド化)

---

## 機能

- **Live モード**: NatNet と GL7000 から受信し、時系列グラフに表示
  - スケルトンのボーン / 剛体を**名前で選んで複数同時に**追跡できる
    (例: 右手首・右肘・右肩・腰)。各ターゲットは `<ボーン名>.X/Y/Z` チャンネルになる
- **時刻同期**(下記「時刻同期のしくみ」参照)
  - MC: カメラ露光の中央時刻をサンプル時刻にする
  - 床反力: GL7000 の FIFO から全サンプルを番号付きで取得し、等間隔の時刻を付ける
  - ソースごとの残留遅延補正(衝撃試験などで実測した値を入力)
- **記録**: 全チャンネルの全サンプルを CSV に保存(別スレッド書き込み)
- **Replay モード**: 保存した CSV を読み込んで再生(速度調整・シーク)
- **X-Y プロット / 統計**: 任意の2チャンネルを共通時刻グリッドに線形補間して
  ヒステリシスループ・平均・標準偏差・最大最小・相関係数を表示
- **CPR メトロノーム**: 既定 110 BPM、30 拍ごとにアクセント
- **力の校正**: `Force.N = (Force.V - V0) * k`、Zero ボタンで V0 を設定

---

## 依存ライブラリ(vcpkg)

```
vcpkg install glfw3 imgui[core,glfw-binding,opengl3-binding] implot glad
```

NatNet SDK は vcpkg にないため、CMakeLists.txt の `NATNET_ROOT` を実際のパスに設定。
GL7000 SDK は `GL7000_SDK/`(gitignore 対象)に配置する。

---

## ビルド

Visual Studio で「フォルダを開く」→ CMake設定でvcpkgツールチェーンを指定 →
構成を x64 にして Ctrl+Shift+B。

またはコマンドラインで:
```bat
cmake -B build -S . -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake
cmake --build build --config Release
```

出力: `MotionForceAnalyzer.exe`(NatNet DLL / gtcusbr.dll は自動コピー)

### 自己テスト(ハードウェア不要)
記録 → 再生の往復、旧形式 CSV の読み込み、共通時刻グリッドへの補間、衝撃試験の遅延推定を検証する。
```bat
build\Release\MotionForceAnalyzerTests.exe
rem または
ctest --test-dir build -C Release
```

---

## 使い方

### Live(測定)
1. Motive 起動、トラッキング、Streaming ON(Local Interface `127.0.0.1`。Transmission Type は
   Multicast / Unicast どちらでもよい: アプリが Multicast → Unicast の順に試す)
   - **Skeleton Coordinates は Global にする**(Local だと手首などが親ボーン基準の座標になる。
     Local らしいと検出した場合はアプリが警告を出す)
2. GL7000 を USB 接続
3. アプリ起動 → Live モードで:
   - GL7000: Channel(例 `CH2-3`)/ Range / Sample を確認し、Mode は `FIFO` のまま Connect GL7000
   - Connect NatNet → アセット(スケルトン / 剛体)とボーンをコンボで選んで **Add target**。
     必要なボーンの数だけ繰り返す
   - Sync: 衝撃試験で求めた残留遅延があれば `MC delay` / `Force delay` に入力
4. 時系列グラフに `<ボーン名>.X/Y/Z` と `Force.V`(校正済みなら `Force.N`)が表示される
   - 表示は `Display delay`(既定 200 ms)だけ遅らせ、「現在 − 遅延」までを描く。
     ソースごとに届くまでの遅れが違う(GL7000 FIFO はまとめて届く)ので、全チャンネルが
     そろった区間だけを描き、力と MC の位相や X-Y の対応をずらさないため。
     横の `lag max` (最新サンプルの遅れの最大)が遅延を超えるとオレンジになるので、
     その場合は `Display delay` を大きくする。記録には影響しない
5. 記録: CSV Path を決めて Start Rec → 終了で Stop Rec
   (記録中はターゲットと同期設定を変更できない)

### Replay(再生)
1. Replay モード → Load CSV → Play
2. Speed / Seek で操作。「Recording conditions」で記録時の同期・校正条件を確認できる
3. X ch / Y ch を選んで相関を観察(Sync Hz / Max gap で補間条件を変更可)

### 衝撃試験による残留遅延の測定

**いつやるか**: 毎回の計測ではなく、装置構成が決まったときに 1 回やる校正。
- 本番(被験者計測)の前に 1 回測り、`MC delay` / `Force delay` に入れてから計測する
- 次を変えたらやり直す: GL7000 のサンプル間隔・レンジ・フィルタ / Motive のカメラ
  フレームレート・露光・フィルタ等の処理設定 / PC・ケーブル・アンプなど機材の組み合わせ
- (任意) 実験日の最初に数回叩き、値が大きく変わっていないか確認する

**事前確認**: GL7000 が 1MS〜2MS で FIFO 取得できるか。2026-12-09 に実機 (fw 2.20、1ch) で
1MS / 2MS とも 15 秒間 FIFO のまま・overflow 0・欠損 0 を確認済み。構成を変えたら `status.json` の
`gl7000_mode` が `fifo` のままで、`gl7000_overflows` が増えず、`sample_counts` の Force が
サンプル間隔どおりに増えるかを見る。Poll にフォールバックする場合はサンプル間隔を粗くして再確認する。

**手順**:
1. 当てる物(マーカーを付けた剛体)を Add target し、Force は FIFO で接続する。
   **Sample は 1MS〜2MS など細かくする**のが望ましい(10MS だと力の立ち上がり時刻に
   サンプル間隔程度の誤差が乗り、1回ごとのばらつきが数 ms になる)
2. 記録しながら、剛体を床反力計に**真上から落とす / 当てて止める**動作を数秒おきに 5〜10 回行う
   (0.3 s 以内の連続した衝撃は跳ね返りとして 1 回にまとめる)
3. Replay で読み込み → **Impact delay analysis** を開き、`MC (vertical)` に剛体の鉛直座標
   (Motive 既定では `<剛体名>.Y`)、`Force` に `Force.N` / `Force.V` を選んで **Analyze**
4. 衝撃ごとの `delay = 力の立ち上がり − MC の衝突時刻` と中央値・平均・標準偏差が出る。
   時系列には検出時刻が縦線で表示される(`Marks`)
5. **Apply to Live sync** で、記録時の設定に中央値を足した値を Live の `MC delay` / `Force delay`
   に反映する(以後の記録に効く。値は控えておき、次回起動時は `--mc-delay-ms` などで指定)

CLI でも同じ解析ができる(GUI は開かず JSON を標準出力に出して終了):
```bat
MotionForceAnalyzer.exe --impact impact01.csv --impact-mc Hammer.Y --impact-force Force.V
```

記録から CLI で行う例(剛体名 `Hammer`、30 秒間、1MS の FIFO):
```bat
MotionForceAnalyzer.exe --target rb:Hammer --gl7000-mode fifo --gl7000-sample 1MS ^
  --record impact01.csv --autostart --duration 30
MotionForceAnalyzer.exe --impact impact01.csv --impact-mc Hammer.Y --impact-force Force.V
```
出力の中央値を、次回以降の起動時に `--mc-delay-ms` / `--force-delay-ms` で渡す
(中央値が正なら `--force-delay-ms` に足す。負なら `--mc-delay-ms` に回す)。

### ヘッドレス自動運転(CLI)
```bat
MotionForceAnalyzer.exe --autostart --duration 60 --record trial01.csv ^
    --target sk:Skeleton:RHand --target sk:Skeleton:RForeArm --target rb:Manikin
```

| 引数 | 内容 |
|---|---|
| `--target SPEC` | 追跡ターゲット(複数可)。`rb:<剛体名\|ID>` / `sk:<スケルトン名\|ID>:<ボーン名\|ID>`(`@N` で配列 index) |
| `--track` `--id` `--bone` | 旧形式(1ターゲット)。`--target` に変換される |
| `--gl7000-channel` `--gl7000-range` `--gl7000-sample` | GL7000 設定(既定 `CH2-3` / `2V` / `10MS`) |
| `--gl7000-mode fifo\|poll` | GL7000 の取得方式(既定 fifo) |
| `--gl7000-scan SEC` | 配線確認: 全アナログチャンネルを ON にして SEC 秒読み、振れ幅の大きい順とタイムラインを表示して終了 |
| `--no-exposure-time` | MC を受信時刻で記録する(露光時刻補正を無効化) |
| `--mc-delay-ms` `--force-delay-ms` | 残留遅延補正 [ms](既定 MC 7.5 / Force 0。2026-12-09 の衝撃試験の結果) |
| `--display-delay-ms MS` | Live 表示の遅延 [ms](既定 200。表示のみで記録には影響しない) |
| `--calib K` `--zero-offset V0` | 力の校正 |
| `--record path.csv` `--autostart` `--duration SEC` | 記録の自動開始と自動終了 |
| `--status path.json` | 状態ファイル(既定 `status.json`、`""` で無効) |
| `--impact CSV` `--impact-mc NAME` `--impact-force NAME` | 衝撃試験の CSV を解析して JSON を出力し終了(既定: 最初の `*.Y` と `Force.N`→`Force.V`) |

---

## 実機テスト手順

単体確認 → 組み合わせ → 衝撃試験 → 胸骨圧迫の試し記録 の順に進める。所要 1〜2 時間。
状態は GUI のほか `status.json`(約 5Hz で更新)でも確認できる。

### 0. 事前準備
1. `git pull` → ビルド → `MotionForceAnalyzerTests` が `ALL PASSED` になること
2. 配線: 床反力計 → GL7000 **Analog Unit2 CH3 (`CH2-3`)**、GL7000 → PC (USB)。Motive は同じ PC で起動
3. 用意するもの: 衝撃試験用の「当てる物」(硬い棒・ブロックにマーカー 3 個以上、Motive で剛体登録)、
   校正用の既知の重り(あれば)

### 1. GL7000 単体
1. Live モード → `Channel=CH2-3` / `Range=2V` / `Sample=10MS` / `Mode=FIFO` → **Connect GL7000**
   - `GL7000 が見つかりません` → USB のほか、**GL-Connection など他のソフトが GL7000 を開いていないか**
     (同時に 1 つのソフトしか開けない)
   - 押しても `Force.V` が動かない → 床反力計のケーブルが GL7000 に挿さっているか。どのチャンネルに
     つながっているか分からなければ `MotionForceAnalyzer.exe --gl7000-scan 90` を実行し、その間に
     床反力計ごとに押す回数を変えて押す(1 枚目 1 回、2 枚目 2 回…)と、動いたチャンネルとタイムラインが出る
2. 確認:
   - `GL7000: OK [FIFO]` (`[Poll]` なら FIFO 準備に失敗してフォールバックしている)
   - `timing ±x ms` が 0.5 ms 前後、`overflow` が出ない
   - 無負荷で `Force.V` がほぼ 0 V、手で押すと上がる(最大約 0.6 V)
3. 細かいサンプル間隔: Disconnect → `Sample` を `2MS` / `1MS` にして 30 秒ほど流し、`[FIFO]` のまま
   `overflow` が出ないこと(2026-12-09 に 1MS / 2MS とも確認済み)

### 2. Motive / NatNet 単体
1. Motive: Streaming ON、Local Interface `127.0.0.1`、Rigid Bodies / Skeletons の配信 ON、
   **Skeleton Coordinates = Global**。カメラが Live で動いていること
2. **Connect NatNet** → `NatNet: OK [multicast]` か `[unicast]`。失敗時は赤字のエラーを確認
3. アセット・ボーンを選んで **Add target**。確認:
   - `<名前>.X/Y/Z` が出て、物を動かすと値が変わる(トラッキングされていないとサンプルが来ない)
   - Local 座標の警告が出ない
   - `MC latency x ms (mid-exposure)` が出る。`(camera recv)` なら Motive が露光中央時刻を
     送っていないので、カメラデータ受信時刻で代用している(衝撃試験の MC delay で補正される)
   - 物を持ち上げると `.Y` が増える(Motive 既定は Y が上)

### 3. 力の校正
既定値は `k = 610 N/V`、`V0 = 0.033 V`(2026-12-09 に CH2-3 / 2V レンジで体重 55.05 kg を使って校正)。
**V0 は日やレンジで数 mV 変わるので、計測のたびに無負荷で Zero を押す**。k を測り直すときは:
1. 無負荷で **Zero**(直近 0.5 秒の平均が `V0` に入る)
2. 既知の重さ(体重計で量った人が手すり等に触らず静止して立つ、など)を載せ、
   `k = 重さ[kg] × 9.80665 / (Force.V − V0)` を `k [N/V]` に入れる → `Force.N` が出る。
   乗り降りを 2 回以上して平均する
3. `k` と `V0` を控える(次回は `--calib` / `--zero-offset`、または既定値を更新)

### 4. 表示遅延
1. GL7000 (10MS) と NatNet を両方つなぐ
2. `Display delay` 横の `lag max` がオレンジにならないこと(200 ms で足りるか)と、どのチャンネルが
   最大かを見る。GL7000 を 1MS / 2MS にしたときも見る
3. マーカー付きの物で床反力計を軽く叩き、力の立ち上がりと MC の `.Y` の変化が時系列上でそろって見えるか

### 5. 衝撃試験(遅延の校正)
上の「衝撃試験による残留遅延の測定」の手順で行う。要点:
1. `Sample=1MS`、`MC delay` / `Force delay` は 0、当てる物の剛体を Add target
2. 記録しながら、数秒おきに 10〜20 回、床反力計に真上から落とす / 当てて止める
3. Replay → Impact delay analysis → Analyze。`n` が叩いた回数とほぼ同じ、`sd` が 1〜2 ms 以下、
   `Marks` の縦線が衝撃の位置に出ていること
4. **Apply to Live sync** → `MC delay` / `Force delay` を控える
5. (検証) 遅延を入れた状態でもう一度記録・解析し、中央値が ≈ 0 ms になれば OK

### 6. 胸骨圧迫の試し記録
1. 計測条件どおりに床反力計と圧迫対象を設置。手首・肘・肩など見たいボーンを Add target
2. 本番の `Sample`、手順 3 の校正値、手順 5 の遅延を入れる
3. **Start Metronome** (110 BPM) → **Start Rec** で 30 秒ほど圧迫 → **Stop Rec**
4. Live / Replay で X-Y(手の `.Y` と `Force.N`)が毎回似たループを描くか確認

### 記録しておくこと
- GL7000: FIFO で動いた最小のサンプル間隔、`timing ±`、`overflow`
- `lag max`(10MS と最小間隔で)、MC latency とその種類 (`mid-exposure` / `camera recv`)
- 衝撃試験の中央値・`sd`、反映した `MC delay` / `Force delay`
- `k`、`V0`
- 記録した CSV と、不具合時の `status.json`・エラーメッセージ

---

## 時刻同期のしくみ

すべてのサンプルはアプリ起動時を 0 とする共通クロック(steady_clock)の時刻を持つ。
「PC が受け取った時刻」ではなく「**実際に計測された時刻**」に近づけるため、ソースごとに補正する。

| ソース | サンプル時刻 | 残る誤差 |
|---|---|---|
| NatNet | 受信時刻 − `SecondsSinceHostTimestamp(CameraMidExposureTimestamp)` = カメラ露光の中央時刻。Motive と同一 PC なので QPC で正確に換算できる。露光時刻が 0 で届く場合(Motive 3.1.0 Beta 1 で確認)は `CameraDataReceivedTimestamp` で代用 | ほぼ一定の残留遅延のみ(代用時は露光〜カメラデータ受信の数 ms も含む → 衝撃試験で補正) |
| GL7000 (FIFO) | `t0 + サンプル番号 × サンプル間隔`。`t0` は `:MEAS:OUTP:ACK?` の送受信時刻から得られる上限/下限を積み重ねて区間推定 | 約 ±0.5 ms(実機で確認)+ 本体内部の一定遅延 |
| GL7000 (Poll) | 問い合わせの送信〜受信の中点 | サンプル間隔ぶん(10 ms)+ 取りこぼし/重複 |

一定の残留遅延は、剛体を床反力計に当てる衝撃試験で「MC の衝突時刻」と「力の立ち上がり」の
時刻差から求め、`MC delay` / `Force delay` に入力する(Replay の Impact delay analysis で自動計算できる)。
MC の衝突時刻は、加速度(位置の2階差分)が最大の点の前後それぞれに直線を当てはめた交点とする
(落下直線と停止/跳ね返り直線の交点。MC のサンプル間隔より細かく求まる)。

X-Y / 統計では、2チャンネルが重なる区間に等間隔グリッド(既定 100 Hz)を張って線形補間した値を使う。
`Max gap`(既定 0.1 s)より長い欠損はまたがない。

---

## CSV 形式 (v2)

```
# MotionForceAnalyzer CSV v2: each row holds only the channels sampled at time_s ...
# mc_exposure_time=1
# force_delay_ms=0.000000
# ...(同期・校正・ターゲットの条件)
time_s,RHand.X,RHand.X_t,RHand.Y,RHand.Y_t,...,Force.V,Force.V_t,Force.N,Force.N_t
12.345678,0.1234,12.345678,1.0234,12.345678,...,,,,
12.347000,,,,,...,0.0521,12.347000,10.42,12.347000
```

- 各行 = ある時刻 `time_s` に取得されたサンプル。その時刻にサンプルがあるチャンネルだけ値が入り、
  他は空欄(MC の1フレーム、GL7000 の1サンプルがそれぞれ1行になる)
- 全サンプルを1回ずつ記録する(旧 v1 形式は一定周期で最新値を並べていたため、取りこぼしと重複があった)
- 時刻は µs まで記録
- `<name>_t` 列は `time_s` と同じ値(v1 との互換用)
- pandas なら `pd.read_csv(path, comment='#')`。チャンネルごとに `dropna` して使う
- Replay は v1 形式の CSV も読める

---

## チャンネル一覧(自動登録)

| チャンネル | 内容 |
|---|---|
| `<ターゲット名>.X/Y/Z` | 追加したボーン/剛体の座標 [m](ボーン名、剛体名。スケルトンが複数あれば `<スケルトン名>.<ボーン名>`) |
| Force.V | 電圧 [V] |
| Force.N | 力 [N](校正係数設定時のみ) |
