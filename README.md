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
- **力の校正**: `Force.N = (Force.V - V0) * k`、Zero ボタンで V0 を設定。床反力計を複数枚つなぐと板ごとに k / V0 を持ち、
  `k from weight` で体重から k を求められる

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

### 胸骨圧迫: ばね板の線形性・速度・パワー・仕事 (CPR analysis)

模型の胸 (ばねで沈む板) に剛体を付け、模型ごと床反力計に載せた記録を解析する。
Replay → Load → **CPR analysis** → `Plate (rigid body)` と `Force` を選んで **Analyze**。

| 量 | 求め方 |
|---|---|
| 変位 d [mm] | 板の剛体の位置を圧迫軸に射影。軸は既定で軌跡の主成分 (`Vertical axis` で鉛直に固定)、原点は力がほぼ 0 の間の中央値。圧迫方向が正 |
| 速度 v [m/s] | d を 4 次 zero-phase Butterworth (既定 10 Hz) で平滑化して中心差分 |
| パワー P [W] | P = F v (F も同じフィルタを通して位相をそろえる)。手 → 板 が正 |
| 仕事 W [J] | ∫P dt。1 回ごとに圧迫相 (W comp, 正) と戻り相 (W recoil, 負)、その和 = F-d ループの面積 (板で失われた分) |
| 線形性 | 接触中 (F > 5% ピーク) の d, F (平滑化なし) に F = k d + b を当てはめ: k [N/mm]、r、R²、残差。圧迫中/戻り中を分けた k、2 次項の割合、最大残差 %FS、F と d の相関が最大になる時間ずれ |

- 解析は 2 チャンネルを共通グリッド (既定 200 Hz) に補間して行う。0.05 s を超える欠損 (板のマーカーが隠れた等) はまたがない
- **Export** で `<CSV名>_cpr_series.csv` (t, d, v, F, P, W)、`_cpr_cycles.csv` (1 回ごと)、`_cpr_summary.json` を
  書く。元の CSV は変更しない
- CLI: `MotionForceAnalyzer.exe --cpr cpr01.csv [--cpr-plate ChestPlate] [--cpr-force Force.N] [--cpr-cutoff 10] [--cpr-axis y]`
- 線形性の読み方: 純粋なばね + 同期が正確なら r ≈ 1、圧迫中と戻り中の k が同じ、ループ面積 ≈ 0、時間ずれ ≈ 0。
  粘性・摩擦があると力が変位より先行し、ループが開いて r が下がる (合成データで c = 100 N·s/m だと r = 0.990)。
  r だけでなく、ゆっくり押した試行の k と、圧迫中/戻り中の k の差も合わせて判断する
- F は模型全体の下の床反力 (鉛直) なので、板の慣性 (板 0.5kg・加速度 ~3m/s² で ~1.5N) と模型の他部分の動きを含む
- 仕事は「手が板 (模型) にした仕事」。救助者が体全体で使ったエネルギーではない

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
| `--gl7000-channel` `--gl7000-range` `--gl7000-sample` | GL7000 設定(既定 `CH2-3` / `2V` / `10MS`)。複数枚は `CH2-3=M1+,CH5-3=M2+,CH4-3=Knee,CH3-3=Foot` (板ごとに `Force.<ラベル>.V/N`、`+` の板の合計が `Force.V/N`。`--calib` / `--zero-offset` は全部の板に同じ値) |
| `--gl7000-mode fifo\|poll` | GL7000 の取得方式(既定 fifo) |
| `--gl7000-scan SEC` | 配線確認: 全アナログチャンネルを ON にして SEC 秒読み、振れ幅の大きい順とタイムラインを表示して終了 |
| `--no-exposure-time` | MC を受信時刻で記録する(露光時刻補正を無効化) |
| `--mc-delay-ms` `--force-delay-ms` | 残留遅延補正 [ms](既定 MC 7.5 / Force 0。2026-12-09 の衝撃試験の結果) |
| `--display-delay-ms MS` | Live 表示の遅延 [ms](既定 200。表示のみで記録には影響しない) |
| `--calib K` `--zero-offset V0` | 力の校正 |
| `--record path.csv` `--autostart` `--duration SEC` | 記録の自動開始と自動終了 |
| `--status path.json` | 状態ファイル(既定 `status.json`、`""` で無効) |
| `--impact CSV` `--impact-mc NAME` `--impact-force NAME` | 衝撃試験の CSV を解析して JSON を出力し終了(既定: 最初の `*.Y` と `Force.N`→`Force.V`) |
| `--cpr CSV` `--cpr-plate NAME` `--cpr-force NAME` `--cpr-cutoff HZ` `--cpr-axis pca\|y` | 胸骨圧迫 (ばね板) の CSV を解析し、JSON を出力 + `_cpr_*.csv/json` を書いて終了(既定: 記録時の最初の剛体と Force.N) |
| `--plate-k ML=990,MR=994,R=601,L=614` `--weight-kg M` | 板ごとの k [N/V] と、体重校正 (k from weight) の体重の初期値。V0 は起動後に Zero で入れる |
| `--no-motive-record` | 記録開始/停止時に Motive へ Take 録画のコマンドを送らない |
| `--target sk:<スケルトン>:*` | スケルトンの全ボーンを追加 |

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

### 6. 胸骨圧迫 (スーツ + ばね板の模型)

**設置**
- 床反力計 4 枚: **模型を 2 枚** (模型の脚がどちらかの板からはみ出さないように)、救助者の **膝を 1 枚、足 (つま先) を 1 枚**。
  救助者の体のどこも模型の板に触れないこと (触れると圧迫力に体重が混ざる)。模型の 2 枚の合計 = 手が模型に加える力
- 板と GL7000 の ch の対応を確かめる: GL-Connection を閉じて
  `MotionForceAnalyzer.exe --gl7000-scan 20 --gl7000-range 2V` を実行し、表示中に板を 1 枚ずつ順番に押す。
  タイムラインで動いた ch がその板 。**`=== SAMPLING STARTED ===` が出てから押す** (設定に ~20 秒かかる)。
   2026-12-16: 奥・左 CH4-3 / 奥・右 CH5-3 / 手前・右 CH3-3 / 手前・左 CH2-3。全部平らならアンプの電源を確認
- 4 枚の k は違う (2026-12-16: CH4-3 990 / CH5-3 994 / CH3-3 601 / CH2-3 614 N/V)。**毎回の実験の最初に板ごとに体重校正**する (下の「アプリ」4)
- 板に剛体用マーカーを 3〜4 個 (非対称)。**手で隠れない板の縁**に、手首マーカーから数 cm 以上離して付ける。
  Motive で板が無負荷の状態で剛体を作り、名前を付ける (例 `ChestPlate`)
- スーツ (39 マーカー) のスケルトンを作る。Streaming: Rigid Bodies / Skeletons を ON、
  **Skeleton Coordinates = Global**、Local Interface = 127.0.0.1
- MC は衝撃試験と同じ 100 Hz のまま (変えるなら衝撃試験をやり直す)

**アプリ**
1. GL7000: Channel に 4 枚を書く。例 (ch は scan の結果に合わせる):
   `CH4-3=ML+,CH5-3=MR+,CH3-3=R,CH2-3=L` (2026-12-16 の配置: 救助者から見て奥 = 模型、手前 = 膝と足)
   (`ラベル+` が模型の板。その合計が `Force.N`、板ごとは `Force.M1.N` `Force.Knee.N` …)。
   `2V` / **`1MS`** (衝撃試験で遅延を測ったのと同じ条件) / FIFO → Connect。
   4 ch でも `overflow` が出ず `timing ±` が 1 ms 以下であることを 10 秒ほど見る (出たら `2MS`)
2. NatNet → Connect → `ChestPlate` を Add target、スケルトンを選んで **Add all bones**
   (全ボーンを生データとして記録。グラフでは非表示で追加される)
3. Sync: `MC delay 7.5` / `Force delay 0` (既定値)
4. **板ごとの校正** (各板の行に k / V0 / 最新値が出る)
   1. 模型を載せ、誰も板に乗っていない状態で **Zero** (全部の板の V0 が入る)
   2. 体重 (kg) を入れ、板を選び、その板 1 枚だけに静かに立って **k from weight** (直近 2 秒から k を計算)。
      降りて (必要なら Zero し直し) 次の板へ。模型の板は模型を下ろしてから行うか、
      模型を載せたまま Zero → 模型ごと板に乗って測る (V0 が模型込みなので差は体重だけになる)
   3. もう一度 **Zero** (模型を載せ、誰も乗っていない状態)。`Force.N` ≈ 0 N、模型を手で押すと増え、
      **膝 + 足の合計がその分だけ減る**ことを確認 (救助者が膝・足の板に乗った状態で)
5. CSV Path を試行ごとの名前にする (例 `.../mfa_data/2026-12-16/spring01.csv`)。
   同名があれば `_2` などが付き、**上書きはされない**。`Motive Take も録画` を ON
   (Take 名 = CSV 名で Motive にも生データが残る。CSV の `Motive.Frame` 列が Take のフレーム番号)

**試行** (どれも最初と最後に 5 秒、手を離して静止 → 原点とゼロ点のずれの確認に使う)
- `spring01`: ばねの確認。ゆっくり (3 秒かけて) 最大まで押して戻す × 5 回、
  さらに 10/20/30/40/50 mm 付近で 2 秒ずつ止める (粘性の影響が無いばね特性)
- `cpr01`〜`cpr03`: メトロノーム 110 BPM で 30 秒連続圧迫。試行間は休憩

**毎試行の後に確認**
1. Stop Rec の表示 `保存しました: ... (lost 0)` と `Motive Take ...: sent`
   (失敗と出たら Motive で手動録画する)
2. Replay → Load (保存したパスが入っている) → CPR analysis → Analyze → Export
3. `Axis tilt` が小さい (板がまっすぐ沈んでいる)、cycles が圧迫回数と合う、depth と rate が妥当、
   k が spring01 と cpr で大きく違わない
4. `status.json` の `natnet_frames_dropped` と `gl7000_overflows` が 0 のまま
   (CSV 末尾の `# end_...` 行にも記録される)

**終わったら** 日付フォルダ (CSV + `_cpr_*`) と Motive のセッションフォルダ (Take) を
USB / クラウドにコピーしておく

### 記録しておくこと
- 模型の型番・ばね、板のマーカー配置、被験者 (身長・体重)、試行ごとの内容
- GL7000: FIFO で動いた最小のサンプル間隔、`timing ±`、`overflow`
- `lag max`(10MS と最小間隔で)、MC latency とその種類 (`mid-exposure` / `camera recv`)
- 衝撃試験の中央値・`sd`、反映した `MC delay` / `Force delay`
- 板ごとの `k`、`V0` (CSV の `# force_plates=` にも残る)、板と ch の対応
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
- 末尾に `# end_rows=` `# end_samples_lost=` `# end_gl7000_overflows=` `# end_natnet_frames_dropped_total=` など
  記録の完全性の情報を書く (dropped は起動以降の累計)
- 既存ファイルは上書きしない (同名なら `_2`, `_3` … を付ける)。約 1 秒ごとにディスクへ書き出す
- pandas なら `pd.read_csv(path, comment='#')`。チャンネルごとに `dropna` して使う
- Replay は v1 形式の CSV も読める

---

## チャンネル一覧(自動登録)

| チャンネル | 内容 |
|---|---|
| `<ターゲット名>.X/Y/Z` | 追加したボーン/剛体の座標 [m](ボーン名、剛体名。スケルトンが複数あれば `<スケルトン名>.<ボーン名>`) |
| `Motive.Frame` | Motive のフレーム番号 (MC の各フレーム。Take との突き合わせ用。グラフでは既定で非表示) |
| Force.V | 電圧 [V] |
| Force.N | 力 [N](校正係数設定時のみ) |
