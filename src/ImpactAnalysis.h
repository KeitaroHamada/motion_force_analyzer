// ImpactAnalysis.h
// 衝撃試験(剛体を床反力計に当てる)の記録から、MC と床反力の残留遅延を求める。
//
// 1. 床反力: 値が検出しきい値を超える区間を 1 回の衝撃とし、その直前の
//    ベースラインから立ち上がる時刻(onset)をサンプル間の線形補間で求める。
// 2. MC: 各衝撃の onset 付近(±searchSec)で、鉛直位置の 2 階差分(加速度)の
//    絶対値が最大になるサンプル i* を衝突点とみなし、
//    i* より前 n 点と後 n 点にそれぞれ直線を当てはめた交点を衝突時刻とする
//    (落下直線と停止/跳ね返り直線の交点。サンプル間隔より細かく求まる)。
// 3. 遅延 d = t_force - t_mc。d > 0 なら床反力の時刻が MC より遅れている。
//    アプリの補正は「各サンプル時刻から delay を差し引く」なので、
//    記録時の force_delay_ms に d を足せば両者がそろう。
//
// 入力時刻はどちらも同じ時間軸(Player の正規化済み時刻など)であること。

#pragma once
#include <vector>
#include <string>

struct ImpactParams {
    double detectFrac  = 0.3;   // 衝撃の検出しきい値: base + detectFrac*(全体の最大 - base)
    double onsetFrac   = 0.1;   // 立ち上がり時刻のレベル: base + onsetFrac*(その衝撃のピーク - base)
    double minSepSec   = 0.3;   // これより近い衝撃は 1 回にまとめる(跳ね返り)[s]
    double baseWinSec  = 0.2;   // onset 直前のベースラインを取る区間 [s]
    double searchSec   = 0.1;   // MC の衝突点を探す範囲 (力の onset ± searchSec) [s]
    int    fitPoints   = 3;     // MC の直線当てはめに使う点数(前後それぞれ)
    double maxGapSec   = 0.05;  // MC のサンプル間隔がこれを超える区間(ロスト)は使わない [s]
};

struct ImpactEvent {
    double tForce    = 0.0;   // 床反力の立ち上がり時刻 [s]
    double forcePeak = 0.0;   // ピーク値 (ベースライン差し引き後)
    bool   mcOk      = false; // MC 側の衝突時刻が求まったか
    double tMc       = 0.0;   // MC の衝突時刻 [s]
    double delay     = 0.0;   // tForce - tMc [s]
    std::string note;         // mcOk=false の理由など
};

struct ImpactResult {
    std::vector<ImpactEvent> events;
    int    nValid = 0;          // mcOk の数
    double meanDelay = 0.0;     // [s]
    double sdDelay   = 0.0;     // [s] (標本標準偏差, n-1)
    double medianDelay = 0.0;   // [s]
    std::string message;        // 失敗時の説明
};

// tMc/xMc: MC の鉛直位置 (例 "Hammer.Y")、tF/vF: 床反力 (Force.V または Force.N)
ImpactResult analyzeImpacts(const std::vector<double>& tMc, const std::vector<double>& xMc,
                            const std::vector<double>& tF,  const std::vector<double>& vF,
                            const ImpactParams& p = ImpactParams());
