// selftest.cpp
// ハードウェア不要の自己テスト。ビルド後に
//   build/Release/MotionForceAnalyzerTests.exe   または  ctest -C Release
// で実行する。失敗があれば終了コード 1。

#include <cstdio>
#include <cmath>
#include <string>
#include <vector>
#include <thread>
#include <chrono>
#include <fstream>

#include "DataBus.h"
#include "Recorder.h"
#include "Player.h"
#include "Sync.h"
#include "ImpactAnalysis.h"
#include "CprAnalysis.h"
#include "GL7000Source.h"
#include <random>
#include <cstdio>

static int g_fail = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)

// 床反力計の複数チャンネル指定
static void testPlateSpec() {
    std::printf("[plate spec]\n");
    using PS = GL7000Source::PlateSpec;
    std::vector<PS> ps;
    std::string err;
    CHECK(GL7000Source::parsePlateSpec("CH2-3", ps, &err));
    CHECK(ps.size() == 1 && ps[0].ch == "CH2-3" && ps[0].label.empty() && !ps[0].sum);
    CHECK(GL7000Source::plateVoltName(ps, 0) == "Force.V" && GL7000Source::plateForceName(ps, 0) == "Force.N");

    CHECK(GL7000Source::parsePlateSpec(" ch2-3=M1+, CH5-3=M2+ ,CH4-3=Knee,CH3-3=Foot", ps, &err));
    CHECK(ps.size() == 4);
    CHECK(ps[0].ch == "CH2-3" && ps[0].label == "M1" && ps[0].sum);
    CHECK(ps[1].label == "M2" && ps[1].sum);
    CHECK(ps[2].label == "Knee" && !ps[2].sum);
    CHECK(GL7000Source::plateForceName(ps, 2) == "Force.Knee.N" && GL7000Source::plateVoltName(ps, 3) == "Force.Foot.V");

    CHECK(GL7000Source::parsePlateSpec("CH2-3+,CH5-3+", ps, &err));   // ラベル無しの複数 → P1, P2
    CHECK(ps.size() == 2 && ps[0].label == "P1" && ps[1].label == "P2" && ps[1].sum);

    CHECK(!GL7000Source::parsePlateSpec("CH2-3=A,CH2-3=B", ps, &err));   // ch 重複
    CHECK(!GL7000Source::parsePlateSpec("CH2-3=A,CH5-3=A", ps, &err));   // ラベル重複
    CHECK(!GL7000Source::parsePlateSpec("CH2-3=M.1", ps, &err));         // '.' は不可
    CHECK(!GL7000Source::parsePlateSpec("XY", ps, &err));
    CHECK(!GL7000Source::parsePlateSpec("", ps, &err));
}

static void testReadSince() {
    std::printf("[DataBus::readSince]\n");
    Channel ch("x", 8);
    uint64_t cur = 0;
    std::vector<Sample> out;
    for (int i = 0; i < 5; ++i) ch.push(i, i * 10.0);
    CHECK(ch.readSince(cur, out) == 0);
    CHECK(out.size() == 5 && out[0].v == 0.0 && out[4].v == 40.0);
    CHECK(cur == 5);
    out.clear();
    for (int i = 5; i < 20; ++i) ch.push(i, i * 10.0);   // 容量 8 を超えて上書き
    uint64_t skipped = ch.readSince(cur, out);
    CHECK(skipped == 7);                                // 5..11 は上書き済み
    CHECK(out.size() == 8 && out.front().v == 120.0 && out.back().v == 190.0);
}

// Live の表示遅延で使う [since, until] の切り出し
static void testSnapshotRange() {
    std::printf("[Channel::snapshot since/until]\n");
    Channel ch("x", 16);
    for (int i = 0; i < 10; ++i) ch.push(i * 0.1, (double)i);   // t = 0.0 .. 0.9
    std::vector<double> t, v;
    ch.snapshot(t, v);
    CHECK(t.size() == 10);
    ch.snapshot(t, v, 0.25, 0.65);                                // 0.3 .. 0.6
    CHECK(t.size() == 4 && v.front() == 3.0 && v.back() == 6.0);
    ch.snapshot(t, v, -1.0, 0.45);                                // 0.0 .. 0.4
    CHECK(t.size() == 5 && v.back() == 4.0);
    ch.snapshot(t, v, 0.75);                                      // 0.8 .. 0.9
    CHECK(t.size() == 2 && v.front() == 8.0);
}

static void testRecordRoundTrip() {
    std::printf("[Recorder -> Player round trip]\n");
    DataBus bus;
    int mx = bus.addChannel("Hand.X");
    int my = bus.addChannel("Hand.Y");
    int fv = bus.addChannel("Force.V");

    const std::string path = "selftest_record.csv";
    Recorder rec(bus);
    rec.start(path, "mc_delay_ms=1.5\nnote=test");

    // MC: 240Hz 相当で X/Y を同時刻に push、Force: 100Hz 相当を 10点ずつまとめて(FIFO 風に)遅れて push
    const int nMc = 240, nF = 100;
    double base = NowSeconds();
    std::thread mc([&] {
        for (int i = 0; i < nMc; ++i) {
            double t = base + i / 240.0;
            bus.push(mx, t, std::sin(t));
            bus.push(my, t, std::cos(t));
            std::this_thread::sleep_for(std::chrono::microseconds(4000));
        }
    });
    std::thread fo([&] {
        for (int b = 0; b < nF / 10; ++b) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            for (int j = 0; j < 10; ++j) {
                int i = b * 10 + j;
                bus.push(fv, base + i * 0.01, 0.001 * i);
            }
        }
    });
    mc.join(); fo.join();
    rec.stop();
    CHECK(rec.samplesLost() == 0);

    Player p;
    CHECK(p.load(path));
    CHECK(p.channelCount() == 3);
    CHECK(p.channelName(0) == "Hand.X" && p.channelName(2) == "Force.V");
    std::printf("  counts: %zu %zu %zu rows=%zu\n", p.channelTimes(0).size(), p.channelTimes(1).size(), p.channelTimes(2).size(), p.rowCount());
    CHECK(p.channelTimes(0).size() == (size_t)nMc);
    CHECK(p.channelTimes(1).size() == (size_t)nMc);
    CHECK(p.channelTimes(2).size() == (size_t)nF);
    // Force の時刻間隔は 10ms ちょうど(µs 精度で記録)
    const auto& tf = p.channelTimes(2);
    bool spacingOk = true;
    for (size_t i = 1; i < tf.size(); ++i)
        if (std::fabs((tf[i] - tf[i - 1]) - 0.01) > 2e-6) spacingOk = false;
    CHECK(spacingOk);
    CHECK(std::fabs(p.channelValues(2).back() - 0.099) < 1e-9);
    CHECK(p.metadata().count("mc_delay_ms") && p.metadata().at("mc_delay_ms") == "1.5");
    if (!g_fail) std::remove(path.c_str());
}

static void testPlayerV1() {
    std::printf("[Player v1 format]\n");
    const std::string path = "selftest_v1.csv";
    {
        std::ofstream f(path);
        f << "time_s,Target.X,Target.X_t,Force.V,Force.V_t\n";
        f << "1.000,,,0.5,0.998\n";          // MC まだ無し
        f << "1.005,10,1.004,0.5,0.998\n";   // Force は重複
        f << "1.010,11,1.009,0.6,1.008\n";
        f << "1.015,11,1.009,0.6,1.008\n";   // 両方重複
    }
    Player p;
    CHECK(p.load(path));
    CHECK(p.channelTimes(0).size() == 2);
    CHECK(p.channelTimes(1).size() == 2);
    CHECK(std::fabs(p.channelTimes(1)[0] - 0.0) < 1e-12);     // 最初のサンプル(0.998)が 0
    CHECK(std::fabs(p.duration() - (1.009 - 0.998)) < 1e-9);
    std::remove(path.c_str());
}

static void testResample() {
    std::printf("[resampleCommon]\n");
    // A: 240Hz で x = t、B: 100Hz で y = 2t+1 (位相もずらす)。線形なので補間は厳密
    std::vector<double> tA, vA, tB, vB, T, A, B;
    for (int i = 0; i <= 240; ++i) { double t = 0.0013 + i / 240.0; tA.push_back(t); vA.push_back(t); }
    for (int i = 0; i <= 100; ++i) { double t = 0.0057 + i * 0.01;  tB.push_back(t); vB.push_back(2 * t + 1); }
    size_t n = resampleCommon(tA, vA, tB, vB, 100.0, 0.1, T, A, B);
    CHECK(n >= 99 && n <= 101);
    bool exact = true, inRange = true;
    for (size_t i = 0; i < n; ++i) {
        if (std::fabs(A[i] - T[i]) > 1e-9 || std::fabs(B[i] - (2 * T[i] + 1)) > 1e-9) exact = false;
        if (T[i] < 0.0057 || T[i] > 1.0013) inRange = false;
    }
    CHECK(exact);
    CHECK(inRange);

    // 欠損(0.3s のトラッキングロスト)はまたがない
    std::vector<double> tC, vC;
    for (int i = 0; i <= 240; ++i) {
        double t = i / 240.0;
        if (t > 0.4 && t < 0.7) continue;
        tC.push_back(t); vC.push_back(t);
    }
    n = resampleCommon(tC, vC, tB, vB, 100.0, 0.1, T, A, B);
    bool noGap = true;
    for (double t : T) if (t > 0.401 && t < 0.699) noGap = false;
    CHECK(noGap);
    CHECK(n > 50);
}

// 衝撃試験の合成データ: 真の衝突時刻 tc に対し、MC は 120Hz で記録時刻が正しく、
// 床反力は記録時刻が trueDelay だけ遅れている。推定した遅延が trueDelay に近いか。
static ImpactResult runImpactCase(double forceHz, double trueDelay, int nImpacts) {
    std::vector<double> tc;
    for (int k = 0; k < nImpacts; ++k) tc.push_back(0.7 + k * 1.0137);   // サンプル位相を毎回ずらす
    auto cycleTc = [&](double t) {
        double best = tc[0];
        for (double c : tc) if (std::fabs(t - c) < std::fabs(t - best)) best = c;
        return best;
    };
    // 擬似ノイズ (再現性のため決定的)
    unsigned s = 12345;
    auto noise = [&]() { s = s * 1103515245u + 12345u; return ((s >> 16) & 0x7fff) / 32767.0 - 0.5; };

    std::vector<double> tM, xM, tF, vF;
    double end = tc.back() + 0.6;
    for (int i = 0; i / 120.0 < end; ++i) {
        double t = i / 120.0, c = cycleTc(t);
        double x = (t < c) ? (c - t) * 1.0 : 0.0;          // 1 m/s で落下して床で停止
        tM.push_back(t); xM.push_back(x + 1e-4 * noise());
    }
    for (int i = 0; i / forceHz < end; ++i) {
        double t = i / forceHz, c = cycleTc(t), u = t - c, f = 0.0;
        if (u >= 0.0) f = (u < 0.003) ? 500.0 * u / 0.003 : 20.0 + 480.0 * std::exp(-(u - 0.003) / 0.01);
        tF.push_back(t + trueDelay); vF.push_back(f + 1.0 * noise());
    }
    return analyzeImpacts(tM, xM, tF, vF);
}

static void testImpact() {
    std::printf("[analyzeImpacts]\n");
    const double trueDelay = 0.012;
    ImpactResult r = runImpactCase(1000.0, trueDelay, 8);
    std::printf("  1kHz force: n=%d/%zu mean=%.2fms sd=%.2fms median=%.2fms\n",
                r.nValid, r.events.size(), r.meanDelay * 1e3, r.sdDelay * 1e3, r.medianDelay * 1e3);
    CHECK(r.events.size() == 8 && r.nValid == 8);
    CHECK(std::fabs(r.meanDelay - trueDelay) < 0.001);
    CHECK(r.sdDelay < 0.001);

    // GL7000 の既定 100Hz: 力の立ち上がりはサンプル間隔 (10ms) 程度の誤差を持つ
    r = runImpactCase(100.0, trueDelay, 8);
    std::printf("  100Hz force: n=%d/%zu mean=%.2fms sd=%.2fms median=%.2fms\n",
                r.nValid, r.events.size(), r.meanDelay * 1e3, r.sdDelay * 1e3, r.medianDelay * 1e3);
    CHECK(r.events.size() == 8 && r.nValid == 8);
    CHECK(std::fabs(r.meanDelay - trueDelay) < 0.010);

    // 衝撃の無いデータ
    std::vector<double> t{0, 0.01, 0.02, 0.03}, z{0, 0, 0, 0};
    r = analyzeImpacts(t, z, t, z);
    CHECK(r.nValid == 0 && !r.message.empty());
}


// 記録は既存ファイルを上書きせず、末尾に完全性の情報を書く
static void testRecorderNoOverwrite() {
    std::printf("[Recorder no-overwrite / footer]\n");
    const std::string path = "selftest_keep.csv";
    { std::ofstream f(path); f << "precious\n"; }
    DataBus bus;
    int c = bus.addChannel("A");
    Recorder rec(bus);
    rec.setFooterProvider([] { return std::string("gl7000_overflows=0\n"); });
    CHECK(rec.start(path, "k=v"));
    CHECK(rec.path() != path);
    CHECK(rec.path().find("selftest_keep_2.csv") != std::string::npos);
    double t0 = NowSeconds();
    for (int i = 0; i < 10; ++i) bus.push(c, t0 + i * 0.01, i);
    rec.stop();
    std::string first;
    { std::ifstream f(path); std::getline(f, first); }
    CHECK(first == "precious");
    Player p;
    CHECK(p.load(rec.path()));
    CHECK(p.channelTimes(0).size() == 10);
    CHECK(p.metadata().count("end_rows") && p.metadata().at("end_rows") == "10");
    CHECK(p.metadata().count("end_samples_lost") && p.metadata().at("end_samples_lost") == "0");
    CHECK(p.metadata().count("end_gl7000_overflows"));
    std::remove(path.c_str());
    std::remove(rec.path().c_str());
}

// 合成した胸骨圧迫: 板が傾いた軸に沿って (1-cos) で沈み、F = k d + k2 d^2 + c v
struct CprCase { CprResult r; double expNetPerCycle; };
static CprCase runCprCase(double k, double k2, double c, int nComp, double bpm) {
    const double A = 0.05, f = bpm / 60.0, w = 2 * 3.14159265358979 * f;
    const double rest = 1.5, T = rest * 2 + nComp / f;
    const double tilt = 5.0 * 3.14159265358979 / 180.0;
    const double u[3] = { std::sin(tilt), -std::cos(tilt), 0.0 };   // 圧迫方向 (ほぼ -Y)
    const double p0[3] = { 0.10, 0.85, -0.20 };
    std::mt19937 rng(1);
    std::normal_distribution<double> nMc(0.0, 0.00002), nF(0.0, 0.5);
    auto dAt = [&](double t, double& d, double& v) {
        double s = t - rest;
        if (s < 0 || s > nComp / f) { d = 0; v = 0; return; }
        d = A * 0.5 * (1 - std::cos(w * s));
        v = A * 0.5 * w * std::sin(w * s);
    };
    std::vector<double> tm, x, y, z, tf, F;
    for (double t = 0; t <= T; t += 0.01) {        // MC 100Hz
        double d, v; dAt(t, d, v);
        tm.push_back(t);
        x.push_back(p0[0] + u[0] * d + nMc(rng));
        y.push_back(p0[1] + u[1] * d + nMc(rng));
        z.push_back(p0[2] + u[2] * d + nMc(rng));
    }
    for (double t = 0; t <= T; t += 0.002) {       // 力 500Hz (GL7000 2MS)
        double d, v; dAt(t, d, v);
        tf.push_back(t);
        F.push_back(k * d + k2 * d * d + c * v + nF(rng));
    }
    CprCase cc;
    cc.r = analyzeCpr(tm, x, tm, y, tm, z, tf, F);
    // 粘性項 c v が 1 周期に失う仕事 = c ∫ v^2 dt = c (A/2)^2 w^2 / (2 f)
    cc.expNetPerCycle = c * (A / 2) * (A / 2) * w * w / (2 * f);
    return cc;
}

static void testCpr() {
    std::printf("[CPR analysis]\n");
    {   // 線形ばね + 粘性
        CprCase cc = runCprCase(10000.0, 0.0, 100.0, 20, 110.0);
        const CprResult& r = cc.r;
        std::printf("  linear+damping: ok=%d k=%.3f N/mm r=%.5f quad=%.2f%% tilt=%.2f lag=%.2fms cycles=%zu depth=%.2fmm rate=%.1f\n"
                    "                  Wcomp=%.3f Wrec=%.3f Wnet=%.4f (exp %.4f) msg=%s\n",
                    r.ok, r.all.k * 1e-3, r.all.r, r.quadNonlinPct, r.tiltDeg, r.bestLagMs, r.cycles.size(),
                    r.meanDepth * 1e3, r.meanRateCpm, r.meanWComp, r.meanWRecoil, r.meanWNet, cc.expNetPerCycle,
                    r.message.c_str());
        CHECK(r.ok);
        CHECK(std::fabs(r.tiltDeg - 5.0) < 0.5);
        CHECK(std::fabs(r.all.k * 1e-3 - 10.0) < 0.3);
        CHECK(r.all.r > 0.99);
        CHECK(r.cycles.size() == 20);
        CHECK(std::fabs(r.meanDepth - 0.05) < 0.001);
        CHECK(std::fabs(r.meanRateCpm - 110.0) < 1.0);
        CHECK(std::fabs(r.meanWNet - cc.expNetPerCycle) < 0.1 * cc.expNetPerCycle);
        // 圧迫相の仕事 ≈ k A^2 / 2 + 粘性の半分
        CHECK(std::fabs(r.meanWComp - (10000.0 * 0.05 * 0.05 / 2 + cc.expNetPerCycle / 2)) < 0.3);
        // 力は変位より φ/ω (atan(cω/k)/ω ≈ 10ms) 先行
        CHECK(r.bestLagMs > 7.0 && r.bestLagMs < 13.0);
    }
    {   // 純粋な線形ばね: ループ面積 ~0、ずれ ~0、2 次項 ~0
        CprCase cc = runCprCase(10000.0, 0.0, 0.0, 15, 100.0);
        const CprResult& r = cc.r;
        std::printf("  pure spring: k=%.3f r=%.6f quad=%.2f%% lag=%.2fms Wnet=%.4f\n",
                    r.all.k * 1e-3, r.all.r, r.quadNonlinPct, r.bestLagMs, r.meanWNet);
        CHECK(r.all.r > 0.999);
        CHECK(r.quadNonlinPct < 1.0);
        CHECK(std::fabs(r.bestLagMs) < 1.5);
        CHECK(std::fabs(r.meanWNet) < 0.05);
        CHECK(std::fabs(r.comp.k - r.recoil.k) < 0.02 * r.all.k);
    }
    {   // 硬化ばね: 2 次項が見える
        CprCase cc = runCprCase(6000.0, 120000.0, 0.0, 15, 100.0);
        const CprResult& r = cc.r;
        std::printf("  hardening spring: k=%.3f r=%.5f quad=%.2f%%\n", r.all.k * 1e-3, r.all.r, r.quadNonlinPct);
        CHECK(r.quadNonlinPct > 50.0);   // 120000*0.05 / 6000 = 100%
    }
    {   // 低域通過: 直流と低周波は通し、高周波は落とす
        std::vector<double> x;
        for (int i = 0; i < 2000; ++i) x.push_back(1.0 + std::sin(2 * 3.14159265 * 2.0 * i / 200.0) + 0.5 * std::sin(2 * 3.14159265 * 60.0 * i / 200.0));
        auto yv = lowpassZeroPhase(x, 200.0, 10.0);
        double err = 0;
        for (int i = 200; i < 1800; ++i) err = std::max(err, std::fabs(yv[i] - (1.0 + std::sin(2 * 3.14159265 * 2.0 * i / 200.0))));
        std::printf("  lowpass max err %.4f\n", err);
        CHECK(err < 0.03);
    }
}

int main() {
    testPlateSpec();
    testReadSince();
    testSnapshotRange();
    testRecordRoundTrip();
    testPlayerV1();
    testResample();
    testImpact();
    testRecorderNoOverwrite();
    testCpr();
    std::printf(g_fail ? "%d FAILED\n" : "ALL PASSED\n", g_fail);
    return g_fail ? 1 : 0;
}
