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
    // 力に変換したい場合は係数を設定
    void setForceCalibration(double voltToNewton) { voltToNewton_ = voltToNewton; }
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
    double voltToNewton_ = 0.0;  // 0 なら力チャンネルは電圧をそのまま入れない
};
