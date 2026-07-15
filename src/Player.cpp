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

    names_.clear(); time_.clear(); timeNorm_.clear(); values_.clear();

    std::string line;
    // ヘッダ
    if (!std::getline(ifs, line)) return false;
    auto header = splitCsv(line);
    if (header.size() < 2) return false;
    // header[0] = "time_s", 以降がチャンネル名
    for (size_t i = 1; i < header.size(); ++i) names_.push_back(header[i]);
    values_.resize(names_.size());

    // データ行
    while (std::getline(ifs, line)) {
        if (line.empty()) continue;
        auto cols = splitCsv(line);
        if (cols.empty()) continue;

        double t = 0.0;
        try { t = std::stod(cols[0]); } catch (...) { continue; }
        time_.push_back(t);

        for (size_t c = 0; c < names_.size(); ++c) {
            double v = 0.0;
            if (c + 1 < cols.size() && !cols[c + 1].empty()) {
                try { v = std::stod(cols[c + 1]); } catch (...) { v = 0.0; }
            }
            values_[c].push_back(v);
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
