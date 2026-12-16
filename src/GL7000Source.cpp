// GL7000Source.cpp
#include "GL7000Source.h"
#include <windows.h>
#include <cstdlib>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cctype>
#include <algorithm>
#include <cmath>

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

    std::string upper(std::string s) {
        for (auto& c : s) c = (char)std::toupper((unsigned char)c);
        return s;
    }
    bool endsWith(const std::string& s, const char* suf) {
        size_t n = std::strlen(suf);
        return s.size() >= n && s.compare(s.size() - n, n, suf) == 0;
    }

    // 電圧レンジ文字列 → フルスケール(±20000カウント)に相当する電圧 [V]。
    // データ受信関連仕様書(4): 例 1V レンジは 測定値÷2÷10000 → 20000 で 1.0V。
    // どの系列(1/2/5)でも 20000 カウント = レンジ値になる。"1-5V" は 5V 相当。
    double parseRangeVolts(const std::string& rangeIn) {
        std::string r = upper(rangeIn);
        size_t dash = r.find('-');
        if (dash != std::string::npos) r = r.substr(dash + 1);
        double num = std::atof(r.c_str());
        if (num <= 0.0) return 0.0;
        if (endsWith(r, "MV")) return num * 1e-3;
        if (endsWith(r, "V"))  return num;
        return 0.0;   // 温度・ひずみ等は未対応
    }

    // サンプル間隔文字列 ("10MS", "1S", "500US", "1MIN") → 秒
    double parseIntervalSec(const std::string& sIn) {
        std::string s = upper(sIn);
        double num = std::atof(s.c_str());
        if (num <= 0.0) return 0.0;
        if (endsWith(s, "US"))  return num * 1e-6;
        if (endsWith(s, "MS"))  return num * 1e-3;
        if (endsWith(s, "MIN")) return num * 60.0;
        if (endsWith(s, "H"))   return num * 3600.0;
        if (endsWith(s, "S"))   return num;
        return 0.0;
    }

    // "CH2-3" → 13 (アナログユニットは 1 ユニット 10ch)。"CH13" 形式もそのまま受け付ける。
    int channelToFlat(const std::string& chIn) {
        std::string ch = upper(chIn);
        size_t p = ch.find("CH");
        if (p == std::string::npos) return 0;
        const char* s = ch.c_str() + p + 2;
        char* end = nullptr;
        long a = std::strtol(s, &end, 10);
        if (end == s || a <= 0) return 0;
        if (*end == '-') {
            const char* s2 = end + 1;
            long b = std::strtol(s2, &end, 10);
            if (end == s2 || b <= 0 || b > 10) return 0;
            return (int)((a - 1) * 10 + b);
        }
        return (int)a;
    }

    // ":MEAS:OUTP:STAT 3,3,0" のような応答から、空白以降のカンマ区切り数値を取り出す
    std::vector<long long> parseNumbers(const std::string& resp) {
        std::vector<long long> out;
        size_t sp = resp.rfind(' ');
        std::string body = (sp == std::string::npos) ? resp : resp.substr(sp + 1);
        size_t start = 0;
        while (start <= body.size()) {
            size_t c = body.find(',', start);
            std::string tok = body.substr(start, c == std::string::npos ? std::string::npos : c - start);
            if (!tok.empty()) out.push_back(std::atoll(tok.c_str()));
            if (c == std::string::npos) break;
            start = c + 1;
        }
        return out;
    }
}

bool GL7000Source::parsePlateSpec(const std::string& specIn, std::vector<PlateSpec>& out, std::string* err) {
    out.clear();
    std::string spec;
    for (char c : specIn) if (!std::isspace((unsigned char)c)) spec += c;
    auto fail = [&](const std::string& e) { if (err) *err = e; out.clear(); return false; };
    size_t start = 0;
    while (start < spec.size()) {
        size_t c = spec.find(',', start);
        std::string tok = spec.substr(start, c == std::string::npos ? std::string::npos : c - start);
        start = (c == std::string::npos) ? spec.size() : c + 1;
        if (tok.empty()) continue;
        PlateSpec p;
        if (tok.back() == '+') { p.sum = true; tok.pop_back(); }
        size_t eq = tok.find('=');
        p.ch = upper(eq == std::string::npos ? tok : tok.substr(0, eq));
        if (eq != std::string::npos) p.label = tok.substr(eq + 1);
        if (channelToFlat(p.ch) <= 0) return fail("チャンネル指定を解釈できません: " + p.ch);
        for (char ch : p.label)
            if (!(std::isalnum((unsigned char)ch) || ch == '_'))
                return fail("ラベルは英数字と _ だけにしてください: " + p.label);
        if (p.label == "V" || p.label == "N") return fail("ラベル V / N は使えません");
        for (const auto& q : out) {
            if (channelToFlat(q.ch) == channelToFlat(p.ch)) return fail("チャンネルが重複しています: " + p.ch);
            if (!p.label.empty() && q.label == p.label) return fail("ラベルが重複しています: " + p.label);
        }
        out.push_back(p);
    }
    if (out.empty()) return fail("チャンネルが指定されていません");
    if ((int)out.size() > kMaxPlates) return fail("チャンネルは " + std::to_string(kMaxPlates) + " 個までです");
    if (out.size() > 1)
        for (size_t i = 0; i < out.size(); ++i)
            if (out[i].label.empty()) out[i].label = "P" + std::to_string(i + 1);   // 複数ならラベル必須
    if (err) err->clear();
    return true;
}

static bool singleUnlabeled(const std::vector<GL7000Source::PlateSpec>& ps) {
    return ps.size() == 1 && ps[0].label.empty();
}
std::string GL7000Source::plateVoltName(const std::vector<PlateSpec>& ps, int i) {
    return singleUnlabeled(ps) ? std::string("Force.V") : "Force." + ps[i].label + ".V";
}
std::string GL7000Source::plateForceName(const std::vector<PlateSpec>& ps, int i) {
    return singleUnlabeled(ps) ? std::string("Force.N") : "Force." + ps[i].label + ".N";
}

GL7000Source::GL7000Source(DataBus& bus) : bus_(bus) {
    chVolt  = bus_.addChannel("Force.V");
    chForce = bus_.addChannel("Force.N");
}

GL7000Source::~GL7000Source() {
    stop();
}

void GL7000Source::setError(const std::string& e) {
    std::lock_guard<std::mutex> lk(errMtx_);
    lastError_ = e;
}

std::string GL7000Source::lastError() const {
    std::lock_guard<std::mutex> lk(errMtx_);
    return lastError_;
}

bool GL7000Source::loadDll() {
    if (g_mod) return true;
    g_mod = LoadLibraryA("gtcusbr.dll");
    if (!g_mod) {
        setError("gtcusbr.dll のロードに失敗しました");
        return false;
    }
    g_GetLastError = (PFN_GetLastError)GetProcAddress(g_mod, "GtcUSBr_GetLastError");
    g_OpenDevice   = (PFN_OpenDevice)  GetProcAddress(g_mod, "GtcUSBr_OpenDevice");
    g_CloseDevice  = (PFN_CloseDevice) GetProcAddress(g_mod, "GtcUSBr_CloseDevice");
    g_ReadDevice   = (PFN_ReadDevice)  GetProcAddress(g_mod, "GtcUSBr_ReadDevice");
    g_WriteDevice  = (PFN_WriteDevice) GetProcAddress(g_mod, "GtcUSBr_WriteDevice");
    if (!g_OpenDevice || !g_CloseDevice || !g_ReadDevice || !g_WriteDevice) {
        setError("gtcusbr.dll のエクスポート関数解決に失敗しました");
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

// ちょうど n バイト読む(部分読み出しは繰り返す)
bool GL7000Source::rawReadBytes(unsigned char* buf, size_t n, unsigned long timeoutMs) {
    size_t got = 0;
    while (got < n) {
        DWORD read = 0;
        if (!g_ReadDevice((HANDLE)device_, buf + got, (DWORD)(n - got), &read, timeoutMs) || read == 0)
            return false;
        got += read;
    }
    return true;
}

bool GL7000Source::sendCommand(const std::string& cmd) {
    return rawWrite(cmd + "\r\n");
}

bool GL7000Source::sendQuery(const std::string& cmd, std::string& response) {
    if (!sendCommand(cmd)) return false;
    return rawReadLine(response, 10000);
}

// バイナリ応答: ASCII ヘッダ "#6nnnnnn" (8バイト, 改行なし) + nnnnnn バイトのデータ。
// データの後ろにも改行は付かない(Graphtec 純正 C# サンプル BinaryData.cs と同じ読み方)。
bool GL7000Source::readBinaryBlock(std::vector<unsigned char>& out) {
    unsigned char hdr[8];
    if (!rawReadBytes(hdr, 8, 5000)) return false;
    if (hdr[0] != '#' || hdr[1] != '6') return false;
    size_t n = 0;
    for (int i = 2; i < 8; ++i) {
        if (!std::isdigit(hdr[i])) return false;
        n = n * 10 + (hdr[i] - '0');
    }
    out.resize(n);
    if (n == 0) return true;
    return rawReadBytes(out.data(), n, 5000);
}

bool GL7000Source::setupFifo(const std::string& range, const std::string& sampleInterval) {
    if (nPlates_ <= 0) { setError("FIFO: 対象チャンネル番号を取得できませんでした"); return false; }

    fullScaleV_ = parseRangeVolts(range);
    if (fullScaleV_ <= 0.0) { setError("FIFO: 電圧レンジを解釈できません: " + range); return false; }

    dtSec_ = parseIntervalSec(sampleInterval);
    // 1ms より速いと本体が最大/最小に圧縮して送るので、1点=1サンプルの前提が崩れる
    if (dtSec_ < 1e-3) { setError("FIFO: サンプル間隔は 1ms 以上にしてください: " + sampleInterval); return false; }

    std::string rec;
    if (!sendQuery(":MEAS:OUTP:REC?", rec)) { setError("FIFO: :MEAS:OUTP:REC? に応答がありません"); return false; }
    std::vector<long long> nums = parseNumbers(rec);
    if (nums.empty() || nums[0] <= 0) { setError("FIFO: レコード長を解釈できません: " + rec); return false; }
    recordBytes_ = (size_t)nums[0];

    // レコードの先頭はアナログ CH1-1, CH1-2, ... の順に 2 バイトずつ (OFF の CH も含む)
    for (int i = 0; i < nPlates_; ++i)
        if ((size_t)(flat_[i] - 1) * 2 + 2 > recordBytes_) { setError("FIFO: レコード長とチャンネル番号が矛盾しています"); return false; }

    // バッファをクリア (応答は "#6000000"、改行なし)
    if (!sendCommand(":MEAS:OUTP:CLR?")) return false;
    std::vector<unsigned char> dummy;
    if (!readBinaryBlock(dummy)) { setError("FIFO: :MEAS:OUTP:CLR? の応答が不正です"); return false; }
    return true;
}

bool GL7000Source::start(const std::string& channel, const std::string& range,
                          const std::string& sampleInterval, Mode mode) {
    if (running_.load()) return false;
    setError("");
    if (!loadDll()) return false;

    HANDLE h = g_OpenDevice();
    if (h == INVALID_HANDLE_VALUE || h == nullptr) {
        setError("GL7000 が見つかりません(USB接続/ドライバを確認してください)");
        connected_.store(false);
        return false;
    }
    device_ = h;

    sendCommand("*CLS");
    sendQuery("*IDN?", idn_);

    // ---- 対象チャンネル (板) ----
    std::string perr;
    if (!parsePlateSpec(channel, plates_, &perr)) {
        setError(perr);
        g_CloseDevice((HANDLE)device_);
        device_ = nullptr;
        return false;
    }
    nPlates_ = (int)plates_.size();
    singlePlate_ = singleUnlabeled(plates_);
    anySum_ = false;
    for (int i = 0; i < nPlates_; ++i) {
        // "CH2-3" (ユニット2 の CH3) → (2-1)*10+3 = 13。
        // 実機 (GL7000 fw 2.20) の ":AMP:CH2-3?" 応答は ":AMP:CH2-3:INP DC;..." と
        // ユニット-CH 形式をそのまま返すので、応答の "CH" 直後を atoi すると 2 になってしまう
        // (以前はこれで別チャンネルを対象と誤認していた)。指定文字列から直接求め、
        // 応答は問い合わせが通ることの確認にだけ使う。
        flat_[i] = channelToFlat(plates_[i].ch);
        chV_[i] = bus_.addChannel(plateVoltName(plates_, i));
        chN_[i] = bus_.addChannel(plateForceName(plates_, i));
        if (!singlePlate_ && plates_[i].sum) anySum_ = true;
    }
    {
        std::string infoResp;
        int totalCh = 0;
        if (sendQuery(":INFO:CH?", infoResp)) {
            size_t sp = infoResp.find(' ');
            if (sp != std::string::npos) totalCh = std::atoi(infoResp.c_str() + sp + 1);
        }
        for (int i = 0; i < nPlates_; ++i) {
            std::string ampResp;
            if (!sendQuery(":AMP:" + plates_[i].ch + "?", ampResp) || ampResp.find("CH") == std::string::npos)
                setError("チャンネル指定 " + plates_[i].ch + " に GL7000 が応答しません");
        }
        // ":MEAS:OUTP:ONECSV?" はOFFになっていない(=有効な)全チャンネルを
        // 通し番号順に1行のCSVに並べて返す。対象以外を有効なままにすると別チャンネル
        // (ノイズ等) を読んでしまうため、対象以外は明示的に OFF にする。
        // (FIFO のバイナリレコードは ON/OFF に関係なく全チャンネル分が入る)
        // チャンネル総数はユニット構成で変わる (実機は 70ch = 7ユニット×10ch) ので ":INFO:CH?" で取る。
        if (totalCh > 0) {
            for (int f = 1; f <= totalCh; ++f) {
                bool target = false;
                for (int i = 0; i < nPlates_; ++i) target = target || (flat_[i] == f);
                if (!target) sendCommand(":AMP:CH" + std::to_string(f) + ":INP OFF");
            }
        }
    }
    for (int i = 0; i < nPlates_; ++i) {
        sendCommand(":AMP:" + plates_[i].ch + ":INP DC");
        sendCommand(":AMP:" + plates_[i].ch + ":RANG " + range);
    }
    sendCommand(":DATA:SAMP " + sampleInterval);
    sendCommand(":MEAS:START");

    Mode use = mode;
    if (use == Mode::Fifo && !setupFifo(range, sampleInterval)) {
        setError(lastError() + " → Poll(ONECSV) 方式で取得します");
        use = Mode::Poll;
    }
    activeMode_.store((int)use);
    timingWidth_.store(-1.0);
    overflows_.store(0);

    connected_.store(true);
    running_.store(true);
    thread_ = std::thread(use == Mode::Fifo ? &GL7000Source::fifoLoop : &GL7000Source::pollLoop, this);
    return true;
}

// ------------------------------------------------------------
// 配線確認用スキャン (全アナログチャンネルを読む)
// ------------------------------------------------------------
bool GL7000Source::scanChannels(const std::string& range, const std::string& sampleInterval,
                                double seconds, double binSec, std::vector<ScanResult>& out) {
    out.clear();
    if (running_.load()) { setError("scan: 取得中は実行できません"); return false; }
    if (!loadDll()) return false;
    HANDLE h = g_OpenDevice();
    if (h == INVALID_HANDLE_VALUE || h == nullptr) {
        setError("GL7000 が見つかりません(USB接続/ドライバを確認してください)");
        return false;
    }
    device_ = h;
    auto finish = [&](bool ok) {
        sendCommand(":MEAS:STOP");
        g_CloseDevice((HANDLE)device_);
        device_ = nullptr;
        return ok;
    };

    sendCommand("*CLS");
    sendQuery("*IDN?", idn_);
    std::string infoResp;
    int totalCh = 0;
    if (sendQuery(":INFO:CH?", infoResp)) {
        size_t sp = infoResp.find(' ');
        if (sp != std::string::npos) totalCh = std::atoi(infoResp.c_str() + sp + 1);
    }
    if (totalCh <= 0) { setError("scan: :INFO:CH? からチャンネル数を取得できません: " + infoResp); return finish(false); }

    fullScaleV_ = parseRangeVolts(range);
    dtSec_ = parseIntervalSec(sampleInterval);
    if (fullScaleV_ <= 0.0 || dtSec_ < 1e-3) { setError("scan: レンジ/サンプル間隔を解釈できません"); return finish(false); }

    // 全チャンネルを ON。fw 2.20 で通ることを確認済みのユニット-CH 形式で指定する
    out.resize(totalCh);
    for (int i = 1; i <= totalCh; ++i) {
        std::string ch = "CH" + std::to_string((i - 1) / 10 + 1) + "-" + std::to_string((i - 1) % 10 + 1);
        out[i - 1].name = ch;
        sendCommand(":AMP:" + ch + ":INP DC");
        sendCommand(":AMP:" + ch + ":RANG " + range);
    }
    sendCommand(":DATA:SAMP " + sampleInterval);
    sendCommand(":MEAS:START");

    std::string rec;
    if (!sendQuery(":MEAS:OUTP:REC?", rec)) { setError("scan: :MEAS:OUTP:REC? に応答がありません"); return finish(false); }
    std::vector<long long> nums = parseNumbers(rec);
    if (nums.empty() || nums[0] < totalCh * 2) { setError("scan: レコード長を解釈できません: " + rec); return finish(false); }
    recordBytes_ = (size_t)nums[0];
    std::vector<unsigned char> blk;
    if (!sendCommand(":MEAS:OUTP:CLR?") || !readBinaryBlock(blk)) { setError("scan: CLR? 失敗"); return finish(false); }

    const size_t nBins = (size_t)std::max(1.0, std::ceil(seconds / binSec));
    std::vector<std::vector<double>> binSum(totalCh, std::vector<double>(nBins, 0.0));
    std::vector<std::vector<size_t>> binCnt(totalCh, std::vector<size_t>(nBins, 0));
    std::vector<double> sum(totalCh, 0.0);
    for (auto& r : out) { r.vmin = 1e300; r.vmax = -1e300; }

    unsigned long long k = 0;
    const unsigned long long kEnd = (unsigned long long)(seconds / dtSec_);
    // 70ch の設定に十数秒かかるので、計測が本当に始まった時点を知らせる (押し始めの合図)
    std::printf("=== SAMPLING STARTED: press the plates now (%.0f s) ===\n", seconds);
    std::fflush(stdout);
    while (k < kEnd) {
        if (!sendCommand(":MEAS:OUTP:ACK?") || !readBinaryBlock(blk)) { setError("scan: ACK? 失敗"); return finish(false); }
        if (blk.size() % recordBytes_ != 0) { setError("scan: レコード長が不正"); return finish(false); }
        size_t n = blk.size() / recordBytes_;
        for (size_t j = 0; j < n && k < kEnd; ++j, ++k) {
            size_t bin = std::min(nBins - 1, (size_t)((double)k * dtSec_ / binSec));
            const unsigned char* r0 = blk.data() + j * recordBytes_;
            for (int c = 0; c < totalCh; ++c) {
                int16_t raw = (int16_t)(((uint16_t)r0[c * 2] << 8) | r0[c * 2 + 1]);
                if (raw > 30000 || raw < -30000) continue;   // OFF / オーバーレンジ
                double v = (double)raw / 20000.0 * fullScaleV_;
                ScanResult& s = out[c];
                s.vmin = std::min(s.vmin, v);
                s.vmax = std::max(s.vmax, v);
                sum[c] += v;
                ++s.n;
                binSum[c][bin] += v;
                ++binCnt[c][bin];
            }
        }
        if (n == 0) Sleep(5);
    }
    for (int c = 0; c < totalCh; ++c) {
        ScanResult& s = out[c];
        if (s.n == 0) { s.vmin = s.vmax = 0.0; }
        s.mean = s.n ? sum[c] / (double)s.n : 0.0;
        s.binMean.resize(nBins);
        for (size_t b = 0; b < nBins; ++b)
            s.binMean[b] = binCnt[c][b] ? binSum[c][b] / (double)binCnt[c][b] : 0.0;
    }
    return finish(true);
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

void GL7000Source::pushSample(double t, const double* vals, const bool* valid) {
    double sumV = 0.0, sumN = 0.0;
    bool sumOk = anySum_, sumNOk = anySum_;
    for (int i = 0; i < nPlates_; ++i) {
        const bool inSum = anySum_ && plates_[i].sum;
        if (!valid[i]) { if (inSum) sumOk = sumNOk = false; continue; }
        bus_.push(chV_[i], t, vals[i]);
        double k = voltToNewton_[i].load();
        if (k != 0.0) {
            double n = (vals[i] - zeroOffsetV_[i].load()) * k;
            bus_.push(chN_[i], t, n);
            if (inSum) sumN += n;
        } else if (inSum) {
            sumNOk = false;
        }
        if (inSum) sumV += vals[i];
    }
    // 合計 (板ごとの k が違うと Force.V の合計は物理量として意味が薄い。Force.N を使う)
    if (sumOk)  bus_.push(chVolt, t, sumV);
    if (sumNOk) bus_.push(chForce, t, sumN);
}

// ------------------------------------------------------------
// Poll 方式 (":MEAS:OUTP:ONECSV?")
// ------------------------------------------------------------
void GL7000Source::pollLoop() {
    std::string line;
    while (running_.load()) {
        double tSend = NowSeconds();
        if (!sendQuery(":MEAS:OUTP:ONECSV?", line)) {
            Sleep(2);
            continue;
        }
        double tRecv = NowSeconds();
        // 応答例: "+1.000,-0.500,2010,LLLLLLLL,LLLL,LLLL"
        // 先頭から ON のアンプ CH の電圧値 [V] が通し番号順に並ぶ (対象以外は OFF にしてある)
        int order[kMaxPlates];
        for (int i = 0; i < nPlates_; ++i) order[i] = i;
        std::sort(order, order + nPlates_, [&](int a, int b) { return flat_[a] < flat_[b]; });
        double vals[kMaxPlates] = {};
        bool   valid[kMaxPlates] = {};
        size_t pos = 0;
        for (int j = 0; j < nPlates_ && pos <= line.size(); ++j) {
            size_t c = line.find(',', pos);
            std::string f = line.substr(pos, c == std::string::npos ? std::string::npos : c - pos);
            char* end = nullptr;
            double v = std::strtod(f.c_str(), &end);
            if (end != f.c_str()) { vals[order[j]] = v; valid[order[j]] = true; }
            if (c == std::string::npos) break;
            pos = c + 1;
        }
        // 本体が値を確定したのは送信〜受信のどこか → 中点を時刻とする
        pushSample(0.5 * (tSend + tRecv) - timeOffset_.load(), vals, valid);
    }
}

// ------------------------------------------------------------
// Fifo 方式 (":MEAS:OUTP:ACK?")
// ------------------------------------------------------------
// サンプル k が本体 FIFO に入った PC 時刻を T(k) = t0 + k*dt とモデル化し、t0 を推定する。
// 1回の ACK? (送信 tSend, ヘッダ受信 tRecv) で n 点 (番号 k0..k0+n-1) を受け取ったとき、
//   * 最後の点 k0+n-1 は本体が応答を作った時点(≦tRecv)で既に FIFO にあった
//       → t0 ≦ tRecv - (k0+n-1)*dt         (上限)
//   * 次の点 k0+n は応答を作った時点(≧tSend)ではまだ無かった
//       → t0 >  tSend - (k0+n)*dt           (下限)
// これを毎回積み重ねて区間 [L, H] を狭め、中点を t0 とする。区間幅は概ね USB 往復時間まで
// 縮まる。水晶の周波数差によるドリフトを許すため、経過時間に応じて区間を少し広げてから
// 交差を取る(100ppm)。A/D から FIFO 格納までの本体内部遅延は一定とみなし、
// 「Force delay」(残留遅延補正)に含めて扱う。
void GL7000Source::fifoLoop() {
    const double kDriftPerSec = 100e-6;
    std::vector<unsigned char> blk;
    blk.reserve(recordBytes_ * 5000);

    unsigned long long k = 0;          // 次に受け取るサンプルの番号
    double L = -1e300, H = 1e300;      // t0 の下限・上限
    bool   haveH = false;
    double lastPollT = 0.0;
    double lastPushedT = -1e300;
    double lastStatT = NowSeconds();
    long long lastBreak = -1;
    bool invalidSeen = false;

    auto resync = [&]() {
        // 応答の読み残しを捨ててバッファをクリアし、番号と推定をやり直す
        std::string junk;
        while (rawReadLine(junk, 50)) {}
        if (sendCommand(":MEAS:OUTP:CLR?")) readBinaryBlock(blk);
        k = 0; L = -1e300; H = 1e300; haveH = false;
        timingWidth_.store(-1.0);
    };

    while (running_.load()) {
        double tSend = NowSeconds();
        if (!sendCommand(":MEAS:OUTP:ACK?")) { Sleep(2); continue; }
        if (!readBinaryBlock(blk)) {
            setError("FIFO: ACK? の応答が不正です。再同期します");
            resync();
            continue;
        }
        double tRecv = NowSeconds();
        if (blk.size() % recordBytes_ != 0) {
            setError("FIFO: 受信バイト数がレコード長の倍数ではありません。再同期します");
            resync();
            continue;
        }
        size_t n = blk.size() / recordBytes_;

        // ---- t0 の区間推定 ----
        if (haveH) {
            double slack = kDriftPerSec * (tRecv - lastPollT);
            L -= slack; H += slack;
        }
        lastPollT = tRecv;
        unsigned long long kNext = k + n;
        double lo = tSend - (double)kNext * dtSec_;
        L = std::max(L, lo);
        if (kNext > 0) {
            double hi = tRecv - (double)(kNext - 1) * dtSec_;
            H = std::min(H, hi);
            haveH = true;
            if (L > H) { L = lo; H = hi; }   // 矛盾(PC のスリープ等)したら今回の観測からやり直す
        }

        if (haveH && n > 0) {
            double t0 = 0.5 * (L + H);
            timingWidth_.store(H - L);
            double off = timeOffset_.load();
            double vals[kMaxPlates];
            bool   valid[kMaxPlates];
            for (size_t j = 0; j < n; ++j) {
                const unsigned char* rec = blk.data() + j * recordBytes_;
                for (int i = 0; i < nPlates_; ++i) {
                    const unsigned char* r = rec + (size_t)(flat_[i] - 1) * 2;
                    int16_t raw = (int16_t)(((uint16_t)r[0] << 8) | r[1]);   // ビッグエンディアン
                    // 正常値は ±20000 (フルスケール) 付近まで。OFF の CH は 32766 (0x7FFE) が入り、
                    // オーバーレンジ等も同様の特殊値になるので、電圧に換算せず捨てる
                    valid[i] = !(raw > 30000 || raw < -30000);
                    vals[i] = (double)raw / 20000.0 * fullScaleV_;
                    if (!valid[i] && !invalidSeen) {
                        setError("FIFO: " + plates_[i].ch + " が無効値(OFF/オーバーレンジ)を返しています");
                        invalidSeen = true;
                    }
                }
                double t = t0 + (double)(k + j) * dtSec_ - off;
                // t0 の更新で時刻が逆行しないようにする(補間・記録が単調増加を前提とするため)
                if (t <= lastPushedT) t = lastPushedT + 1e-6;
                lastPushedT = t;
                pushSample(t, vals, valid);
            }
        }
        k = kNext;

        // ---- FIFO 溢れの監視 (約1秒ごと) ----
        if (tRecv - lastStatT > 1.0) {
            lastStatT = tRecv;
            std::string stat;
            if (sendQuery(":MEAS:OUTP:STAT?", stat)) {
                std::vector<long long> v = parseNumbers(stat);   // BufferSize, DataNo, Break
                if (v.size() >= 3) {
                    if (lastBreak >= 0 && v[2] > lastBreak) {
                        overflows_.fetch_add(1);
                        setError("FIFO: 本体バッファが溢れてデータが欠落しました。再同期します");
                        resync();
                        lastBreak = -1;
                        continue;
                    }
                    lastBreak = v[2];
                }
            }
        }

        if (n == 0) Sleep(1);
    }
}
