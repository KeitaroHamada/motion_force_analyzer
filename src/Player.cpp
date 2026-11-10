// Player.cpp
#include "Player.h"
#include <fstream>
#include <sstream>
#include <algorithm>

static std::vector<std::string> splitCsv(const std::string& line) {
    std::vector<std::string> out;
    std::string cur;
    std::stringstream ss(line);
    while (std::getline(ss, cur, ',')) out.push_back(cur);
    // 末尾が空の場合の対応
    if (!line.empty() && line.back() == ',') out.push_back("");
    return out;
}

bool Player::load(const std::string& path) {
    std::ifstream ifs(path);
    if (!ifs) return false;

    names_.clear(); time_.clear(); timeNorm_.clear(); values_.clear(); sampleTimes_.clear();

    std::string line;
    // ヘッダ
    if (!std::getline(ifs, line)) return false;
    auto header = splitCsv(line);
    if (header.size() < 2) return false;
    // header[0] = "time_s", 以降は "<name>,<name>_t" のペア(Recorderが出力する形式)。
    // 値列のインデックス(cols内)を覚えておき、対応する _t 列と併せて読む。
    std::vector<size_t> valueCol; // cols 内のインデックス(値)
    for (size_t i = 1; i < header.size(); ++i) {
        bool isTimeCol = header[i].size() > 2 &&
                         header[i].compare(header[i].size() - 2, 2, "_t") == 0;
        if (isTimeCol) continue; // _t 列は名前一覧には出さない
        names_.push_back(header[i]);
        valueCol.push_back(i);
    }
    values_.resize(names_.size());
    sampleTimes_.resize(names_.size());

    // データ行
    while (std::getline(ifs, line)) {
        if (line.empty()) continue;
        auto cols = splitCsv(line);
        if (cols.empty()) continue;

        double t = 0.0;
        try { t = std::stod(cols[0]); } catch (...) { continue; }
        time_.push_back(t);

        for (size_t c = 0; c < names_.size(); ++c) {
            size_t vi = valueCol[c];
            size_t ti = vi + 1; // Recorder は値の直後に _t を書く
            double v = 0.0, st = t; // _t が無い/空なら time_s で代用
            if (vi < cols.size() && !cols[vi].empty()) {
                try { v = std::stod(cols[vi]); } catch (...) { v = 0.0; }
            }
            if (ti < cols.size() && !cols[ti].empty()) {
                try { st = std::stod(cols[ti]); } catch (...) { st = t; }
            }
            values_[c].push_back(v);
            sampleTimes_[c].push_back(st);
        }
    }

    if (time_.empty()) return false;

    double t0 = time_.front();
    timeNorm_.resize(time_.size());
    for (size_t i = 0; i < time_.size(); ++i) timeNorm_[i] = time_[i] - t0;
    return true;
}

void Player::slice(int c, double uptoSec,
                   std::vector<double>& outT, std::vector<double>& outV) const {
    outT.clear(); outV.clear();
    if (c < 0 || c >= (int)values_.size()) return;
    for (size_t i = 0; i < timeNorm_.size(); ++i) {
        if (timeNorm_[i] > uptoSec) break;
        outT.push_back(timeNorm_[i]);
        outV.push_back(values_[c][i]);
    }
}

double Player::valueAt(int c, double sec) const {
    if (c < 0 || c >= (int)values_.size() || timeNorm_.empty()) return 0.0;
    // 最近傍(二分探索)
    auto it = std::lower_bound(timeNorm_.begin(), timeNorm_.end(), sec);
    size_t idx = (size_t)(it - timeNorm_.begin());
    if (idx >= timeNorm_.size()) idx = timeNorm_.size() - 1;
    return values_[c][idx];
}
