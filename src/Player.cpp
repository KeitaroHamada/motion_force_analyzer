// Player.cpp
#include "Player.h"
#include <fstream>
#include <sstream>
#include <algorithm>
#include <cstdlib>

static std::vector<std::string> splitCsv(const std::string& line) {
    std::vector<std::string> out;
    std::string cur;
    std::stringstream ss(line);
    while (std::getline(ss, cur, ',')) out.push_back(cur);
    // 末尾が空の場合の対応
    if (!line.empty() && line.back() == ',') out.push_back("");
    return out;
}

static bool parseDouble(const std::string& s, double& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    out = std::strtod(s.c_str(), &end);
    return end != s.c_str();
}

static std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r");
    size_t b = s.find_last_not_of(" \t\r");
    return (a == std::string::npos) ? "" : s.substr(a, b - a + 1);
}

const std::vector<double>& Player::channelTimes(int c) const {
    static const std::vector<double> empty;
    return (c >= 0 && c < (int)chT_.size()) ? chT_[c] : empty;
}

const std::vector<double>& Player::channelValues(int c) const {
    static const std::vector<double> empty;
    return (c >= 0 && c < (int)chV_.size()) ? chV_[c] : empty;
}

bool Player::load(const std::string& path) {
    std::ifstream ifs(path);
    if (!ifs) return false;

    loaded_ = false;
    names_.clear(); chT_.clear(); chV_.clear(); meta_.clear();
    duration_ = 0.0; rows_ = 0;

    std::string line;
    // メタデータ行 → ヘッダ
    std::vector<std::string> header;
    while (std::getline(ifs, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        if (line[0] == '#') {
            std::string body = trim(line.substr(1));
            size_t eq = body.find('=');
            if (eq != std::string::npos) meta_[trim(body.substr(0, eq))] = trim(body.substr(eq + 1));
            continue;
        }
        header = splitCsv(line);
        break;
    }
    if (header.size() < 2) return false;

    // header[0] = "time_s", 以降は "<name>,<name>_t" のペア(_t が無い旧形式もある)
    std::vector<size_t> valueCol, timeCol;
    for (size_t i = 1; i < header.size(); ++i) {
        const std::string& h = header[i];
        bool isTimeCol = h.size() > 2 && h.compare(h.size() - 2, 2, "_t") == 0;
        if (isTimeCol) continue;
        names_.push_back(h);
        valueCol.push_back(i);
        // 直後の列が "<name>_t" ならサンプル時刻列
        timeCol.push_back((i + 1 < header.size() && header[i + 1] == h + "_t") ? i + 1 : (size_t)-1);
    }
    chT_.resize(names_.size());
    chV_.resize(names_.size());

    double tMin = 1e300, tMax = -1e300;
    while (std::getline(ifs, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        if (line[0] == '#') {   // 末尾の "# end_..." など
            std::string body = trim(line.substr(1));
            size_t eq = body.find('=');
            if (eq != std::string::npos) meta_[trim(body.substr(0, eq))] = trim(body.substr(eq + 1));
            continue;
        }
        auto cols = splitCsv(line);
        double t;
        if (cols.empty() || !parseDouble(cols[0], t)) continue;
        ++rows_;

        for (size_t c = 0; c < names_.size(); ++c) {
            size_t vi = valueCol[c], ti = timeCol[c];
            double v;
            if (vi >= cols.size() || !parseDouble(cols[vi], v)) continue;   // サンプル無し
            double st = t;
            if (ti != (size_t)-1 && ti < cols.size()) parseDouble(cols[ti], st);
            // v1 形式では同じサンプルが複数行に繰り返し書かれている → 時刻が同じなら除く
            if (!chT_[c].empty() && st == chT_[c].back()) continue;
            chT_[c].push_back(st);
            chV_[c].push_back(v);
            tMin = std::min(tMin, st);
            tMax = std::max(tMax, st);
        }
    }
    if (rows_ == 0 || tMin > tMax) return false;

    // 各チャンネルを時刻順に(v2 は書き出し時に整列済みだが、念のため)
    for (size_t c = 0; c < names_.size(); ++c) {
        auto& T = chT_[c];
        auto& V = chV_[c];
        if (!std::is_sorted(T.begin(), T.end())) {
            std::vector<size_t> idx(T.size());
            for (size_t i = 0; i < idx.size(); ++i) idx[i] = i;
            std::stable_sort(idx.begin(), idx.end(), [&](size_t a, size_t b) { return T[a] < T[b]; });
            std::vector<double> T2, V2;
            T2.reserve(T.size()); V2.reserve(V.size());
            for (size_t i : idx) { T2.push_back(T[i]); V2.push_back(V[i]); }
            T.swap(T2); V.swap(V2);
        }
        for (double& x : T) x -= tMin;
    }
    duration_ = tMax - tMin;
    loaded_ = true;
    return true;
}

void Player::slice(int c, double uptoSec,
                   std::vector<double>& outT, std::vector<double>& outV) const {
    outT.clear(); outV.clear();
    if (c < 0 || c >= (int)chT_.size()) return;
    const auto& T = chT_[c];
    size_t n = (size_t)(std::upper_bound(T.begin(), T.end(), uptoSec) - T.begin());
    outT.assign(T.begin(), T.begin() + n);
    outV.assign(chV_[c].begin(), chV_[c].begin() + n);
}
