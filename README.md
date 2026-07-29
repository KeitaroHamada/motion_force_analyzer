# Motion Force Analyzer

モーションキャプチャ(NatNet)と床反力計(Arduino)のデータを低遅延で受信し、
リアルタイム表示・記録・再生・相関解析を行う C++ デスクトップアプリ。

**主目的は心肺蘇生(胸骨圧迫)の動作評価**。姿勢と発揮される力の関係を定量化し、
力損失の少ない効果的な圧迫動作の指標を探る。動作と力を同期計測する汎用的な仕組みのため、
スクワットなど他の動作解析にも応用できる。

- UI: Dear ImGui + ImPlot(高FPSリアルタイムグラフ)
- ウィンドウ/GL: GLFW + OpenGL3 + glad
- Full HD / 4K 両対応(DPIスケーリング)
- スレッド分離で低遅延(NatNet受信 / Serial受信 / 記録を別スレッド化)

---

## 機能

- **Live モード**: NatNet と Serial から受信し、時系列グラフに表示
  - NatNet は Skeleton(ボーン指定)/ Rigid Body(ID指定)を切替可能
- **記録**: 全チャンネルをワイド形式 CSV に保存(別スレッド書き込み)
- **Replay モード**: 保存した CSV を読み込んで再生(速度調整・シーク)
- **X-Y プロット**: 任意の2チャンネルの相関(ヒステリシスループ)
- **統計**: 平均・標準偏差・最大最小・相関係数

---

## 依存ライブラリ(vcpkg)

```
vcpkg install glfw3 imgui[core,glfw-binding,opengl3-binding] implot glad
```

NatNet SDK は vcpkg にないため、CMakeLists.txt の `NATNET_ROOT` を実際のパスに設定。
ライブラリ名 / DLL名 は環境により異なるため、リンクエラー時は CMake キャッシュで
`NATNET_LIB_NAME` / `NATNET_DLL_NAME` を変更する
(例: `NatNetLibClient.lib` / `NatNetML.dll`)。

---

## ビルド

Visual Studio で「フォルダを開く」→ CMake設定でvcpkgツールチェーンを指定 →
構成を x64 にして Ctrl+Shift+B。

またはコマンドラインで:
```bat
cmake -B build -S . -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake
cmake --build build --config Release
```

出力: `MotionForceAnalyzer.exe`(NatNet DLL は自動コピー)

---

## 使い方

### Live(測定)
1. Motive 起動、トラッキング、Streaming ON(Multicast, 127.0.0.1、Skeleton/RigidBody を配信)
2. Arduino に `arduino_force_plate_read.ino` を書き込み、USB 接続
   (Arduino IDE のシリアルモニタは閉じる)
3. アプリ起動 → Live モードで:
   - COM Port を入力 → Connect Serial
   - Track で Skeleton / Rigid Body を選択、ID/Bone を設定 → Connect NatNet
   - "Motive assets layout" を開いて対象の ID / bone を確認
4. 時系列グラフに Target.Y と Force.V が表示される
5. 記録: CSV Path を決めて Start Rec → 終了で Stop Rec

### Replay(再生)
1. Replay モード → Load CSV → Play
2. Speed / Seek で操作
3. X ch / Y ch を選んで相関を観察

---

## チャンネル一覧(自動登録)

| チャンネル | 内容 |
|---|---|
| Target.X / Target.Y / Target.Z | 対象ボーン/剛体の座標 [m] |
| Force.raw | ADC 生値 (0..4095) |
| Force.V | 電圧 [V] |
| Force.N | 力 [N](校正係数設定時のみ) |
