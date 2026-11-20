# CLAUDE.md — プロジェクト引き継ぎメモ

このファイルは Claude Code が起動時に自動で読み込む、プロジェクトの背景・状況の共有用ドキュメント。
プロジェクトのルートに置くこと。

## プロジェクト概要

**モーションキャプチャと床反力計を用いた動作解析システムの構築**(卒業研究 / 伊藤研 / 濱田圭太朗）。

本研究は**心肺蘇生(胸骨圧迫)の動作評価**を主目的とする。光学式モーションキャプチャ
(OptiTrack + Motive)で取得した身体座標と、床反力計の出力を同一PC上で低遅延に受信し、
リアルタイム表示・記録・再生・相関解析を行うC++デスクトップアプリ
`MotionForceAnalyzer` を開発している。

胸骨圧迫では、姿勢と発揮される力の関係を定量的に評価することで、力損失の少ない効果的な
圧迫動作の指標を明らかにすることを狙う。本ツールは動作と力を同期計測する汎用的な仕組みで
あるため、スクワットなど他の動作解析にも応用できる。動作確認・検証も胸骨圧迫を用いて行う。

## システム構成

```
[被験者] --胸骨圧迫--> [光学式MC: OptiTrack/Motive] --NatNet(UDP,localhost)--> [PC]
[被験者] --荷重-------> [床反力計] --アナログ電圧--> [Arduino GIGA R1: ADC] --シリアル(USB)--> [PC]
                                     └-アナログ電圧--> [Graphtec GL7000: アンプ] --USB(gtcusbr.dll)--> [PC]  (どちらかを選択)
[PC]: 自作アプリ MotionForceAnalyzer (C++ / Dear ImGui + ImPlot)
      リアルタイム表示 / 記録(CSV) / 再生 / 相関解析
```

## 技術スタック

- 言語: C++17
- UI: Dear ImGui + ImPlot
- ウィンドウ/GL: GLFW + OpenGL3 + glad
- モーキャプ受信: NatNet SDK 4.x (C++)
- シリアル: Windows API (CreateFile/ReadFile)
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
├ arduino/
│  └ arduino_force_plate_read.ino   床反力計→PC送信スケッチ (GIGA, A0でADC)
└ src/
   ├ main.cpp             UI本体 (ImGui+ImPlot)。ウィンドウ名 "Motion Force Analyzer"
   ├ DataBus.h/.cpp       中央データストア (チャンネルごとのリングバッファ)
   ├ NatNetSource.h/.cpp  Motive受信スレッド (Skeleton/RigidBody両対応)
   ├ SerialSource.h/.cpp  Arduino受信スレッド
   ├ GL7000Source.h/.cpp  GL7000 USB ポーリングスレッド (":MEAS:OUTP:ONECSV?")
   ├ Metronome.h/.cpp     CPR用メトロノーム (別スレッドでクリック音)
   ├ Recorder.h/.cpp      CSV記録 (別スレッド)
   └ Player.h/.cpp        CSV再生
```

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

- Arduino は **GIGA R1 WiFi**。DAC/ADC は 12bit。ロジック 3.3V。
- 床反力計の出力は 0〜約600mV(無負荷時ほぼ0V)。GIGAのADC(0〜3.3V)に直結可能。
- 過去に GIGA の DAC 出力テストを実施済み(A13=DAC1 を使用、A12は不調だった)。
- GIGA の書き込みは DFU モードのドライバが必要で、Zadig で WinUSB を導入して解決した経緯あり。
- Arduino スケッチのシリアルは 115200 bps。出力形式は "F<adc値>,<ms>\n"。
- GL7000 での床反力計の実配線は **Analog Unit2 CH3 (`CH2-3`)**。UI 既定値: レンジ `1V`、サンプル間隔 `10MS`。

## アプリ (MotionForceAnalyzer) の現状 (Phase 1 完了 / Phase 2 進行中)

実装済み:
- Live モード: NatNet + Serial を別スレッド受信 → 時系列グラフ表示
- NatNet は Skeleton(ボーン指定)/ RigidBody(ID指定)を切替可能
  (胸骨圧迫はスケルトンで手首/胸などのボーン、動作確認は剛体でも可)
- 記録: 全チャンネルをワイド形式CSVに別スレッド書き込み
- Replay モード: CSV読込 → Play/Pause/Speed/Seek
- X-Yプロット + 統計(平均/標準偏差/相関係数)

Phase 2 で追加:
- 床反力の入力ソースを UI で切替: Serial (Arduino) / GL7000 (USB直結)
- CPR メトロノーム: 既定 110 BPM (40〜180)、30拍ごとにアクセント音 (30:2)、拍の点滅表示
- CSV に各チャンネルの実サンプル時刻列 `<name>_t` を追加 (`time_s` は記録ループのポーリング時刻)。
  遅延解析に記録ループのジッタが混入しないようにするため。Player は `sampleTimes(c)` で取得、
  `_t` 列の無い旧形式 CSV も読める。
- 時系列プロットの Y 軸固定 (Fix Y range / Y min / Y max)
- 時系列プロットのチャンネル表示 ON/OFF (Show: チェックボックス + All/None)。
  チャンネル名で保持するので Live/Replay 間で設定が引き継がれる。非表示チャンネルは snapshot もしない。
- 力の校正 UI: `Force.N = (Force.V - V0) * k`。k [N/V] と V0 [V] を入力、Zero ボタンで
  直近 0.5 秒の Force.V 平均を V0 に設定。k=0 のときは Force.N を出さない。
  Force.V は生電圧のまま(オフセットを引かない)。
- ヘッドレス自動運転用 CLI 引数: `--serial COMx` `--track skeleton|rigidbody` `--id N`
  `--bone N` `--record path.csv` `--record-hz N` `--autostart` `--duration SEC`
  `--status path.json`(既定 `status.json`、`""` で無効) `--calib K` `--zero-offset V0`
- `status.json` に接続状況・記録状況・各チャンネル最新値を約5Hzで書き出す
  (Claude など外部プロセスから GUI の状態を確認するため)

チャンネル: Target.X/Y/Z (MC), Force.raw/V/N (床反力)

## 既知の制約 / 今後やりたいこと (Phase 2+)

- **X-Yの時刻同期が素朴**: 現状は2チャンネルの点数を揃えるだけ。
  厳密な同期には共通時刻での補間が必要(最優先の改善候補)。
- 胸骨圧迫の評価指標(圧迫の深さ・テンポ・姿勢角度など)の算出
- 剛体を床反力計に当てて衝撃を与え、MC信号と床反力信号の応答時間差(系のレイテンシ)を
  測る予備検証を行った。この遅延解析まわりを本アプリ内でも扱えるようにしたい。

## コーディング方針

- 低遅延を最優先。受信は専用スレッド、UIをブロックしない。
- タイムスタンプは受信スレッド側で共通クロック(NowSeconds, steady_clock基準)で打つ。
  → NatNet と Serial が同一時間軸で比較可能。
- 実行中のヒープ確保を避ける(リングバッファは固定長で確保済み)。

## 開発フロー

1. Claude Code でコード編集を依頼
2. Visual Studio で再ビルド(フォルダを開く方式, Ctrl+Shift+B)
   または Claude に CMake ビルドを依頼
3. 動作確認 → 良ければ git commit → push
