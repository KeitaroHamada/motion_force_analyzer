// Sync.cpp
#include "Sync.h"
#include <algorithm>
#include <cmath>

namespace {
    // 単調増加する時刻 t での線形補間。i は前回位置からの走査カーソル。
    // 補間できない(範囲外・ギャップが長い・同時刻)場合は false。
    bool interpAt(const std::vector<double>& T, const std::vector<double>& V,
                  double t, double maxGap, size_t& i, double& out) {
        size_t n = std::min(T.size(), V.size());
        if (n == 0) return false;
        while (i + 1 < n && T[i + 1] < t) ++i;
        if (i + 1 >= n) {
            if (T[n - 1] == t) { out = V[n - 1]; return true; }
            return false;
        }
        double t0 = T[i], t1 = T[i + 1];
        if (t < t0) return false;
        double dt = t1 - t0;
        if (dt <= 0.0) { out = V[i + 1]; return true; }
        if (dt > maxGap) return false;
        double a = (t - t0) / dt;
        out = V[i] + (V[i + 1] - V[i]) * a;
        return true;
    }
}

size_t resampleCommon(const std::vector<double>& tA, const std::vector<double>& vA,
                      const std::vector<double>& tB, const std::vector<double>& vB,
                      double hz, double maxGap,
                      std::vector<double>& outT,
                      std::vector<double>& outA, std::vector<double>& outB) {
    outT.clear(); outA.clear(); outB.clear();
    if (tA.size() < 2 || tB.size() < 2 || hz <= 0.0) return 0;

    double start = std::max(tA.front(), tB.front());
    double end   = std::min(tA.back(),  tB.back());
    if (end <= start) return 0;

    const double step = 1.0 / hz;
    // グリッドを絶対時刻の step 倍数に合わせる(表示窓が動いても点がちらつかない)
    double g0 = std::ceil(start / step) * step;
    size_t nMax = (size_t)((end - g0) / step) + 1;
    outT.reserve(nMax); outA.reserve(nMax); outB.reserve(nMax);

    size_t ia = 0, ib = 0;
    for (size_t k = 0; k < nMax; ++k) {
        double t = g0 + (double)k * step;
        if (t > end) break;
        double a, b;
        if (!interpAt(tA, vA, t, maxGap, ia, a)) continue;
        if (!interpAt(tB, vB, t, maxGap, ib, b)) continue;
        outT.push_back(t); outA.push_back(a); outB.push_back(b);
    }
    return outT.size();
}
