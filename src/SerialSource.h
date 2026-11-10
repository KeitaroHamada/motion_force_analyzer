// SerialSource.h
// Arduino から "F<value>,<timestamp_ms>\n" を受信し、DataBus に push する。
// 専用スレッドで読み続ける。

#pragma once
#include <string>
#include <thread>
#include <atomic>
#include "DataBus.h"

class SerialSource {
public:
    SerialSource(DataBus& bus);
    ~SerialSource();

    void setAdc(int bits, double vref) { adcBits_ = bits; vref_ = vref; }

    // portName は "COM7" のような形式(内部で \\.\ を付ける)
    bool start(const std::string& portName, int baud = 115200);
    void stop();

    bool connected() const { return connected_.load(); }

    int chRaw = -1;   // 生ADC値
    int chVolt = -1;  // 電圧
    // 力の校正: Force.N = (V - zeroOffsetV) * voltToNewton
    // voltToNewton が 0 なら Force.N は push しない(未校正の値を N として出さない)。
    // UI スレッドから書き、受信スレッドが読むので atomic。
    void setForceCalibration(double voltToNewton) { voltToNewton_.store(voltToNewton); }
    void setZeroOffset(double zeroOffsetV)        { zeroOffsetV_.store(zeroOffsetV); }
    int chForce = -1;

private:
    void readLoop();

    DataBus&          bus_;
    void*             handle_ = nullptr;   // HANDLE
    std::thread       thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> connected_{false};

    int    adcBits_ = 12;
    double vref_    = 3.3;
    std::atomic<double> voltToNewton_{0.0};  // [N/V]
    std::atomic<double> zeroOffsetV_{0.0};   // 無負荷時の電圧 [V]
};
