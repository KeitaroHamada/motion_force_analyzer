// DataBus.cpp
#include "DataBus.h"
#include <algorithm>

static std::chrono::steady_clock::time_point g_start = std::chrono::steady_clock::now();

double NowSeconds() {
    auto now = std::chrono::steady_clock::now();
    return std::chrono::duration<double>(now - g_start).count();
}

// ---------- Channel ----------
Channel::Channel(const std::string& name, size_t capacity)
    : name_(name), capacity_(capacity)
{
    buf_.resize(capacity_);
}

void Channel::push(double t, double v) {
    std::lock_guard<std::mutex> lk(mtx_);
    buf_[head_] = Sample{ t, v };
    head_ = (head_ + 1) % capacity_;
    if (count_ < capacity_) count_++;
    seq_++;
}

uint64_t Channel::seq() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return seq_;
}

uint64_t Channel::readSince(uint64_t& cursor, std::vector<Sample>& out) const {
    std::lock_guard<std::mutex> lk(mtx_);
    uint64_t oldest = seq_ - count_;
    uint64_t skipped = 0;
    if (cursor < oldest) { skipped = oldest - cursor; cursor = oldest; }
    for (uint64_t s = cursor; s < seq_; ++s) {
        size_t back = (size_t)(seq_ - s);                 // 1 = 最新
        out.push_back(buf_[(head_ + capacity_ - back) % capacity_]);
    }
    cursor = seq_;
    return skipped;
}

size_t Channel::size() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return count_;
}

bool Channel::latest(Sample& out) const {
    std::lock_guard<std::mutex> lk(mtx_);
    if (count_ == 0) return false;
    size_t last = (head_ + capacity_ - 1) % capacity_;
    out = buf_[last];
    return true;
}

void Channel::snapshot(std::vector<double>& outT, std::vector<double>& outV,
                       double sinceSeconds, double untilSeconds) const {
    std::lock_guard<std::mutex> lk(mtx_);
    outT.clear();
    outV.clear();
    if (count_ == 0) return;

    outT.reserve(count_);
    outV.reserve(count_);

    // 最も古い要素から順にたどる
    size_t start = (head_ + capacity_ - count_) % capacity_;
    for (size_t i = 0; i < count_; ++i) {
        const Sample& s = buf_[(start + i) % capacity_];
        if (sinceSeconds >= 0.0 && s.t < sinceSeconds) continue;
        if (untilSeconds >= 0.0 && s.t > untilSeconds) continue;
        outT.push_back(s.t);
        outV.push_back(s.v);
    }
}

// ---------- DataBus ----------
int DataBus::addChannel(const std::string& name, size_t capacity) {
    std::lock_guard<std::mutex> lk(mtx_);
    for (size_t i = 0; i < channels_.size(); ++i)
        if (channels_[i]->name() == name) return (int)i;
    channels_.emplace_back(std::make_unique<Channel>(name, capacity));
    return (int)channels_.size() - 1;
}

int DataBus::findChannel(const std::string& name) const {
    std::lock_guard<std::mutex> lk(mtx_);
    for (size_t i = 0; i < channels_.size(); ++i)
        if (channels_[i]->name() == name) return (int)i;
    return -1;
}

void DataBus::push(int channelIdx, double t, double v) {
    // channels_ のサイズは起動時に確定していれば mtx 不要にできるが、安全側でロック
    std::unique_lock<std::mutex> lk(mtx_);
    if (channelIdx < 0 || channelIdx >= (int)channels_.size()) return;
    Channel* ch = channels_[channelIdx].get();
    lk.unlock();
    ch->push(t, v);
}

int DataBus::channelCount() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return (int)channels_.size();
}

Channel* DataBus::channel(int idx) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (idx < 0 || idx >= (int)channels_.size()) return nullptr;
    return channels_[idx].get();
}

const Channel* DataBus::channel(int idx) const {
    std::lock_guard<std::mutex> lk(mtx_);
    if (idx < 0 || idx >= (int)channels_.size()) return nullptr;
    return channels_[idx].get();
}

std::string DataBus::channelName(int idx) const {
    std::lock_guard<std::mutex> lk(mtx_);
    if (idx < 0 || idx >= (int)channels_.size()) return "";
    return channels_[idx]->name();
}
