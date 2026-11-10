// Player.h
// 記録した CSV を読み込み、時間軸に沿って再生する。
// UI 側は現在再生位置に対応するデータをグラフに出す。

#pragma once
#include <string>
#include <vector>

class Player {
public:
    // CSV 読み込み。成功すれば true。
    bool load(const std::string& path);
    bool loaded() const { return !time_.empty(); }

    int         channelCount() const { return (int)names_.size(); }
    std::string channelName(int c) const {
        return (c >= 0 && c < (int)names_.size()) ? names_[c] : "";
    }

    double duration() const {
        return time_.empty() ? 0.0 : (time_.back() - time_.front());
    }
    size_t rowCount() const { return time_.size(); }

    // 全区間の time 配列(先頭を 0 に正規化したもの)
    const std::vector<double>& times() const { return timeNorm_; }
    // c 番目チャンネルの値配列
    const std::vector<double>& values(int c) const {
        static std::vector<double> empty;
        if (c < 0 || c >= (int)values_.size()) return empty;
        return values_[c];
    }

    // 再生位置(秒, 0..duration)までのサブ配列を outT/outV に入れる
    void slice(int c, double uptoSec,
               std::vector<double>& outT, std::vector<double>& outV) const;

    // 現在位置での値(補間なし・最近傍)
    double valueAt(int c, double sec) const;

    // c 番目チャンネルが実際にサンプルを取得した元の時刻(<name>_t 列)。
    // 記録ループのポーリング時刻(time_s/times())とは別の、遅延解析用の時刻。
    const std::vector<double>& sampleTimes(int c) const {
        static std::vector<double> empty;
        if (c < 0 || c >= (int)sampleTimes_.size()) return empty;
        return sampleTimes_[c];
    }

private:
    std::vector<std::string>          names_;       // チャンネル名(time を除く)
    std::vector<double>               time_;        // 元の time_s
    std::vector<double>               timeNorm_;    // 先頭 0 正規化
    std::vector<std::vector<double>>  values_;      // [channel][row]
    std::vector<std::vector<double>>  sampleTimes_; // [channel][row] 元のサンプル時刻(<name>_t)
};
