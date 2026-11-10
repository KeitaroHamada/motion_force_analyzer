// Recorder.cpp
#include "Recorder.h"
#include <fstream>
#include <chrono>
#include <thread>

Recorder::Recorder(DataBus& bus) : bus_(bus) {}

Recorder::~Recorder() { stop(); }

bool Recorder::start(const std::string& path, double sampleHz) {
    if (recording_.load()) return false;
    path_ = path;
    rows_.store(0);
    recording_.store(true);
    thread_ = std::thread(&Recorder::loop, this, sampleHz);
    return true;
}

void Recorder::stop() {
    recording_.store(false);
    if (thread_.joinable()) thread_.join();
}

void Recorder::loop(double sampleHz) {
    std::ofstream ofs(path_, std::ios::out | std::ios::trunc);
    if (!ofs) { recording_.store(false); return; }

    int nCh = bus_.channelCount();

    // ヘッダ
    // time_s は記録ループ自身のポーリング時刻。各チャンネルは値に加えて
    // 「そのチャンネルが実際にサンプルを取得した時刻」(<name>_t)も書き出す。
    // これがないと、チャンネル間の遅延解析に記録ループ自体のジッタが
    // 混入してしまうため(ポーリング周期は sleep_until 依存で数百µs〜数ms揺れる)。
    ofs << "time_s";
    for (int c = 0; c < nCh; ++c) ofs << "," << bus_.channelName(c) << "," << bus_.channelName(c) << "_t";
    ofs << "\n";

    const double periodMs = 1000.0 / sampleHz;
    auto next = std::chrono::steady_clock::now();

    while (recording_.load()) {
        double t = NowSeconds();
        ofs << t;
        for (int c = 0; c < nCh; ++c) {
            Sample s{};
            bool ok = false;
            const Channel* ch = bus_.channel(c);
            if (ch) ok = ch->latest(s);
            if (ok) ofs << "," << s.v << "," << s.t;
            else    ofs << ",,";
        }
        ofs << "\n";
        rows_.fetch_add(1);

        next += std::chrono::microseconds((long long)(periodMs * 1000.0));
        std::this_thread::sleep_until(next);
    }
    ofs.flush();
    ofs.close();
}
