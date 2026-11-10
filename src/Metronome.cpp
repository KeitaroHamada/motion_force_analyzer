// Metronome.cpp
#include "Metronome.h"
#include "DataBus.h"   // NowSeconds()

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>

#include <chrono>
#include <cmath>

namespace {

// 指定周波数・長さのクリック音を PCM16 mono WAV(インメモリ)として生成する。
// 指数減衰エンベロープ + 立ち上がりフェードでポップノイズを防ぐ。
std::vector<uint8_t> buildClickWav(double freqHz, double durMs,
                                    double sampleRate = 44100.0, double gain = 0.6) {
    size_t nSamples = static_cast<size_t>(sampleRate * durMs / 1000.0);
    std::vector<int16_t> pcm(nSamples);
    for (size_t i = 0; i < nSamples; ++i) {
        double t = static_cast<double>(i) / sampleRate;
        double envelope = std::exp(-t * 40.0);
        double fadeIn = std::min(1.0, static_cast<double>(i) / 50.0);
        double s = std::sin(2.0 * 3.14159265358979323846 * freqHz * t) * envelope * fadeIn * gain;
        pcm[i] = static_cast<int16_t>(s * 32767.0);
    }

    uint32_t dataBytes = static_cast<uint32_t>(pcm.size() * sizeof(int16_t));
    uint32_t riffBytes = 36 + dataBytes;

    std::vector<uint8_t> wav;
    wav.reserve(44 + dataBytes);
    auto putStr = [&](const char* s) { wav.insert(wav.end(), s, s + 4); };
    auto putU32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) wav.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xFF)); };
    auto putU16 = [&](uint16_t v) { for (int i = 0; i < 2; ++i) wav.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xFF)); };

    putStr("RIFF"); putU32(riffBytes); putStr("WAVE");
    putStr("fmt "); putU32(16);
    putU16(1);                                       // PCM
    putU16(1);                                       // mono
    putU32(static_cast<uint32_t>(sampleRate));
    putU32(static_cast<uint32_t>(sampleRate) * 2);    // byte rate (blockAlign=2)
    putU16(2);                                        // block align
    putU16(16);                                       // bits per sample
    putStr("data"); putU32(dataBytes);

    const uint8_t* p = reinterpret_cast<const uint8_t*>(pcm.data());
    wav.insert(wav.end(), p, p + dataBytes);
    return wav;
}

} // namespace

Metronome::Metronome() {
    clickWav_  = buildClickWav(1400.0, 35.0);              // 通常拍: 高めの短いクリック
    accentWav_ = buildClickWav(900.0, 70.0, 44100.0, 0.85); // サイクル区切り: 低めで少し長め
}

Metronome::~Metronome() { stop(); }

void Metronome::start(double bpm) {
    if (running_.load()) return;
    setBpm(bpm);
    running_.store(true);
    thread_ = std::thread(&Metronome::loop, this);
}

void Metronome::stop() {
    if (!running_.load()) return;
    running_.store(false);
    if (thread_.joinable()) thread_.join();
}

void Metronome::setBpm(double bpm) {
    if (bpm < 20.0) bpm = 20.0;
    if (bpm > 220.0) bpm = 220.0;
    bpm_.store(bpm);
}

void Metronome::playClick(bool accent) {
    const std::vector<uint8_t>& wav = accent ? accentWav_ : clickWav_;
    // SND_MEMORY: インメモリ WAV / SND_ASYNC: 非同期(スレッドをブロックしない)
    PlaySoundW(reinterpret_cast<LPCWSTR>(wav.data()), nullptr,
               SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}

void Metronome::loop() {
    using clock = std::chrono::steady_clock;
    auto next = clock::now();
    while (running_.load()) {
        double bpm = bpm_.load();
        if (bpm < 20.0) bpm = 20.0;
        auto interval = std::chrono::duration_cast<clock::duration>(
            std::chrono::duration<double>(60.0 / bpm));

        uint64_t idx = beatCount_.fetch_add(1) + 1;
        int cycle = cycleLength_.load();
        bool accent = (cycle > 0) && (idx % static_cast<uint64_t>(cycle) == 0);

        lastBeatTime_.store(NowSeconds());
        lastAccent_.store(accent);
        playClick(accent);

        next += interval;
        while (running_.load() && clock::now() < next) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }
}
