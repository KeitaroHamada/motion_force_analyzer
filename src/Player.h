// Player.h
// 記録した CSV を読み込み、時間軸に沿って再生する。
// UI 側は現在再生位置に対応するデータをグラフに出す。
//
// チャンネルごとに「実際にサンプルを取得した時刻と値」の系列を持つ。
//   * v2 形式(イベント行): 値が空欄のセルは「その時刻にサンプル無し」として読み飛ばす
//   * v1 形式(一定周期で最新値を並べた行): <name>_t が前行と同じ値は重複として除く
//     (_t 列が無い古い CSV は time_s をサンプル時刻とみなす)
// '#' で始まる行はメタデータ ("# key=value") として読む。

#pragma once
#include <string>
#include <vector>
#include <map>

class Player {
public:
    // CSV 読み込み。成功すれば true。
    bool load(const std::string& path);
    bool loaded() const { return loaded_; }

    int         channelCount() const { return (int)names_.size(); }
    std::string channelName(int c) const {
        return (c >= 0 && c < (int)names_.size()) ? names_[c] : "";
    }

    // 記録の長さ [s] (全チャンネルの最初のサンプル〜最後のサンプル)
    double duration() const { return duration_; }
    size_t rowCount() const { return rows_; }

    // c 番目チャンネルのサンプル時刻 [s] (記録開始を 0 に正規化) と値
    const std::vector<double>& channelTimes(int c) const;
    const std::vector<double>& channelValues(int c) const;

    // 再生位置(秒, 0..duration)までのサンプルを outT/outV に入れる
    void slice(int c, double uptoSec,
               std::vector<double>& outT, std::vector<double>& outV) const;

    // メタデータ ("# key=value" 行)
    const std::map<std::string, std::string>& metadata() const { return meta_; }

private:
    bool                                loaded_ = false;
    std::vector<std::string>            names_;
    std::vector<std::vector<double>>    chT_;   // [channel][i] 正規化済み時刻
    std::vector<std::vector<double>>    chV_;   // [channel][i] 値
    double                              duration_ = 0.0;
    size_t                              rows_ = 0;
    std::map<std::string, std::string>  meta_;
};
