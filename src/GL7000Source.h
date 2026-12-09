// GL7000Source.h
// Graphtec GL7000 データロガーに USB (gtcusbr.dll) 経由で接続し、
// アンプ入力チャンネルの電圧を "Force.V"/"Force.N" として DataBus に push する。
//
// 取得方式は2種類:
//   * Fifo (既定): ":MEAS:OUTP:ACK?" で本体の FIFO バッファ(5000点)に溜まった
//     全サンプルをバイナリで受け取る。サンプルの取りこぼし・重複が無く、
//     各サンプルの時刻を「t0 + サンプル番号 × サンプル間隔」で決められるので
//     USB 往復の揺れが時刻に乗らない。t0 は問い合わせの送受信時刻から
//     逐次的に絞り込む(下記 pollFifo のコメント参照)。
//   * Poll (旧方式): ":MEAS:OUTP:ONECSV?" で最新値を1点ずつ問い合わせる。
//     サンプル間隔ぶんの時刻の不確かさと取りこぼし/重複がある。Fifo が使えない
//     場合のフォールバック。
//
// gtcusbr.dll は 64bit 版のみ提供され、対応する import lib (.lib) が
// SDK に含まれていないため、実行時に LoadLibrary/GetProcAddress で
// 関数を解決する(静的リンクしない)。

#pragma once
#include <string>
#include <thread>
#include <atomic>
#include <mutex>
#include <vector>
#include "DataBus.h"

class GL7000Source {
public:
    enum class Mode { Fifo = 0, Poll = 1 };

    GL7000Source(DataBus& bus);
    ~GL7000Source();

    // channel: アンプ入力指定 (例 "CH1-1" = Analog Unit1 CH1)
    // range:   入力レンジ (例 "1V", "500MV")
    // sampleInterval: ":DATA:SAMP" に渡すサンプル間隔 (例 "10MS")
    // mode: 取得方式。Fifo の準備に失敗した場合は自動で Poll に切り替える
    bool start(const std::string& channel = "CH1-1",
               const std::string& range = "1V",
               const std::string& sampleInterval = "10MS",
               Mode mode = Mode::Fifo);
    void stop();

    bool connected() const { return connected_.load(); }
    std::string idn() const { return idn_; }
    std::string lastError() const;
    // 実際に動いている取得方式 (Fifo 指定でもフォールバックで Poll になることがある)
    Mode activeMode() const { return (Mode)activeMode_.load(); }
    // Fifo: t0 推定の不確かさ幅 [s] (下限と上限の差。小さいほど時刻が確か)。未確定なら負
    double timingUncertainty() const { return timingWidth_.load(); }
    // Fifo: 本体 FIFO が溢れてサンプルが失われた回数(検出したら時刻推定をやり直す)
    int overflowCount() const { return overflows_.load(); }

    // 力の校正: Force.N = (V - zeroOffsetV) * voltToNewton
    // voltToNewton が 0 なら Force.N は push しない。UI スレッドから書くので atomic。
    void setForceCalibration(double voltToNewton) { voltToNewton_.store(voltToNewton); }
    void setZeroOffset(double zeroOffsetV)        { zeroOffsetV_.store(zeroOffsetV); }
    // 実測した系の残留遅延 [s]。サンプル時刻から差し引く
    void setTimeOffset(double sec)                { timeOffset_.store(sec); }

    int chVolt  = -1;   // Force.V
    int chForce = -1;   // Force.N

    // ---- 配線確認用のチャンネルスキャン (CLI --gl7000-scan) ----
    // 全アナログチャンネルを DC / range で ON にし、seconds 秒間 FIFO で全チャンネルを読む。
    // 床反力計を押しながら実行し、動いたチャンネルから配線先を特定する。
    // 終了後は計測を止める (チャンネルは ON のまま。通常の start() で対象以外は OFF に戻る)。
    struct ScanResult {
        std::string name;                 // "CH2-3"
        double vmin = 0, vmax = 0, mean = 0;
        size_t n = 0;                     // 有効サンプル数 (OFF / オーバーレンジは除外)
        std::vector<double> binMean;      // binSec ごとの平均 (タイムライン)
    };
    bool scanChannels(const std::string& range, const std::string& sampleInterval,
                      double seconds, double binSec, std::vector<ScanResult>& out);

private:
    bool loadDll();
    bool rawWrite(const std::string& s);
    bool rawReadLine(std::string& out, unsigned long timeoutMs);
    bool rawReadBytes(unsigned char* buf, size_t n, unsigned long timeoutMs);
    bool sendCommand(const std::string& cmd);
    bool sendQuery(const std::string& cmd, std::string& response);
    bool readBinaryBlock(std::vector<unsigned char>& out);   // "#6nnnnnn" + n バイト
    bool setupFifo(const std::string& range, const std::string& sampleInterval);
    void setError(const std::string& e);
    void pushSample(double t, double volt);

    void pollLoop();     // Poll 方式
    void fifoLoop();     // Fifo 方式

    DataBus&          bus_;
    void*             device_ = nullptr;   // HANDLE (gtcusbr)
    std::thread       thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> connected_{false};
    std::atomic<int>  activeMode_{(int)Mode::Fifo};

    // Fifo 用パラメータ (start 時に確定)
    int    targetFlat_   = 0;      // 対象チャンネルの通し番号 (1始まり)
    size_t recordBytes_  = 0;      // 1レコードのバイト数 (:MEAS:OUTP:REC?)
    size_t analogOffset_ = 0;      // レコード内の対象アナログ値のバイト位置
    double fullScaleV_   = 0.0;    // ±20000 カウントに相当する電圧 [V]
    double dtSec_        = 0.0;    // サンプル間隔 [s]
    std::atomic<double> timingWidth_{-1.0};
    std::atomic<int>    overflows_{0};

    std::atomic<double> voltToNewton_{0.0};  // [N/V]
    std::atomic<double> zeroOffsetV_{0.0};   // 無負荷時の電圧 [V]
    std::atomic<double> timeOffset_{0.0};    // 残留遅延 [s]
    std::string idn_;
    mutable std::mutex errMtx_;
    std::string lastError_;
};
