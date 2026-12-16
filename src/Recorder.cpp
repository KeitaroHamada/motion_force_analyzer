// Recorder.cpp
#include "Recorder.h"
#include <fstream>
#include <chrono>
#include <thread>
#include <vector>
#include <algorithm>
#include <cstdio>
#include <filesystem>

Recorder::Recorder(DataBus& bus) : bus_(bus) {}

Recorder::~Recorder() { stop(); }

std::string Recorder::uniquePath(const std::string& path) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path p = fs::u8path(path);
    if (!fs::exists(p, ec)) return path;
    fs::path dir = p.parent_path();
    std::string stem = p.stem().u8string(), ext = p.extension().u8string();
    for (int n = 2; n < 10000; ++n) {
        fs::path q = dir / fs::u8path(stem + "_" + std::to_string(n) + ext);
        if (!fs::exists(q, ec)) return q.u8string();
    }
    return path;   // ここには来ない想定
}

bool Recorder::start(const std::string& path, const std::string& metadata) {
    if (recording_.load()) return false;
    if (thread_.joinable()) thread_.join();
    setError("");
    if (path.empty()) { setError("CSV のパスが空です"); return false; }

    // 親フォルダを作り、既存ファイルは上書きしない
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path parent = fs::u8path(path).parent_path();
    if (!parent.empty()) fs::create_directories(parent, ec);
    path_ = uniquePath(path);
    ofs_.close();
    ofs_.clear();
    ofs_.open(fs::u8path(path_), std::ios::out | std::ios::trunc);
    if (!ofs_) { setError("CSV を開けません: " + path_); return false; }

    metadata_ = metadata;
    // 記録範囲の起点はここ(呼び出し側スレッド)で確定する。スレッド内で取ると、
    // start() が返ってからスレッドが動き出すまでに push されたサンプルを落とす
    nCh_ = bus_.channelCount();
    cursor_.assign(nCh_, 0);
    for (int c = 0; c < nCh_; ++c) {
        const Channel* ch = bus_.channel(c);
        cursor_[c] = ch ? ch->seq() : 0;
    }
    rows_.store(0);
    lost_.store(0);
    startTime_ = NowSeconds();
    recording_.store(true);
    thread_ = std::thread(&Recorder::loop, this);
    return true;
}

void Recorder::stop() {
    recording_.store(false);
    if (thread_.joinable()) thread_.join();
}

namespace {
    struct Event { double t; int ch; double v; };
}

void Recorder::loop() {
    std::ofstream& ofs = ofs_;
    // 既定の6有効桁だと値の分解能が足りないので桁数を増やす(時刻は %.6f で µs まで書く)
    ofs.precision(9);

    const int nCh = nCh_;
    std::vector<uint64_t>& cursor = cursor_;

    // ---- メタデータ ----
    ofs << "# MotionForceAnalyzer CSV v2: each row holds only the channels sampled at time_s "
           "(empty cell = no sample at that time)\n";
    {
        size_t start = 0;
        while (start < metadata_.size()) {
            size_t nl = metadata_.find('\n', start);
            std::string line = metadata_.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
            if (!line.empty()) ofs << "# " << line << "\n";
            if (nl == std::string::npos) break;
            start = nl + 1;
        }
    }

    // ---- ヘッダ ----
    ofs << "time_s";
    for (int c = 0; c < nCh; ++c) ofs << "," << bus_.channelName(c) << "," << bus_.channelName(c) << "_t";
    ofs << "\n";

    // 到着が遅いソースを待つ時間 [s]。これより古いサンプルから書き出す
    const double holdback = 0.5;
    const auto period = std::chrono::milliseconds(20);

    std::vector<Sample> tmp;
    std::vector<Event>  pending;
    std::vector<int>    rowHas(nCh, 0);
    std::vector<double> rowVal(nCh, 0.0);
    char num[64];

    auto writeUpTo = [&](double limit) {
        // 時刻順(同時刻はチャンネル順)に並べ、同じ時刻のサンプルを1行にまとめる
        std::stable_sort(pending.begin(), pending.end(),
                         [](const Event& a, const Event& b) { return a.t < b.t; });
        size_t i = 0;
        while (i < pending.size() && pending[i].t <= limit) {
            double t = pending[i].t;
            std::fill(rowHas.begin(), rowHas.end(), 0);
            size_t j = i;
            for (; j < pending.size() && pending[j].t == t; ++j) {
                // 同時刻に同じチャンネルが2点ある場合は別の行にする
                if (rowHas[pending[j].ch]) break;
                rowHas[pending[j].ch] = 1;
                rowVal[pending[j].ch] = pending[j].v;
            }
            std::snprintf(num, sizeof(num), "%.6f", t);
            ofs << num;
            for (int c = 0; c < nCh; ++c) {
                if (rowHas[c]) {
                    ofs << "," << rowVal[c] << "," << num;
                } else {
                    ofs << ",,";
                }
            }
            ofs << "\n";
            rows_.fetch_add(1);
            i = j;
        }
        pending.erase(pending.begin(), pending.begin() + i);
    };

    auto next = std::chrono::steady_clock::now();
    auto lastFlush = next;
    bool writeErrorReported = false;
    for (;;) {
        bool stopping = !recording_.load();

        for (int c = 0; c < nCh; ++c) {
            const Channel* ch = bus_.channel(c);
            if (!ch) continue;
            tmp.clear();
            uint64_t skipped = ch->readSince(cursor[c], tmp);
            if (skipped) lost_.fetch_add((size_t)skipped);
            for (const Sample& s : tmp) pending.push_back(Event{ s.t, c, s.v });
        }

        if (stopping) {
            writeUpTo(1e300);   // 残りを全部書く
            break;
        }
        writeUpTo(NowSeconds() - holdback);

        // 約 1 秒ごとにディスクへ (アプリが落ちても直前までのデータが残る)
        auto nowTp = std::chrono::steady_clock::now();
        if (nowTp - lastFlush >= std::chrono::seconds(1)) {
            ofs.flush();
            lastFlush = nowTp;
            if (!ofs && !writeErrorReported) {
                setError("CSV への書き込みに失敗しました (ディスク容量・権限を確認): " + path_);
                writeErrorReported = true;
            }
        }

        next += period;
        std::this_thread::sleep_until(next);
    }
    // ---- 末尾: 記録の完全性を後から確認するための情報 ----
    char durBuf[64];
    std::snprintf(durBuf, sizeof(durBuf), "%.3f", NowSeconds() - startTime_);
    ofs << "# end_rows=" << rows_.load() << "\n";
    ofs << "# end_samples_lost=" << lost_.load() << "\n";
    ofs << "# end_wall_duration_s=" << durBuf << "\n";
    if (footer_) {
        std::string f = footer_();
        size_t s0 = 0;
        while (s0 < f.size()) {
            size_t nl = f.find('\n', s0);
            std::string line = f.substr(s0, nl == std::string::npos ? std::string::npos : nl - s0);
            if (!line.empty()) ofs << "# end_" << line << "\n";
            if (nl == std::string::npos) break;
            s0 = nl + 1;
        }
    }
    ofs.flush();
    if (!ofs) setError("CSV への書き込みに失敗しました: " + path_);
    ofs.close();
}
