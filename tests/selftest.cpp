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

static int g_fail = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)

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

int main() {
    testReadSince();
    testRecordRoundTrip();
    testPlayerV1();
    std::printf(g_fail ? "%d FAILED\n" : "ALL PASSED\n", g_fail);
    return g_fail ? 1 : 0;
}
