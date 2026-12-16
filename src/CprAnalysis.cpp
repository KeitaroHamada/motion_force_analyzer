// CprAnalysis.cpp
#include "CprAnalysis.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>

namespace {
    const double kPi = 3.14159265358979323846;

    // 単調増加する時刻 t での線形補間 (Sync.cpp と同じ規則)。i は走査カーソル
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
        out = V[i] + (V[i + 1] - V[i]) * (t - t0) / dt;
        return true;
    }

    double percentile(std::vector<double> v, double q) {
        if (v.empty()) return 0.0;
        q = std::clamp(q, 0.0, 1.0);
        size_t k = (size_t)std::lround(q * (double)(v.size() - 1));
        std::nth_element(v.begin(), v.begin() + k, v.end());
        return v[k];
    }

    LinFit linFit(const std::vector<double>& X, const std::vector<double>& Y) {
        LinFit f;
        f.n = std::min(X.size(), Y.size());
        if (f.n < 3) return f;
        double mx = 0, my = 0;
        for (size_t i = 0; i < f.n; ++i) { mx += X[i]; my += Y[i]; }
        mx /= f.n; my /= f.n;
        double sxx = 0, syy = 0, sxy = 0;
        for (size_t i = 0; i < f.n; ++i) {
            double a = X[i] - mx, b = Y[i] - my;
            sxx += a * a; syy += b * b; sxy += a * b;
        }
        if (sxx <= 0.0 || syy <= 0.0) return f;
        f.k = sxy / sxx;
        f.b = my - f.k * mx;
        f.r = sxy / std::sqrt(sxx * syy);
        f.r2 = f.r * f.r;
        double acc = 0;
        for (size_t i = 0; i < f.n; ++i) {
            double e = Y[i] - (f.k * X[i] + f.b);
            acc += e * e;
        }
        f.rmsResid = std::sqrt(acc / f.n);
        return f;
    }

    // y = c0 + c1 x + c2 x^2 の最小二乗 (正規方程式をガウス消去で解く)
    bool quadFit(const std::vector<double>& X, const std::vector<double>& Y, double c[3]) {
        size_t n = std::min(X.size(), Y.size());
        if (n < 4) return false;
        // x を正規化して条件数を下げる
        double sc = 0;
        for (size_t i = 0; i < n; ++i) sc = std::max(sc, std::fabs(X[i]));
        if (sc <= 0) return false;
        double S[5] = {0, 0, 0, 0, 0}, T[3] = {0, 0, 0};
        for (size_t i = 0; i < n; ++i) {
            double u = X[i] / sc, pw = 1;
            for (int k = 0; k < 5; ++k) { S[k] += pw; if (k < 3) T[k] += pw * Y[i]; pw *= u; }
        }
        double A[3][4] = { {S[0], S[1], S[2], T[0]}, {S[1], S[2], S[3], T[1]}, {S[2], S[3], S[4], T[2]} };
        for (int col = 0; col < 3; ++col) {
            int piv = col;
            for (int r = col + 1; r < 3; ++r) if (std::fabs(A[r][col]) > std::fabs(A[piv][col])) piv = r;
            if (std::fabs(A[piv][col]) < 1e-300) return false;
            for (int k = 0; k < 4; ++k) std::swap(A[col][k], A[piv][k]);
            for (int r = 0; r < 3; ++r) {
                if (r == col) continue;
                double m = A[r][col] / A[col][col];
                for (int k = 0; k < 4; ++k) A[r][k] -= m * A[col][k];
            }
        }
        c[0] = A[0][3] / A[0][0];
        c[1] = A[1][3] / A[1][1] / sc;
        c[2] = A[2][3] / A[2][2] / (sc * sc);
        return true;
    }

    // 2 次 Butterworth 低域通過を 1 回かける (初期状態は先頭値で定常)
    void biquadPass(std::vector<double>& x, double b0, double b1, double b2, double a1, double a2) {
        if (x.empty()) return;
        double x1 = x[0], x2 = x[0], y1 = x[0], y2 = x[0];
        for (double& s : x) {
            double in = s;
            double out = b0 * in + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
            x2 = x1; x1 = in; y2 = y1; y1 = out;
            s = out;
        }
    }
}

std::vector<double> lowpassZeroPhase(const std::vector<double>& x, double fs, double fc) {
    const size_t n = x.size();
    if (n < 4 || fs <= 0.0 || fc <= 0.0) return x;
    // 前後 2 回かけると -3dB 点が下がるので補正する (Winter: C = (2^(1/2) - 1)^(1/4) ≈ 0.802)
    double fcA = fc / 0.802;
    if (fcA >= 0.45 * fs) return x;   // 遮断がナイキスト付近ならかけない
    const double K = std::tan(kPi * fcA / fs);
    const double s2 = std::sqrt(2.0);
    const double norm = 1.0 / (1.0 + s2 * K + K * K);
    const double b0 = K * K * norm, b1 = 2.0 * b0, b2 = b0;
    const double a1 = 2.0 * (K * K - 1.0) * norm;
    const double a2 = (1.0 - s2 * K + K * K) * norm;

    // 端の過渡を抑えるため、両端を点対称に折り返して延長する
    size_t pad = std::min(n - 1, (size_t)std::ceil(3.0 * fs / fc));
    std::vector<double> e;
    e.reserve(n + 2 * pad);
    for (size_t k = pad; k >= 1; --k) e.push_back(2.0 * x[0] - x[k]);
    e.insert(e.end(), x.begin(), x.end());
    for (size_t k = 1; k <= pad; ++k) e.push_back(2.0 * x[n - 1] - x[n - 1 - k]);

    biquadPass(e, b0, b1, b2, a1, a2);
    std::reverse(e.begin(), e.end());
    biquadPass(e, b0, b1, b2, a1, a2);
    std::reverse(e.begin(), e.end());
    return std::vector<double>(e.begin() + pad, e.begin() + pad + n);
}

CprResult analyzeCpr(const std::vector<double>& tx, const std::vector<double>& x,
                     const std::vector<double>& ty, const std::vector<double>& y,
                     const std::vector<double>& tz, const std::vector<double>& z,
                     const std::vector<double>& tF, const std::vector<double>& F,
                     const CprParams& prm) {
    CprResult r;
    if (tx.size() < 4 || ty.size() < 4 || tz.size() < 4 || tF.size() < 4) {
        r.message = "サンプルが足りません (板の剛体と力のチャンネルを確認)";
        return r;
    }
    const double hz = prm.gridHz > 0 ? prm.gridHz : 200.0;
    const double step = 1.0 / hz;

    // ---- 1. 共通グリッドへ補間 ----
    double start = std::max({ tx.front(), ty.front(), tz.front(), tF.front() });
    double end   = std::min({ tx.back(),  ty.back(),  tz.back(),  tF.back() });
    if (end <= start) { r.message = "板の剛体と力の記録時間が重なっていません"; return r; }
    std::vector<double> gx, gy, gz;
    {
        double g0 = std::ceil(start / step) * step;
        size_t ix = 0, iy = 0, iz = 0, iF = 0;
        bool broken = true;
        for (size_t k = 0;; ++k) {
            double t = g0 + (double)k * step;
            if (t > end) break;
            double a, b, c, f;
            if (!interpAt(tx, x, t, prm.maxGap, ix, a) || !interpAt(ty, y, t, prm.maxGap, iy, b) ||
                !interpAt(tz, z, t, prm.maxGap, iz, c) || !interpAt(tF, F, t, prm.maxGap, iF, f)) {
                broken = true;
                continue;
            }
            r.t.push_back(t); gx.push_back(a); gy.push_back(b); gz.push_back(c); r.fRaw.push_back(f);
            r.segStart.push_back(broken ? 1 : 0);
            broken = false;
        }
    }
    const size_t n = r.t.size();
    if (n < 16) { r.message = "補間できた点が少なすぎます (欠損が多い?)"; return r; }

    // ---- 2. 圧迫軸 (主成分) ----
    double mean[3] = {0, 0, 0};
    for (size_t i = 0; i < n; ++i) { mean[0] += gx[i]; mean[1] += gy[i]; mean[2] += gz[i]; }
    for (double& m : mean) m /= (double)n;
    double C[3][3] = {{0}};
    for (size_t i = 0; i < n; ++i) {
        double q[3] = { gx[i] - mean[0], gy[i] - mean[1], gz[i] - mean[2] };
        for (int a = 0; a < 3; ++a) for (int b = 0; b < 3; ++b) C[a][b] += q[a] * q[b];
    }
    for (auto& row : C) for (double& c : row) c /= (double)n;
    double u[3] = { 0.0, -1.0, 0.0 };
    if (!prm.useVerticalAxis) {
        double w[3] = { 0.05, -1.0, 0.03 };
        double lambda = 0;
        for (int it = 0; it < 300; ++it) {
            double nw[3];
            for (int a = 0; a < 3; ++a) nw[a] = C[a][0] * w[0] + C[a][1] * w[1] + C[a][2] * w[2];
            double len = std::sqrt(nw[0] * nw[0] + nw[1] * nw[1] + nw[2] * nw[2]);
            if (len <= 0) break;
            lambda = len;
            for (int a = 0; a < 3; ++a) w[a] = nw[a] / len;
        }
        if (std::sqrt(lambda) < 0.0005) {
            r.message = "板の動きが小さい (<0.5mm) ので圧迫軸は鉛直にしました。";
        } else {
            if (w[1] > 0) for (double& c : w) c = -c;   // 下向き (Motive は Y が上) を正にする
            for (int a = 0; a < 3; ++a) u[a] = w[a];
        }
    }
    for (int a = 0; a < 3; ++a) r.axis[a] = u[a];
    r.tiltDeg = std::acos(std::min(1.0, std::fabs(u[1]))) * 180.0 / kPi;

    std::vector<double> dp(n);
    for (size_t i = 0; i < n; ++i)
        dp[i] = (gx[i] - mean[0]) * u[0] + (gy[i] - mean[1]) * u[1] + (gz[i] - mean[2]) * u[2];

    // ---- 原点 d0: 力がほぼ 0 の間の中央値 ----
    r.forcePeak = percentile(r.fRaw, 0.95);
    if (!(r.forcePeak > 0.0)) {
        r.message += "力のピークが正になりません (Force.N の校正・ゼロ点、力のチャンネルを確認)。";
        return r;
    }
    const double fThr = prm.contactFrac * r.forcePeak;
    {
        std::vector<double> rest;
        for (size_t i = 0; i < n; ++i) if (r.fRaw[i] < fThr) rest.push_back(dp[i]);
        r.nRest = rest.size();
        if (rest.size() >= 10) r.d0 = percentile(rest, 0.5);
        else {
            r.d0 = percentile(dp, 0.02);
            r.message += "無負荷の区間がほとんど無いので、原点は変位の 2 パーセンタイルにしました。";
        }
    }
    r.dRaw.resize(n);
    for (size_t i = 0; i < n; ++i) r.dRaw[i] = dp[i] - r.d0;

    // ---- 4. 平滑化 → 速度・パワー・仕事 (区間ごと) ----
    r.d.resize(n); r.f.resize(n); r.v.assign(n, 0.0); r.p.assign(n, 0.0); r.w.assign(n, 0.0);
    std::vector<std::pair<size_t, size_t>> segs;   // [s, e)
    for (size_t i = 0; i < n; ) {
        size_t j = i + 1;
        while (j < n && !r.segStart[j]) ++j;
        segs.push_back({ i, j });
        i = j;
    }
    for (auto [s, e] : segs) {
        std::vector<double> sd(r.dRaw.begin() + s, r.dRaw.begin() + e);
        std::vector<double> sf(r.fRaw.begin() + s, r.fRaw.begin() + e);
        if (e - s >= 8) { sd = lowpassZeroPhase(sd, hz, prm.cutoffHz); sf = lowpassZeroPhase(sf, hz, prm.cutoffHz); }
        std::copy(sd.begin(), sd.end(), r.d.begin() + s);
        std::copy(sf.begin(), sf.end(), r.f.begin() + s);
        const size_t m = e - s;
        for (size_t k = 0; k < m; ++k) {
            size_t i = s + k;
            if (m < 2) break;
            if (k == 0)          r.v[i] = (r.d[i + 1] - r.d[i]) / (r.t[i + 1] - r.t[i]);
            else if (k == m - 1) r.v[i] = (r.d[i] - r.d[i - 1]) / (r.t[i] - r.t[i - 1]);
            else                 r.v[i] = (r.d[i + 1] - r.d[i - 1]) / (r.t[i + 1] - r.t[i - 1]);
        }
    }
    for (size_t i = 0; i < n; ++i) {
        r.p[i] = r.f[i] * r.v[i];
        if (i == 0) continue;
        r.w[i] = r.w[i - 1];
        if (r.segStart[i]) continue;
        double dw = 0.5 * (r.p[i] + r.p[i - 1]) * (r.t[i] - r.t[i - 1]);
        r.w[i] += dw;
        if (dw > 0) r.wPositive += dw; else r.wNegative += dw;
    }
    r.wTotal = r.w.back();

    // ---- 3. ばねの線形性 (補間のみの d と F、接触中の点) ----
    {
        double vmax = 0;
        for (double vv : r.v) vmax = std::max(vmax, std::fabs(vv));
        const double vThr = 0.05 * vmax;
        std::vector<double> xa, ya, xc, yc, xr, yr;
        double fmin = 1e300, fmax = -1e300, dmax = 0;
        for (size_t i = 0; i < n; ++i) {
            if (r.fRaw[i] <= fThr) continue;
            xa.push_back(r.dRaw[i]); ya.push_back(r.fRaw[i]);
            if (r.v[i] > vThr)  { xc.push_back(r.dRaw[i]); yc.push_back(r.fRaw[i]); }
            if (r.v[i] < -vThr) { xr.push_back(r.dRaw[i]); yr.push_back(r.fRaw[i]); }
            fmin = std::min(fmin, r.fRaw[i]); fmax = std::max(fmax, r.fRaw[i]);
            dmax = std::max(dmax, std::fabs(r.dRaw[i]));
        }
        r.all = linFit(xa, ya);
        r.comp = linFit(xc, yc);
        r.recoil = linFit(xr, yr);
        if (r.all.n >= 3 && fmax > fmin) {
            double mr = 0;
            for (size_t i = 0; i < xa.size(); ++i)
                mr = std::max(mr, std::fabs(ya[i] - (r.all.k * xa[i] + r.all.b)));
            r.maxResidPctFs = 100.0 * mr / (fmax - fmin);
        }
        double c[3];
        if (quadFit(xa, ya, c) && std::fabs(c[1]) > 0)
            r.quadNonlinPct = 100.0 * std::fabs(c[2] * dmax) / std::fabs(c[1]);
    }

    // ---- 力と変位の相互相関 (同期・粘性の確認) ----
    {
        double bestR = -2, bestL = 0;
        std::vector<double> rs;
        const int nL = (int)std::lround(prm.maxLagMs);
        for (int L = -nL; L <= nL; ++L) {
            double lag = L * 1e-3;
            // F(t_i) と d(t_i + lag) の相関
            double sa = 0, sb = 0, saa = 0, sbb = 0, sab = 0;
            size_t cnt = 0, j = 0;
            for (size_t i = 0; i < n; ++i) {
                double tt = r.t[i] + lag;
                while (j + 1 < n && r.t[j + 1] <= tt) ++j;
                if (j + 1 >= n || r.t[j] > tt || r.segStart[j + 1]) continue;
                double a = (tt - r.t[j]) / (r.t[j + 1] - r.t[j]);
                double dv = r.dRaw[j] + (r.dRaw[j + 1] - r.dRaw[j]) * a;
                double fv = r.fRaw[i];
                sa += fv; sb += dv; saa += fv * fv; sbb += dv * dv; sab += fv * dv; ++cnt;
            }
            double rr = 0;
            if (cnt > 2) {
                double cov = sab - sa * sb / cnt, va = saa - sa * sa / cnt, vb = sbb - sb * sb / cnt;
                if (va > 0 && vb > 0) rr = cov / std::sqrt(va * vb);
            }
            rs.push_back(rr);
            if (rr > bestR) { bestR = rr; bestL = lag; }
        }
        // 放物線で 1ms より細かく
        int bi = (int)std::lround(bestL * 1e3) + nL;
        if (bi > 0 && bi + 1 < (int)rs.size()) {
            double a = rs[bi - 1], b = rs[bi], c = rs[bi + 1];
            double den = a - 2 * b + c;
            if (den < 0) bestL += 1e-3 * 0.5 * (a - c) / den;
        }
        r.bestLagMs = bestL * 1e3;
        r.bestLagR = bestR;
    }

    // ---- 5. 圧迫サイクル ----
    const double dP95 = percentile(r.d, 0.95);
    if (dP95 < 0.001) {
        r.message += "圧迫 (1mm 以上の沈み) が検出できません。";
    } else {
        // 山の検出は「直前の谷から thr 以上沈んだら圧迫開始、山から thr 以上戻ったら 1 回」
        // という相対ヒステリシス。戻りきらない (寄りかかり: 谷でも 8〜10mm 沈んだまま) 圧迫も数える
        // (以前は絶対値 0.7*thr を下回るまで戻らないと数えず、2026-12-16 cpr01 で 4 秒分を取りこぼした)
        const double thr = prm.cycleFrac * dP95;
        const size_t maxSpan = (size_t)std::lround(1.5 * hz);
        std::vector<size_t> peaks, peakSeg;
        for (size_t si = 0; si < segs.size(); ++si) {
            auto [s, e] = segs[si];
            bool in = false; size_t pk = s, mn = s;
            for (size_t i = s; i < e; ++i) {
                if (!in) {
                    if (r.d[i] < r.d[mn]) mn = i;
                    if (r.d[i] - r.d[mn] > thr && r.d[i] > thr) { in = true; pk = i; }
                } else {
                    if (r.d[i] > r.d[pk]) pk = i;
                    if (r.d[pk] - r.d[i] > thr) { in = false; peaks.push_back(pk); peakSeg.push_back(si); mn = i; }
                }
            }
            // 区間の終わりで沈んだまま → 戻りが無いので数えない
        }
        for (size_t j = 0; j < peaks.size(); ++j) {
            const size_t pk = peaks[j];
            auto [s, e] = segs[peakSeg[j]];
            size_t lo = (j > 0 && peakSeg[j - 1] == peakSeg[j]) ? peaks[j - 1] : s;
            size_t hi = (j + 1 < peaks.size() && peakSeg[j + 1] == peakSeg[j]) ? peaks[j + 1] : e - 1;
            lo = std::max(lo, pk > maxSpan ? pk - maxSpan : 0);
            hi = std::min(hi, pk + maxSpan);
            size_t a = pk, b = pk;
            for (size_t i = lo; i < pk; ++i) if (r.d[i] < r.d[a]) a = i;
            for (size_t i = pk + 1; i <= hi && i < e; ++i) if (r.d[i] < r.d[b]) b = i;
            if (a == pk || b == pk) continue;
            CprCycle c;
            c.tStart = r.t[a]; c.tPeak = r.t[pk]; c.tEnd = r.t[b];
            c.depth = r.d[pk]; c.dStart = r.d[a]; c.excursion = r.d[pk] - r.d[a];
            c.forceAtEnd = r.f[b];
            c.peakForce = r.f[a];
            for (size_t i = a; i <= b; ++i) {
                c.peakForce = std::max(c.peakForce, r.f[i]);
                c.peakPower = std::max(c.peakPower, r.p[i]);
                if (i == a) continue;
                double dw = 0.5 * (r.p[i] + r.p[i - 1]) * (r.t[i] - r.t[i - 1]);
                if (i <= pk) c.wComp += dw; else c.wRecoil += dw;
            }
            c.wNet = c.wComp + c.wRecoil;
            if (j + 1 < peaks.size() && peakSeg[j + 1] == peakSeg[j]) {
                double per = r.t[peaks[j + 1]] - r.t[pk];
                if (per > 0 && per < 2.0) c.period = per;
            }
            r.cycles.push_back(c);
        }
        if (r.cycles.empty()) r.message += "圧迫サイクルを切り出せませんでした。";
    }
    if (!r.cycles.empty()) {
        double sd = 0, sf = 0, wc = 0, wr = 0, wn = 0, rate = 0; int nr = 0;
        for (const auto& c : r.cycles) {
            sd += c.depth; sf += c.peakForce; wc += c.wComp; wr += c.wRecoil; wn += c.wNet;
            if (c.period > 0) { rate += 60.0 / c.period; ++nr; }
        }
        const double m = (double)r.cycles.size();
        r.meanDepth = sd / m; r.meanPeakForce = sf / m;
        r.meanWComp = wc / m; r.meanWRecoil = wr / m; r.meanWNet = wn / m;
        r.meanRateCpm = nr ? rate / nr : 0.0;
        double acc = 0;
        for (const auto& c : r.cycles) acc += (c.depth - r.meanDepth) * (c.depth - r.meanDepth);
        r.sdDepth = r.cycles.size() > 1 ? std::sqrt(acc / (m - 1)) : 0.0;
    }
    r.ok = true;
    return r;
}

bool writeCprSeriesCsv(const std::string& path, const CprResult& r) {
    std::ofstream f(path, std::ios::out | std::ios::trunc);
    if (!f) return false;
    f << "# MotionForceAnalyzer CPR analysis series (derived; raw data is in the source CSV)\n";
    f << "t_s,seg_start,d_raw_mm,f_raw_N,d_mm,v_m_s,f_N,p_W,w_J\n";
    char buf[256];
    for (size_t i = 0; i < r.t.size(); ++i) {
        std::snprintf(buf, sizeof(buf), "%.6f,%d,%.4f,%.3f,%.4f,%.5f,%.3f,%.4f,%.5f\n",
                      r.t[i], (int)r.segStart[i], r.dRaw[i] * 1e3, r.fRaw[i], r.d[i] * 1e3,
                      r.v[i], r.f[i], r.p[i], r.w[i]);
        f << buf;
    }
    return (bool)f;
}

bool writeCprCyclesCsv(const std::string& path, const CprResult& r) {
    std::ofstream f(path, std::ios::out | std::ios::trunc);
    if (!f) return false;
    f << "# MotionForceAnalyzer CPR analysis cycles (derived)\n";
    f << "n,t_start_s,t_peak_s,t_end_s,depth_mm,excursion_mm,d_start_mm,peak_force_N,force_at_end_N,"
         "peak_power_W,w_comp_J,w_recoil_J,w_net_J,period_s,rate_cpm\n";
    char buf[512];
    for (size_t i = 0; i < r.cycles.size(); ++i) {
        const CprCycle& c = r.cycles[i];
        std::snprintf(buf, sizeof(buf), "%zu,%.6f,%.6f,%.6f,%.3f,%.3f,%.3f,%.2f,%.2f,%.3f,%.5f,%.5f,%.5f,%.4f,%.2f\n",
                      i + 1, c.tStart, c.tPeak, c.tEnd, c.depth * 1e3, c.excursion * 1e3, c.dStart * 1e3,
                      c.peakForce, c.forceAtEnd, c.peakPower, c.wComp, c.wRecoil, c.wNet, c.period,
                      c.period > 0 ? 60.0 / c.period : 0.0);
        f << buf;
    }
    return (bool)f;
}

std::string cprSummaryJson(const CprResult& r) {
    std::string msg;
    for (char ch : r.message) { if (ch == '"' || ch == '\\') msg += '\\'; msg += ch; }
    auto fit = [](const LinFit& f) {
        char b[256];
        std::snprintf(b, sizeof(b), "{\"n\": %zu, \"k_N_per_mm\": %.4f, \"intercept_N\": %.3f, \"r\": %.5f, \"r2\": %.5f, \"rms_resid_N\": %.3f}",
                      f.n, f.k * 1e-3, f.b, f.r, f.r2, f.rmsResid);
        return std::string(b);
    };
    char b[2048];
    std::snprintf(b, sizeof(b),
        "{\n  \"ok\": %s,\n  \"message\": \"%s\",\n"
        "  \"axis\": [%.5f, %.5f, %.5f],\n  \"tilt_deg\": %.2f,\n  \"n_rest\": %zu,\n  \"force_p95_N\": %.2f,\n"
        "  \"n_grid\": %zu,\n"
        "  \"linear_all\": %s,\n  \"linear_compression\": %s,\n  \"linear_recoil\": %s,\n"
        "  \"quad_nonlinearity_pct\": %.3f,\n  \"max_resid_pct_fs\": %.3f,\n"
        "  \"best_lag_ms_force_leads\": %.2f,\n  \"best_lag_r\": %.5f,\n"
        "  \"work_positive_J\": %.4f,\n  \"work_negative_J\": %.4f,\n  \"work_total_J\": %.4f,\n"
        "  \"n_cycles\": %zu,\n  \"mean_depth_mm\": %.3f,\n  \"sd_depth_mm\": %.3f,\n  \"mean_rate_cpm\": %.2f,\n"
        "  \"mean_peak_force_N\": %.2f,\n  \"mean_w_comp_J\": %.5f,\n  \"mean_w_recoil_J\": %.5f,\n  \"mean_w_net_J\": %.5f\n}\n",
        r.ok ? "true" : "false", msg.c_str(), r.axis[0], r.axis[1], r.axis[2], r.tiltDeg, r.nRest, r.forcePeak,
        r.t.size(), fit(r.all).c_str(), fit(r.comp).c_str(), fit(r.recoil).c_str(),
        r.quadNonlinPct, r.maxResidPctFs, r.bestLagMs, r.bestLagR,
        r.wPositive, r.wNegative, r.wTotal,
        r.cycles.size(), r.meanDepth * 1e3, r.sdDepth * 1e3, r.meanRateCpm,
        r.meanPeakForce, r.meanWComp, r.meanWRecoil, r.meanWNet);
    return b;
}
