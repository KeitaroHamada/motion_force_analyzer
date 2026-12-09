// ImpactAnalysis.cpp
#include "ImpactAnalysis.h"
#include <algorithm>
#include <cmath>

namespace {
    double median(std::vector<double> v) {
        if (v.empty()) return 0.0;
        size_t m = v.size() / 2;
        std::nth_element(v.begin(), v.begin() + m, v.end());
        double hi = v[m];
        if (v.size() % 2) return hi;
        double lo = *std::max_element(v.begin(), v.begin() + m);
        return 0.5 * (lo + hi);
    }

    // 最小二乗直線 x = a + b t。点が足りない/時刻が同じなら false
    bool fitLine(const std::vector<double>& T, const std::vector<double>& X,
                 size_t i0, size_t i1, double& a, double& b) {
        size_t n = i1 - i0 + 1;
        if (n < 2) return false;
        double mt = 0, mx = 0;
        for (size_t i = i0; i <= i1; ++i) { mt += T[i]; mx += X[i]; }
        mt /= n; mx /= n;
        double stt = 0, stx = 0;
        for (size_t i = i0; i <= i1; ++i) {
            stt += (T[i] - mt) * (T[i] - mt);
            stx += (T[i] - mt) * (X[i] - mx);
        }
        if (stt <= 0.0) return false;
        b = stx / stt;
        a = mx - b * mt;
        return true;
    }

    // 力の onset tf 付近で MC の衝突時刻を求める
    bool findMcContact(const std::vector<double>& T, const std::vector<double>& X,
                       double tf, const ImpactParams& p, double& tOut, std::string& note) {
        const size_t n = std::min(T.size(), X.size());
        const size_t k = (size_t)std::max(2, p.fitPoints);
        if (n < 2 * k + 1) { note = "MC のサンプルが足りない"; return false; }

        auto lo = std::lower_bound(T.begin(), T.begin() + n, tf - p.searchSec) - T.begin();
        auto hi = std::upper_bound(T.begin(), T.begin() + n, tf + p.searchSec) - T.begin();
        size_t i0 = std::max<size_t>((size_t)lo, k);
        size_t i1 = std::min<size_t>((size_t)hi, n - k);   // 半開区間
        if (i0 >= i1) { note = "衝撃の前後に MC のデータが無い"; return false; }

        // 2 階差分 (不等間隔対応) の絶対値が最大の点
        size_t best = 0;
        double bestA = -1.0;
        for (size_t i = i0; i < i1; ++i) {
            double d0 = T[i] - T[i - 1], d1 = T[i + 1] - T[i];
            if (d0 <= 0.0 || d1 <= 0.0 || d0 > p.maxGapSec || d1 > p.maxGapSec) continue;
            double v0 = (X[i] - X[i - 1]) / d0;
            double v1 = (X[i + 1] - X[i]) / d1;
            double a = std::fabs((v1 - v0) / (0.5 * (d0 + d1)));
            if (a > bestA) { bestA = a; best = i; }
        }
        if (bestA < 0.0) { note = "衝撃付近で MC が途切れている"; return false; }

        for (size_t i = best - k + 1; i <= best + k; ++i)
            if (T[i] - T[i - 1] > p.maxGapSec) { note = "衝突点の前後で MC が途切れている"; return false; }

        double a1, b1, a2, b2;
        if (!fitLine(T, X, best - k, best - 1, a1, b1) ||
            !fitLine(T, X, best + 1, best + k, a2, b2)) {
            note = "直線の当てはめに失敗"; return false;
        }
        double t = T[best];
        if (std::fabs(b1 - b2) > 1e-12) t = (a2 - a1) / (b1 - b2);
        // 交点は衝突点の前後 1 サンプル内にあるはず。外れたらそこで打ち切る
        if (t < T[best - 1]) { t = T[best - 1]; note = "交点が範囲外 (前に打ち切り)"; }
        if (t > T[best + 1]) { t = T[best + 1]; note = "交点が範囲外 (後に打ち切り)"; }
        tOut = t;
        return true;
    }
}

ImpactResult analyzeImpacts(const std::vector<double>& tMc, const std::vector<double>& xMc,
                            const std::vector<double>& tF,  const std::vector<double>& vF,
                            const ImpactParams& p) {
    ImpactResult r;
    const size_t nF = std::min(tF.size(), vF.size());
    if (nF < 3) { r.message = "床反力のサンプルが足りません"; return r; }

    std::vector<double> allF(vF.begin(), vF.begin() + nF);
    const double base0 = median(allF);
    const double maxV  = *std::max_element(allF.begin(), allF.end());
    if (!(maxV > base0)) { r.message = "床反力に衝撃が見つかりません"; return r; }
    const double detThr = base0 + p.detectFrac * (maxV - base0);

    // しきい値を超える区間を抽出(minSepSec 以内の区間はまとめる)
    struct Run { size_t s, e; };
    std::vector<Run> runs;
    for (size_t i = 0; i < nF; ++i) {
        if (vF[i] <= detThr) continue;
        size_t s = i;
        while (i + 1 < nF && vF[i + 1] > detThr) ++i;
        if (!runs.empty() && tF[s] - tF[runs.back().e] < p.minSepSec) runs.back().e = i;
        else runs.push_back({ s, i });
    }
    if (runs.empty()) { r.message = "床反力に衝撃が見つかりません"; return r; }

    std::vector<double> delays;
    for (const Run& run : runs) {
        ImpactEvent ev;
        size_t ip = run.s;
        for (size_t i = run.s; i <= run.e; ++i) if (vF[i] > vF[ip]) ip = i;

        // 直前区間の中央値をベースラインにする(立ち上がりの数点は中央値に効かない)
        std::vector<double> bw;
        for (size_t i = run.s; i-- > 0 && tF[i] >= tF[run.s] - p.baseWinSec; ) bw.push_back(vF[i]);
        const double base = bw.empty() ? base0 : median(bw);
        ev.forcePeak = vF[ip] - base;
        const double level = base + p.onsetFrac * ev.forcePeak;

        size_t k = ip;
        while (k > 0 && vF[k - 1] >= level) --k;
        if (k == 0) { ev.note = "立ち上がり前のデータが無い"; r.events.push_back(ev); continue; }
        double dv = vF[k] - vF[k - 1];
        double a  = dv > 0.0 ? (level - vF[k - 1]) / dv : 1.0;
        ev.tForce = tF[k - 1] + a * (tF[k] - tF[k - 1]);

        double tm;
        if (findMcContact(tMc, xMc, ev.tForce, p, tm, ev.note)) {
            ev.mcOk  = true;
            ev.tMc   = tm;
            ev.delay = ev.tForce - tm;
            delays.push_back(ev.delay);
        }
        r.events.push_back(ev);
    }

    r.nValid = (int)delays.size();
    if (r.nValid == 0) { r.message = "MC 側で衝突時刻を求められた衝撃がありません"; return r; }
    double sum = 0.0;
    for (double d : delays) sum += d;
    r.meanDelay = sum / r.nValid;
    if (r.nValid > 1) {
        double acc = 0.0;
        for (double d : delays) acc += (d - r.meanDelay) * (d - r.meanDelay);
        r.sdDelay = std::sqrt(acc / (r.nValid - 1));
    }
    r.medianDelay = median(delays);
    return r;
}
