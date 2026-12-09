// DataBus.h
// 中央データストア。
// 各データソース(NatNet, GL7000)がサンプルを push し、
// UI / 記録 / 解析スレッドが読む。
//
// 設計:
//   * チャンネルごとに固定長リングバッファを持つ。
//   * サンプルには「共通時刻(steady_clock 由来の秒)」を付ける。
//   * 書き込みは1チャンネルにつき単一プロデューサ(各ソーススレッド)を想定。
//   * 読み込み(UI)はスナップショットをコピーして使う → 描画中に壊れない。
//   * ロックは短時間の spinlock/mutex を使うが、コピーは軽いので実害は小さい。

#pragma once
#include <array>
#include <vector>
#include <string>
#include <mutex>
#include <atomic>
#include <cstdint>
#include <chrono>
#include <memory>

// 全体で共有する単調増加クロック(秒)。
// アプリ起動時を 0 とする。
double NowSeconds();

// 1サンプル = (時刻, 値)
struct Sample {
    double t;   // 秒 (NowSeconds 基準)
    double v;   // 値
};

// 1チャンネル分のリングバッファ
class Channel {
public:
    explicit Channel(const std::string& name, size_t capacity = 200000);

    void   push(double t, double v);
    // 描画用に最新 N 点(または全部)を time/value 配列にコピー
    // 時刻が [sinceSeconds, untilSeconds] のサンプルをコピーする
    // (since < 0 なら下限なし、until < 0 なら上限なし)。
    // Live の表示遅延では until = 現在 - 遅延 を渡し、全ソースがそろった区間だけ描く
    void   snapshot(std::vector<double>& outT, std::vector<double>& outV,
                    double sinceSeconds = -1.0, double untilSeconds = -1.0) const;
    size_t size() const;
    std::string name() const { return name_; }

    // 最新値(統計・数値表示用)
    bool latest(Sample& out) const;

    // これまでに push された総サンプル数(通し番号)。記録の読み出し位置に使う
    uint64_t seq() const;
    // cursor 以降に push されたサンプルを out に追記し、cursor を最新に進める。
    // リングバッファから既に上書きされた分は飛ばす(戻り値: 飛ばした点数)。
    uint64_t readSince(uint64_t& cursor, std::vector<Sample>& out) const;

private:
    std::string           name_;
    size_t                capacity_;
    mutable std::mutex    mtx_;
    std::vector<Sample>   buf_;      // リングバッファ
    size_t                head_ = 0; // 次に書く位置
    size_t                count_ = 0;
    uint64_t              seq_ = 0;  // 総 push 数
};

// 複数チャンネルをまとめる
class DataBus {
public:
    // チャンネルを登録して index を返す。既存名なら既存 index。
    int  addChannel(const std::string& name, size_t capacity = 200000);
    int  findChannel(const std::string& name) const;

    void push(int channelIdx, double t, double v);

    int         channelCount() const;
    Channel*    channel(int idx);
    const Channel* channel(int idx) const;
    std::string channelName(int idx) const;

private:
    mutable std::mutex                    mtx_;
    std::vector<std::unique_ptr<Channel>> channels_;
};
