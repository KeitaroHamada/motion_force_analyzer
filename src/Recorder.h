// Recorder.h
// 記録: 全チャンネルの最新値を一定周期で1行に束ねて CSV へ書く。
// 「ワイド形式」CSV: time, ch0, ch1, ch2, ...
//
// 記録は別スレッドで DataBus をポーリング(描画をブロックしない)。

#pragma once
#include <string>
#include <thread>
#include <atomic>
#include "DataBus.h"

class Recorder {
public:
    Recorder(DataBus& bus);
    ~Recorder();

    // 記録開始。sampleHz は書き出しレート(例: 200)
    bool start(const std::string& path, double sampleHz = 200.0);
    void stop();
    bool recording() const { return recording_.load(); }
    std::string path() const { return path_; }
    size_t rowsWritten() const { return rows_.load(); }

private:
    void loop(double sampleHz);

    DataBus&          bus_;
    std::thread       thread_;
    std::atomic<bool> recording_{false};
    std::string       path_;
    std::atomic<size_t> rows_{0};
};
