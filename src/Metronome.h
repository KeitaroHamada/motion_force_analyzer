// Metronome.h
// 心肺蘇生(胸骨圧迫)のペース維持用メトロノーム。
// 指定 BPM で専用スレッドがクリック音を鳴らす(UI スレッドをブロックしない)。
// N 拍ごと(既定 30 = 30:2 の圧迫回数)にアクセント音を鳴らし、換気のタイミングを知らせる。
// UI はビート番号/時刻をポーリングして視覚的な点滅表示に使う。

#pragma once
#include <atomic>
#include <cstdint>
#include <thread>
#include <vector>

class Metronome {
public:
    Metronome();
    ~Metronome();

    void start(double bpm);
    void stop();
    bool running() const { return running_.load(); }

    void   setBpm(double bpm);
    double bpm() const { return bpm_.load(); }

    // 何拍ごとにアクセント音を鳴らすか(0 で無効)。
    void setCycleLength(int beats) { cycleLength_.store(beats < 0 ? 0 : beats); }
    int  cycleLength() const { return cycleLength_.load(); }

    void resetCount() { beatCount_.store(0); }

    // 直近ビートの通し番号(1始まり、まだ鳴っていなければ 0)と時刻(NowSeconds 基準)。
    uint64_t beatCount() const { return beatCount_.load(); }
    double   lastBeatTime() const { return lastBeatTime_.load(); }
    bool     lastBeatWasAccent() const { return lastAccent_.load(); }

private:
    void loop();
    void playClick(bool accent);

    std::thread           thread_;
    std::atomic<bool>     running_{false};
    std::atomic<double>   bpm_{110.0};
    std::atomic<int>      cycleLength_{30};
    std::atomic<uint64_t> beatCount_{0};
    std::atomic<double>   lastBeatTime_{0.0};
    std::atomic<bool>     lastAccent_{false};

    std::vector<uint8_t> clickWav_;   // 通常拍
    std::vector<uint8_t> accentWav_;  // サイクル区切り拍
};
