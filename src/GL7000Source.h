// GL7000Source.h
// Graphtec GL7000 データロガーに USB (gtcusbr.dll) 経由で接続し、
// アンプ入力チャンネルの電圧を "Force.V"/"Force.N" として DataBus に push する。
// 専用スレッドで ":MEAS:OUTP:ONECSV?" をポーリングし続ける。
//
// gtcusbr.dll は 64bit 版のみ提供され、対応する import lib (.lib) が
// SDK に含まれていないため、実行時に LoadLibrary/GetProcAddress で
// 関数を解決する(静的リンクしない)。

#pragma once
#include <string>
#include <thread>
#include <atomic>
#include "DataBus.h"

class GL7000Source {
public:
    GL7000Source(DataBus& bus);
    ~GL7000Source();

    // channel: アンプ入力指定 (例 "CH1-1" = Analog Unit1 CH1)
    // range:   入力レンジ (例 "1V", "500MV")
    // sampleInterval: ":DATA:SAMP" に渡すサンプル間隔 (例 "10MS")
    bool start(const std::string& channel = "CH1-1",
               const std::string& range = "1V",
               const std::string& sampleInterval = "10MS");
    void stop();

    bool connected() const { return connected_.load(); }
    std::string idn() const { return idn_; }
    std::string lastError() const { return lastError_; }

    // 力の校正: Force.N = (V - zeroOffsetV) * voltToNewton
    // voltToNewton が 0 なら Force.N は push しない。UI スレッドから書くので atomic。
    void setForceCalibration(double voltToNewton) { voltToNewton_.store(voltToNewton); }
    void setZeroOffset(double zeroOffsetV)        { zeroOffsetV_.store(zeroOffsetV); }
    // 実測した系の残留遅延 [s]。サンプル時刻から差し引く
    void setTimeOffset(double sec)                { timeOffset_.store(sec); }

    int chVolt  = -1;   // Force.V
    int chForce = -1;   // Force.N

private:
    bool loadDll();
    bool rawWrite(const std::string& s);
    bool rawReadLine(std::string& out, unsigned long timeoutMs);
    bool sendCommand(const std::string& cmd);
    bool sendQuery(const std::string& cmd, std::string& response);
    void pollLoop();

    DataBus&          bus_;
    void*             device_ = nullptr;   // HANDLE (gtcusbr)
    std::thread       thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> connected_{false};

    std::atomic<double> voltToNewton_{0.0};  // [N/V]
    std::atomic<double> zeroOffsetV_{0.0};   // 無負荷時の電圧 [V]
    std::atomic<double> timeOffset_{0.0};    // 残留遅延 [s]
    std::string idn_;
    std::string lastError_;
};
