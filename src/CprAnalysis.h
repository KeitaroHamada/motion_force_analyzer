// CprAnalysis.h
// 胸骨圧迫 (模型の胸 = ばねで沈む板) の記録から、
//   * 板の変位 d [m] (圧迫方向を正、無負荷位置を 0)
//   * 速度 v = dd/dt [m/s]
//   * 力 F [N] (板の下の床反力計)
//   * パワー P = F v [W]、仕事 W = ∫P dt [J]
//   * ばねの線形性 (F-d の回帰: 傾き k、相関係数 r、決定係数、非線形性)
//   * 圧迫 1 回ごとの深さ・テンポ・ピーク力・圧迫/戻りの仕事
// を求める。
//
// 手順:
// 1. 板の剛体の X/Y/Z と力を、両者が重なる区間の等間隔グリッド (gridHz) に線形補間する。
//    maxGap より長い欠損 (トラッキングロスト等) はまたがず、そこで区間 (segment) を分ける。
// 2. 圧迫方向の軸 u: 既定は板の軌跡の主成分 (PCA) の第 1 軸を下向きにしたもの。
//    useVerticalAxis なら鉛直下向き (Motive は Y が上なので (0,-1,0))。
//    d = (p - p̄)·u - d0。d0 は「力がほぼ 0 (contactFrac × ピーク未満) の間の中央値」。
// 3. 線形性は補間しただけの (フィルタしていない) d と F で求める。
//    回帰に使うのは F > contactFrac × ピーク の点 (手が触れている間)。
//    圧迫中 (v > 0) と戻り中 (v < 0) に分けた傾きも出す (差が大きければヒステリシス)。
// 4. 速度は d を zero-phase Butterworth (2 次を前後 2 回 = 4 次相当, 遮断 cutoffHz) で
//    平滑化してから中心差分で求める。位相をそろえるため F も同じフィルタを通して P = F v。
// 5. 圧迫サイクル: 平滑化した d が cycleFrac × (d の 95 パーセンタイル) を超える区間ごとに
//    最大点をピーク、ピーク間の最小点を区切りとする。
//    圧迫相 (区切り→ピーク) の仕事 W+ は手が板にした仕事、戻り相 (ピーク→区切り) の
//    W- (負) は板が手に返した仕事。W+ + W- (= F-d ループの面積) がサイクル内で失われた分。
//
// 符号: F は板を押し込む向き (床反力計の鉛直成分、ゼロ点は無負荷)、v は圧迫方向を正。
// 力は鉛直 1 成分のみなので、P は F_鉛直 × v_圧迫軸。軸の傾き tiltDeg が小さいことを確認する。

#pragma once
#include <vector>
#include <string>

struct CprParams {
    double gridHz          = 200.0;  // 共通時刻グリッド [Hz]
    double maxGap          = 0.05;   // これより長いサンプル間隔はまたがない [s]
    double cutoffHz        = 10.0;   // 速度・パワー用の低域通過の遮断周波数 [Hz]
    bool   useVerticalAxis = false;  // true: 圧迫軸 = 鉛直下向き / false: 軌跡の主成分
    double contactFrac     = 0.05;   // 力がピークのこの割合を超えたら「接触中」
    double cycleFrac       = 0.3;    // 圧迫サイクル検出のしきい値 (d の 95 パーセンタイル比)
    double maxLagMs        = 50.0;   // 力と変位の相互相関のラグ探索範囲 [ms]
};

struct CprCycle {
    double tStart = 0, tPeak = 0, tEnd = 0;  // 区切り → ピーク → 区切り [s]
    double depth      = 0;   // ピークの変位 (無負荷位置から) [m]
    double excursion  = 0;   // ピーク - 開始時の変位 [m]
    double dStart     = 0;   // 開始時の変位 [m] (戻りきっていなければ > 0)
    double peakForce  = 0;   // [N]
    double forceAtEnd = 0;   // 戻りきった時点の力 [N] (寄りかかり / leaning の目安)
    double peakPower  = 0;   // [W]
    double wComp      = 0;   // 圧迫相の仕事 [J] (正)
    double wRecoil    = 0;   // 戻り相の仕事 [J] (負)
    double wNet       = 0;   // wComp + wRecoil [J]
    double period     = 0;   // 次のピークまで [s] (無ければ 0)
};

struct LinFit {
    size_t n = 0;
    double k = 0, b = 0;      // F = k d + b  [N/m], [N]
    double r = 0, r2 = 0;     // 相関係数 / 決定係数
    double rmsResid = 0;      // 残差の RMS [N]
};

struct CprResult {
    bool        ok = false;
    std::string message;      // 失敗・注意

    // 圧迫軸と原点
    double axis[3]   = {0, -1, 0};
    double tiltDeg   = 0;     // 圧迫軸と鉛直のなす角 [deg]
    double d0        = 0;     // 原点 (軸上の無負荷位置、平均位置からの値) [m]
    size_t nRest     = 0;     // d0 を求めた無負荷サンプル数
    double forcePeak = 0;     // 力の 95 パーセンタイル (しきい値の基準) [N]

    // グリッド上の系列 (区間をつないだもの。segStart[i] = 区間の先頭なら 1)
    std::vector<double> t;              // [s]
    std::vector<char>   segStart;
    std::vector<double> dRaw, fRaw;     // 補間のみ [m], [N]
    std::vector<double> d, v, f, p, w;  // 平滑化後の変位/速度/力/パワー, 累積仕事 [m, m/s, N, W, J]

    // ばねの線形性
    LinFit all, comp, recoil;           // 接触中の全点 / 圧迫中 / 戻り中
    double quadNonlinPct = 0;  // 2 次当てはめの 2 次項 (最大変位) / 1 次項 [%]
    double maxResidPctFs = 0;  // 線形回帰の最大残差 / 力のレンジ [%]
    double bestLagMs     = 0;  // 相関最大となる「d に対する F の進み」[ms] (純ばね+同期正確なら ~0)
    double bestLagR      = 0;

    // 仕事
    double wPositive = 0;      // P > 0 の積分 [J]
    double wNegative = 0;      // P < 0 の積分 [J]
    double wTotal    = 0;      // 全体の ∫P dt [J]

    // サイクル
    std::vector<CprCycle> cycles;
    double meanDepth = 0, sdDepth = 0;           // [m]
    double meanRateCpm = 0;                      // [回/分]
    double meanPeakForce = 0;                    // [N]
    double meanWComp = 0, meanWRecoil = 0, meanWNet = 0;  // [J]
};

// tx/x, ty/y, tz/z: 板の剛体の位置 [m] (同じフレーム時刻)。tF/F: 力 [N]。時刻はすべて同じ時間軸。
CprResult analyzeCpr(const std::vector<double>& tx, const std::vector<double>& x,
                     const std::vector<double>& ty, const std::vector<double>& y,
                     const std::vector<double>& tz, const std::vector<double>& z,
                     const std::vector<double>& tF, const std::vector<double>& F,
                     const CprParams& p = CprParams());

// 解析結果を CSV に書く (系列 / サイクル一覧)。成功で true
bool writeCprSeriesCsv(const std::string& path, const CprResult& r);
bool writeCprCyclesCsv(const std::string& path, const CprResult& r);
// JSON の要約 (CLI 出力・記録用)
std::string cprSummaryJson(const CprResult& r);

// 2 次の zero-phase Butterworth 低域通過 (前後 2 回)。テスト用に公開
std::vector<double> lowpassZeroPhase(const std::vector<double>& x, double fs, double fc);
