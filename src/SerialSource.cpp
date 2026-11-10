// SerialSource.cpp
#include "SerialSource.h"
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <string>

SerialSource::SerialSource(DataBus& bus) : bus_(bus) {
    chRaw   = bus_.addChannel("Force.raw");
    chVolt  = bus_.addChannel("Force.V");
    chForce = bus_.addChannel("Force.N");
}

SerialSource::~SerialSource() {
    stop();
}

bool SerialSource::start(const std::string& portName, int baud) {
    std::string full = "\\\\.\\" + portName;   // "\\.\COM7"
    HANDLE h = CreateFileA(full.c_str(), GENERIC_READ, 0, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        connected_.store(false);
        return false;
    }

    DCB dcb{};
    dcb.DCBlength = sizeof(dcb);
    GetCommState(h, &dcb);
    dcb.BaudRate = baud;
    dcb.ByteSize = 8;
    dcb.Parity   = NOPARITY;
    dcb.StopBits = ONESTOPBIT;
    dcb.fDtrControl = DTR_CONTROL_ENABLE;
    SetCommState(h, &dcb);

    COMMTIMEOUTS to{};
    to.ReadIntervalTimeout         = 20;
    to.ReadTotalTimeoutConstant    = 20;
    to.ReadTotalTimeoutMultiplier  = 0;
    SetCommTimeouts(h, &to);

    handle_ = h;
    connected_.store(true);
    running_.store(true);
    thread_ = std::thread(&SerialSource::readLoop, this);
    return true;
}

void SerialSource::stop() {
    running_.store(false);
    if (thread_.joinable()) thread_.join();
    if (handle_) {
        CloseHandle((HANDLE)handle_);
        handle_ = nullptr;
    }
    connected_.store(false);
}

void SerialSource::readLoop() {
    HANDLE h = (HANDLE)handle_;
    std::string acc;      // 行アキュムレータ
    char rd[512];
    int maxCode = (1 << adcBits_) - 1;

    while (running_.load()) {
        DWORD n = 0;
        if (!ReadFile(h, rd, sizeof(rd), &n, nullptr)) {
            // 読み取りエラー
            Sleep(5);
            continue;
        }
        if (n == 0) continue;

        for (DWORD i = 0; i < n; ++i) {
            char c = rd[i];
            if (c == '\r') continue;
            if (c == '\n') {
                // 1行完成: "F<value>,<ts>"
                if (!acc.empty() && acc[0] == 'F') {
                    // 受信時刻をこのスレッドで打つ(遅延を UI に閉じ込める)
                    double now = NowSeconds();
                    const char* p = acc.c_str() + 1;
                    int raw = std::atoi(p);
                    // カンマ以降は Arduino タイムスタンプ(今は未使用)
                    double volt = (double)raw / maxCode * vref_;
                    bus_.push(chRaw,  now, (double)raw);
                    bus_.push(chVolt, now, volt);
                    double k = voltToNewton_.load();
                    if (k != 0.0)
                        bus_.push(chForce, now, (volt - zeroOffsetV_.load()) * k);
                }
                acc.clear();
            } else {
                if (acc.size() < 64) acc.push_back(c);
                else acc.clear();  // オーバラン → 再同期
            }
        }
    }
}
