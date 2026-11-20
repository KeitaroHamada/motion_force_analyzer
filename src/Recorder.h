// Recorder.h
// 記録: 全チャンネルの「全サンプル」を CSV へ書く(別スレッド、描画をブロックしない)。
//
// CSV 形式 (v2, イベント行):
//   # MotionForceAnalyzer CSV v2 ...       ← '#' で始まるメタデータ行(同期設定など)
//   time_s,<ch0>,<ch0>_t,<ch1>,<ch1>_t,...
//   各行 = ある時刻 time_s に取得されたサンプル。その時刻にサンプルがある
//   チャンネルだけ値が入り、それ以外は空欄。NatNet の1フレーム(全ボーンの X/Y/Z)や
//   GL7000 の1サンプル(Force.V/N)は同じ時刻なので同じ行にまとまる。
//   <ch>_t は time_s と同じ値(旧形式との互換のため残している)。
//
// 旧形式(v1)は「一定周期で各チャンネルの最新値を1行に並べる」方式だったため、
// 記録周期より速いソースの取りこぼしや、遅いソースの重複行が生じていた。
//
// 行は時刻順に並ぶよう、到着の遅いソース(GL7000 の FIFO 等)を待つため
// 一定時間(holdback)保留してから書き出す。

#pragma once
#include <string>
#include <thread>
#include <atomic>
#include <vector>
#include "DataBus.h"

class Recorder {
public:
    Recorder(DataBus& bus);
    ~Recorder();

    // 記録開始。metadata は "key=value" を改行区切りで渡すと "# key=value" 行として先頭に書く
    bool start(const std::string& path, const std::string& metadata = "");
    void stop();
    bool recording() const { return recording_.load(); }
    std::string path() const { return path_; }
    size_t rowsWritten() const { return rows_.load(); }
    // リングバッファの上書きで記録できなかったサンプル数(通常 0)
    size_t samplesLost() const { return lost_.load(); }

private:
    void loop();

    DataBus&          bus_;
    std::thread       thread_;
    std::atomic<bool> recording_{false};
    std::string       path_;
    std::string       metadata_;
    int                   nCh_ = 0;      // 記録開始時のチャンネル数(CSV の列)
    std::vector<uint64_t> cursor_;       // チャンネルごとの読み出し位置
    std::atomic<size_t> rows_{0};
    std::atomic<size_t> lost_{0};
};
