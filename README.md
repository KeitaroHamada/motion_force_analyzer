# Squat Analyzer Viewer

Motive(NatNet)と Arduino(床反力計)からのデータを低遅延で受信し、
リアルタイム表示・記録・再生・相関解析を行う C++ デスクトップアプリ。

- UI: Dear ImGui + ImPlot(高FPSリアルタイムグラフ)
- ウィンドウ: GLFW + OpenGL3
- Full HD / 4K 両対応(DPIスケーリング)
- スレッド分離で低遅延(NatNet受信 / Serial受信 / 記録を別スレッド化)

---

## 機能

- **Live モード**: NatNet と Serial から受信し、時系列グラフに表示
- **記録**: 全チャンネルをワイド形式 CSV に保存(別スレッド書き込み)
- **Replay モード**: 保存した CSV を読み込んで再生(速度調整・シーク)
- **X-Y プロット**: 任意の2チャンネルの相関(ヒステリシスループ)
- **統計**: 平均・標準偏差・最大最小・相関係数

---

## 依存ライブラリ(vcpkg)

```
vcpkg install glfw3 imgui[core,glfw-binding,opengl3-binding] implot glad
```

- `glad`: OpenGL 関数ローダ。main.cpp は glad を使用。
  - もし vcpkg の imgui バインディングが別のローダ(gl3w 等)を前提にしている場合は、
    main.cpp の `#include <glad/glad.h>` と `gladLoadGLLoader(...)` を
    そのローダに合わせて置き換える。

- NatNet SDK は vcpkg にないため、CMakeLists.txt の `NATNET_ROOT` を実際のパスに設定:
  ```
  C:/Users/r04i28/Documents/NatNet_SDK_4.4_windows/NatNetSDK
  ```
  ライブラリ名は環境に合わせて `NatNetLib.lib` / `NatNetLibClient.lib` を確認。

---

## ビルド手順

```bat
:: プロジェクトルートで
cmake -B build -S . -DCMAKE_TOOLCHAIN_FILE=C:/path/to/vcpkg/scripts/buildsystems/vcpkg.cmake

cmake --build build --config Release
```

出力: `build/Release/SquatViewer.exe`
`NatNetLib.dll` は POST_BUILD で自動コピーされる。

---

## 使い方

### Live(測定)
1. Motive を起動、Skeleton をトラッキング、Streaming ON(Multicast, 127.0.0.1)
2. Arduino に `arduino_force_plate_read.ino` を書き込み、USB 接続
   (Arduino IDE のシリアルモニタは閉じる)
3. SquatViewer.exe 起動
4. **Live** モードで:
   - COM Port を入力(例 COM7)→ **Connect Serial**
   - **Connect NatNet**
   - Bone Index を確認(Hip は通常 0。Skeleton bone layout を開いて確認)
5. 時系列グラフに Hip.Y と Force.V が表示される
6. 記録するなら CSV Path を決めて **● Start Rec** → 終了で **■ Stop Rec**

### Replay(再生)
1. **Replay** モードに切替
2. Load CSV にファイルパスを入れて **Load**
3. **Play** で再生、Speed / Seek で操作
4. X-Y プロットのチャンネルを選んで相関を観察

### X-Y 相関
- 右側の "X ch" / "Y ch" で任意チャンネルを選択
- スクワットのヒステリシスループが描かれる
- 下に相関係数 r が表示される

---

## チャンネル一覧(自動登録)

| チャンネル | 内容 |
|---|---|
| Hip.X / Hip.Y / Hip.Z | 対象ボーンの座標 [m] |
| Force.raw | ADC 生値 (0..4095) |
| Force.V | 電圧 [V] |
| Force.N | 力 [N](校正係数設定時のみ) |

将来チャンネルを増やすには、`NatNetSource` / `SerialSource` で
`bus_.addChannel("名前")` を追加し、`push` するだけ。
UI 側は自動的に全チャンネルを列挙する。

---

## 注意点 / 既知の制約

- **X-Y の時刻同期**: 現状は2チャンネルの「点数を揃えるだけ」の素朴なペアリング。
  厳密な同期には時刻補間が必要(Phase 2 で追加予定)。
- Serial の受信時刻はスレッド側で `NowSeconds()` を打つため、
  USB バッファリングによる数ms のジッタは残る。
- NatNet と Serial の時刻はどちらも同一 `steady_clock` 基準なので、
  同一時間軸で比較可能。

---

## 今後の拡張(Phase 2 / 3)

- 時刻補間による厳密な XY 同期
- チャンネル表示 ON/OFF チェックボックス
- グラフのズーム/パン(ImPlot 標準機能で既に可能)
- スクリーンショット / 動画エクスポート
- 力への校正係数入力 UI
- 複数ボーン(膝・頭)の同時取得
