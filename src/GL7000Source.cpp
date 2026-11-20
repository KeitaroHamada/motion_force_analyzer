// GL7000Source.cpp
#include "GL7000Source.h"
#include <windows.h>
#include <cstdlib>

// gtcusbr.dll の関数シグネチャ (GL7000_SDK/USB/gtcusbr.h より、64bit 版に
// import lib が無いため typedef + GetProcAddress で解決する)
namespace {
    using PFN_GetLastError = DWORD(__stdcall*)(void);
    using PFN_OpenDevice   = HANDLE(__stdcall*)(void);
    using PFN_CloseDevice  = BOOL(__stdcall*)(HANDLE);
    using PFN_ReadDevice   = BOOL(__stdcall*)(HANDLE, LPVOID, DWORD, LPDWORD, DWORD);
    using PFN_WriteDevice  = BOOL(__stdcall*)(HANDLE, LPVOID, DWORD, LPDWORD, DWORD);

    HMODULE          g_mod           = nullptr;
    PFN_GetLastError g_GetLastError  = nullptr;
    PFN_OpenDevice   g_OpenDevice    = nullptr;
    PFN_CloseDevice  g_CloseDevice   = nullptr;
    PFN_ReadDevice   g_ReadDevice    = nullptr;
    PFN_WriteDevice  g_WriteDevice   = nullptr;
}

GL7000Source::GL7000Source(DataBus& bus) : bus_(bus) {
    chVolt  = bus_.addChannel("Force.V");
    chForce = bus_.addChannel("Force.N");
}

GL7000Source::~GL7000Source() {
    stop();
}

bool GL7000Source::loadDll() {
    if (g_mod) return true;
    g_mod = LoadLibraryA("gtcusbr.dll");
    if (!g_mod) {
        lastError_ = "gtcusbr.dll のロードに失敗しました";
        return false;
    }
    g_GetLastError = (PFN_GetLastError)GetProcAddress(g_mod, "GtcUSBr_GetLastError");
    g_OpenDevice   = (PFN_OpenDevice)  GetProcAddress(g_mod, "GtcUSBr_OpenDevice");
    g_CloseDevice  = (PFN_CloseDevice) GetProcAddress(g_mod, "GtcUSBr_CloseDevice");
    g_ReadDevice   = (PFN_ReadDevice)  GetProcAddress(g_mod, "GtcUSBr_ReadDevice");
    g_WriteDevice  = (PFN_WriteDevice) GetProcAddress(g_mod, "GtcUSBr_WriteDevice");
    if (!g_OpenDevice || !g_CloseDevice || !g_ReadDevice || !g_WriteDevice) {
        lastError_ = "gtcusbr.dll のエクスポート関数解決に失敗しました";
        return false;
    }
    return true;
}

bool GL7000Source::rawWrite(const std::string& s) {
    DWORD written = 0;
    BOOL ok = g_WriteDevice((HANDLE)device_, (LPVOID)s.data(), (DWORD)s.size(), &written, 5000);
    return ok && written == s.size();
}

// GL7000 IF コマンドの応答は '\n' (または '\0') 終端、'\r' は無視。
// Graphtec 純正サンプル (UsbSocket.cpp::UsbRead) と同じ 1byte ずつの読み出し方式。
bool GL7000Source::rawReadLine(std::string& out, unsigned long timeoutMs) {
    out.clear();
    for (;;) {
        char c;
        DWORD read = 0;
        if (!g_ReadDevice((HANDLE)device_, &c, 1, &read, timeoutMs) || read == 0) {
            return false;
        }
        if (c == '\r') continue;
        if (c == '\n' || c == '\0') return true;
        out.push_back(c);
        if (out.size() > 4096) return false;   // オーバラン
    }
}

bool GL7000Source::sendCommand(const std::string& cmd) {
    return rawWrite(cmd + "\r\n");
}

bool GL7000Source::sendQuery(const std::string& cmd, std::string& response) {
    if (!sendCommand(cmd)) return false;
    return rawReadLine(response, 10000);
}

bool GL7000Source::start(const std::string& channel, const std::string& range,
                          const std::string& sampleInterval) {
    if (running_.load()) return false;
    if (!loadDll()) return false;

    HANDLE h = g_OpenDevice();
    if (h == INVALID_HANDLE_VALUE || h == nullptr) {
        lastError_ = "GL7000 が見つかりません(USB接続/ドライバを確認してください)";
        connected_.store(false);
        return false;
    }
    device_ = h;

    sendCommand("*CLS");
    sendQuery("*IDN?", idn_);

    // ":MEAS:OUTP:ONECSV?" はOFFになっていない(=有効な)全チャンネルを
    // 固定順で1行のCSVに並べて返す。対象チャンネル以外を有効なままにすると
    // 先頭フィールドが対象チャンネルの値にならず、別チャンネル(ノイズ等)を
    // 読んでしまうため、対象以外は明示的にOFFにしてCSVを1チャンネルに絞る。
    //
    // チャンネル総数はユニット構成(何ユニット×何chか)によって機種ごとに
    // 異なる(実機では 70ch = 7ユニット×10ch だった)ため固定値では決め打ちせず、
    // ":INFO:CH?" で総数を取得し、対象チャンネルの flat 番号は
    // ":AMP:<channel>?" の応答 (例 ":AMP:CH13:INP DC;..." ) から読み取る。
    {
        std::string infoResp;
        int totalCh = 0;
        if (sendQuery(":INFO:CH?", infoResp)) {
            size_t sp = infoResp.find(' ');
            if (sp != std::string::npos) totalCh = std::atoi(infoResp.c_str() + sp + 1);
        }

        std::string ampResp;
        int targetFlat = 0;
        if (sendQuery(":AMP:" + channel + "?", ampResp)) {
            size_t p = ampResp.find("CH");
            if (p != std::string::npos) targetFlat = std::atoi(ampResp.c_str() + p + 2);
        }

        if (totalCh > 0 && targetFlat > 0) {
            for (int i = 1; i <= totalCh; ++i) {
                if (i != targetFlat)
                    sendCommand(":AMP:CH" + std::to_string(i) + ":INP OFF");
            }
        }
    }

    sendCommand(":AMP:" + channel + ":INP DC");
    sendCommand(":AMP:" + channel + ":RANG " + range);
    sendCommand(":DATA:SAMP " + sampleInterval);
    sendCommand(":MEAS:START");

    connected_.store(true);
    running_.store(true);
    thread_ = std::thread(&GL7000Source::pollLoop, this);
    return true;
}

void GL7000Source::stop() {
    running_.store(false);
    if (thread_.joinable()) thread_.join();
    if (device_) {
        sendCommand(":MEAS:STOP");
        g_CloseDevice((HANDLE)device_);
        device_ = nullptr;
    }
    connected_.store(false);
}

void GL7000Source::pollLoop() {
    std::string line;
    while (running_.load()) {
        if (!sendQuery(":MEAS:OUTP:ONECSV?", line)) {
            Sleep(2);
            continue;
        }
        // 応答例: "+1.000,-0.500,2010,LLLLLLLL,LLLL,LLLL"
        // 先頭カンマ区切りの1フィールド目が対象アンプCHの電圧値[V]。
        double volt = std::atof(line.c_str());
        double now = NowSeconds() - timeOffset_.load();
        bus_.push(chVolt, now, volt);
        double k = voltToNewton_.load();
        if (k != 0.0)
            bus_.push(chForce, now, (volt - zeroOffsetV_.load()) * k);
    }
}
