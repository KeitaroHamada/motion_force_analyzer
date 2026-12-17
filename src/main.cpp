// main.cpp
// Motion Force Analyzer
//   * リアルタイム表示 (Live)
//   * 記録 → CSV
//   * CSV 読み込み → 再生 (Replay)
//   * X-Y 相関プロット / 統計
//
// UI: Dear ImGui + ImPlot, ウィンドウ: GLFW + OpenGL3
// Full HD / 4K 両対応 (DPI スケーリング)

#include <glad/glad.h>   // vcpkg の imgui[opengl3-binding] が glad を使わない場合は gl3w 等に置換
// もし glad が無い環境なら、以下の GL ローダを imgui のバックエンドに合わせること。

#include <GLFW/glfw3.h>
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include "implot.h"

#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <string>
#include <map>
#include <vector>
#include <algorithm>
#include <fstream>

#include "DataBus.h"
#include "NatNetSource.h"
#include "GL7000Source.h"
#include "Recorder.h"
#include "Player.h"
#include "Metronome.h"
#include "Sync.h"
#include "ImpactAnalysis.h"
#include "CprAnalysis.h"
#include <ctime>
#include <filesystem>

// ---- 衝撃試験解析のチャンネル既定値 ----
// 力: Force.N があればそれ、なければ Force.V。MC: 最初の "*.Y"(Motive は Y 軸が鉛直)
static int findPlayerChannel(const Player& p, const std::string& name) {
    for (int c = 0; c < p.channelCount(); ++c) if (p.channelName(c) == name) return c;
    return -1;
}
static int defaultImpactForceChannel(const Player& p) {
    int c = findPlayerChannel(p, "Force.N");
    return c >= 0 ? c : findPlayerChannel(p, "Force.V");
}
static int defaultImpactMcChannel(const Player& p) {
    for (int c = 0; c < p.channelCount(); ++c) {
        const std::string n = p.channelName(c);
        if (n.size() > 2 && n.compare(n.size() - 2, 2, ".Y") == 0) return c;
    }
    return -1;
}
static double metaDouble(const Player& p, const char* key) {
    auto it = p.metadata().find(key);
    return it == p.metadata().end() ? 0.0 : std::atof(it->second.c_str());
}

// 記録時の遅延設定 (base) に推定遅延 d [s] を足した新しい設定。
// 補正は「サンプル時刻から delay を引く」ので、床反力が d 遅れていれば force に d を足す。
// 負になる場合は MC 側に回して両方 0 以上にする。
static void suggestDelays(double baseMcMs, double baseForceMs, double dSec,
                          double& newMcMs, double& newForceMs) {
    newMcMs = baseMcMs;
    newForceMs = baseForceMs + dSec * 1e3;
    if (newForceMs < 0.0) { newMcMs -= newForceMs; newForceMs = 0.0; }
}

// --impact CSV: GUI を開かずに衝撃試験を解析して JSON を標準出力に出す
static int runImpactCli(const std::string& path, const std::string& mcName,
                        const std::string& forceName) {
    Player p;
    if (!p.load(path)) { std::fprintf(stderr, "cannot load %s\n", path.c_str()); return 1; }
    int cm = mcName.empty()    ? defaultImpactMcChannel(p)    : findPlayerChannel(p, mcName);
    int cf = forceName.empty() ? defaultImpactForceChannel(p) : findPlayerChannel(p, forceName);
    if (cm < 0 || cf < 0) {
        std::fprintf(stderr, "channel not found (mc=%s force=%s)\n",
                     cm < 0 ? (mcName.empty() ? "*.Y" : mcName.c_str()) : "ok",
                     cf < 0 ? (forceName.empty() ? "Force.N/V" : forceName.c_str()) : "ok");
        return 1;
    }
    ImpactResult r = analyzeImpacts(p.channelTimes(cm), p.channelValues(cm),
                                    p.channelTimes(cf), p.channelValues(cf));
    double baseMc = metaDouble(p, "mc_delay_ms"), baseF = metaDouble(p, "force_delay_ms");
    double sugMc = baseMc, sugF = baseF;
    if (r.nValid > 0) suggestDelays(baseMc, baseF, r.medianDelay, sugMc, sugF);
    std::printf("{\n  \"file\": \"%s\",\n  \"mc_channel\": \"%s\",\n  \"force_channel\": \"%s\",\n",
                path.c_str(), p.channelName(cm).c_str(), p.channelName(cf).c_str());
    std::printf("  \"message\": \"%s\",\n  \"events\": [\n", r.message.c_str());
    for (size_t i = 0; i < r.events.size(); ++i) {
        const ImpactEvent& e = r.events[i];
        std::printf("    {\"t_force\": %.6f, \"t_mc\": %.6f, \"mc_ok\": %s, \"delay_ms\": %.3f, \"peak\": %.4f, \"note\": \"%s\"}%s\n",
                    e.tForce, e.tMc, e.mcOk ? "true" : "false", e.delay * 1e3, e.forcePeak,
                    e.note.c_str(), i + 1 < r.events.size() ? "," : "");
    }
    std::printf("  ],\n  \"n_valid\": %d,\n  \"mean_delay_ms\": %.3f,\n  \"sd_delay_ms\": %.3f,\n"
                "  \"median_delay_ms\": %.3f,\n  \"recorded_mc_delay_ms\": %.3f,\n"
                "  \"recorded_force_delay_ms\": %.3f,\n  \"suggested_mc_delay_ms\": %.3f,\n"
                "  \"suggested_force_delay_ms\": %.3f\n}\n",
                r.nValid, r.meanDelay * 1e3, r.sdDelay * 1e3, r.medianDelay * 1e3,
                baseMc, baseF, sugMc, sugF);
    return r.nValid > 0 ? 0 : 2;
}

// ---- 胸骨圧迫 (ばね板) 解析のチャンネル既定値 ----
// 板: 記録時のメタデータ natnet_rigid_bodies の先頭 (無ければ X/Y/Z のそろった最初の接頭辞)
static std::vector<std::string> playerXyzPrefixes(const Player& p) {
    std::vector<std::string> out;
    for (int c = 0; c < p.channelCount(); ++c) {
        const std::string n = p.channelName(c);
        if (n.size() < 3 || n.compare(n.size() - 2, 2, ".X") != 0) continue;
        std::string pre = n.substr(0, n.size() - 2);
        if (findPlayerChannel(p, pre + ".Y") >= 0 && findPlayerChannel(p, pre + ".Z") >= 0) out.push_back(pre);
    }
    return out;
}
static std::string defaultCprPlate(const Player& p) {
    auto pre = playerXyzPrefixes(p);
    auto it = p.metadata().find("natnet_rigid_bodies");
    if (it != p.metadata().end()) {
        std::string first = it->second.substr(0, it->second.find(';'));
        for (const auto& x : pre) if (x == first) return x;
    }
    return pre.empty() ? std::string() : pre.front();
}
// 力: サンプルのある Force.N、無ければ Force.V (校正 k=0 で記録した場合は Force.N が空)
static std::string defaultCprForce(const Player& p) {
    int c = findPlayerChannel(p, "Force.N");
    return (c >= 0 && p.channelTimes(c).size() > 3) ? "Force.N" : "Force.V";
}
static bool runCprOn(const Player& p, const std::string& plate, const std::string& force,
                     const CprParams& prm, CprResult& out, std::string& err) {
    int cx = findPlayerChannel(p, plate + ".X"), cy = findPlayerChannel(p, plate + ".Y");
    int cz = findPlayerChannel(p, plate + ".Z"), cf = findPlayerChannel(p, force);
    if (cx < 0 || cy < 0 || cz < 0) { err = "板のチャンネルが見つかりません: " + plate + ".X/Y/Z"; return false; }
    if (cf < 0) { err = "力のチャンネルが見つかりません: " + force; return false; }
    out = analyzeCpr(p.channelTimes(cx), p.channelValues(cx), p.channelTimes(cy), p.channelValues(cy),
                     p.channelTimes(cz), p.channelValues(cz), p.channelTimes(cf), p.channelValues(cf), prm);
    return true;
}
// 解析結果の出力先: <記録CSV名>_cpr_series.csv / _cpr_cycles.csv / _cpr_summary.json (生データとは別ファイル)
static std::string cprOutPath(const std::string& csv, const char* suffix) {
    std::string base = csv;
    size_t dot = base.find_last_of('.');
    size_t sl = base.find_last_of("/\\");
    if (dot != std::string::npos && (sl == std::string::npos || dot > sl)) base = base.substr(0, dot);
    return base + suffix;
}
static bool exportCpr(const std::string& csv, const CprResult& r, const std::string& plate,
                      const std::string& force, const CprParams& prm, std::string& msg) {
    std::string ps = cprOutPath(csv, "_cpr_series.csv"), pc = cprOutPath(csv, "_cpr_cycles.csv");
    std::string pj = cprOutPath(csv, "_cpr_summary.json");
    bool ok = writeCprSeriesCsv(ps, r) && writeCprCyclesCsv(pc, r);
    std::ofstream j(pj, std::ios::out | std::ios::trunc);
    if (j) {
        char head[512];
        std::snprintf(head, sizeof(head),
            "{\n\"source\": \"%s\",\n\"plate\": \"%s\",\n\"force\": \"%s\",\n"
            "\"params\": {\"grid_hz\": %.1f, \"cutoff_hz\": %.2f, \"vertical_axis\": %s, \"contact_frac\": %.3f, \"cycle_frac\": %.3f},\n\"result\": ",
            csv.c_str(), plate.c_str(), force.c_str(), prm.gridHz, prm.cutoffHz,
            prm.useVerticalAxis ? "true" : "false", prm.contactFrac, prm.cycleFrac);
        std::string body = head;
        for (char& ch : body) if (ch == '\\') ch = '/';
        j << body << cprSummaryJson(r) << "}\n";
    } else ok = false;
    msg = ok ? ("書き出し: " + ps + " / _cpr_cycles.csv / _cpr_summary.json") : ("書き出し失敗: " + ps);
    return ok;
}

// --cpr CSV: GUI を開かずにばね板の解析をして JSON を標準出力に出し、結果の CSV を書く
static int runCprCli(const std::string& path, std::string plate, std::string force, const CprParams& prm) {
    Player p;
    if (!p.load(path)) { std::fprintf(stderr, "cannot load %s\n", path.c_str()); return 1; }
    if (plate.empty()) plate = defaultCprPlate(p);
    if (force.empty()) force = defaultCprForce(p);
    CprResult r;
    std::string err;
    if (!runCprOn(p, plate, force, prm, r, err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
    std::string msg = "解析できなかったので書き出していません";
    if (r.ok) exportCpr(path, r, plate, force, prm, msg);
    std::printf("{\n\"file\": \"%s\",\n\"plate\": \"%s\",\n\"force\": \"%s\",\n\"result\": %s}\n",
                path.c_str(), plate.c_str(), force.c_str(), cprSummaryJson(r).c_str());
    std::fprintf(stderr, "%s\n", msg.c_str());
    return r.ok ? 0 : 2;
}

// 既定の記録先: %USERPROFILE%/Documents/mfa_data/<今日>/<name>
static std::string defaultDataPath(const char* name) {
    std::time_t now = std::time(nullptr);
    std::tm lt{};
    localtime_s(&lt, &now);
    char date[16];
    std::strftime(date, sizeof(date), "%Y-%m-%d", &lt);
    const char* home = std::getenv("USERPROFILE");
    std::string base = home ? (std::string(home) + "/Documents/mfa_data/") : std::string("mfa_data/");
    std::string out = base + date + "/" + name;
    for (char& c : out) if (c == '\\') c = '/';
    return out;
}

// ---- 統計ユーティリティ ----
struct Stats {
    double mean = 0, stdev = 0, mn = 0, mx = 0;
    size_t n = 0;
};
static Stats computeStats(const std::vector<double>& v) {
    Stats s;
    if (v.empty()) return s;
    s.n = v.size();
    double sum = 0, mn = v[0], mx = v[0];
    for (double x : v) { sum += x; mn = std::min(mn, x); mx = std::max(mx, x); }
    s.mean = sum / v.size();
    double acc = 0;
    for (double x : v) acc += (x - s.mean) * (x - s.mean);
    s.stdev = std::sqrt(acc / v.size());
    s.mn = mn; s.mx = mx;
    return s;
}
static double correlation(const std::vector<double>& a, const std::vector<double>& b) {
    size_t n = std::min(a.size(), b.size());
    if (n < 2) return 0.0;
    double ma = 0, mb = 0;
    for (size_t i = 0; i < n; ++i) { ma += a[i]; mb += b[i]; }
    ma /= n; mb /= n;
    double num = 0, da = 0, db = 0;
    for (size_t i = 0; i < n; ++i) {
        double xa = a[i] - ma, xb = b[i] - mb;
        num += xa * xb; da += xa * xa; db += xb * xb;
    }
    if (da == 0 || db == 0) return 0.0;
    return num / std::sqrt(da * db);
}

// ---- アプリ状態 ----
enum class Mode { Live, Replay };

// ---- ヘッドレス自動運転用の CLI 引数 ----
// GUI を手でクリックできない環境(スクリプト起動)から、接続・記録開始・
// 一定時間後の自動停止までを行うためのオプション。指定が無ければ従来通り
// 手動操作の Live 画面が開くだけで、挙動は変わらない。
struct CliArgs {
    std::string gl7000Channel;       // --gl7000-channel CH2-3
    std::string gl7000Range;         // --gl7000-range 1V
    std::string gl7000Sample;        // --gl7000-sample 10MS
    std::string gl7000Mode;          // --gl7000-mode fifo|poll
    // --target SPEC (複数指定可)。"rb:<名前|ID>" / "sk:<スケルトン名|ID>:<ボーン名|ID>"
    std::vector<std::string> targets;
    // 旧形式 (--track/--id/--bone)。1ターゲットに変換して targets に追加する
    bool        trackSet = false;    // --track skeleton|rigidbody
    int         track = 0;
    int         id = 1;              // --id N (rigidBodyId / skeletonId 共通)
    int         bone = 0;            // --bone N (skeleton のボーン配列 index)
    std::string record;              // --record path.csv
    bool        autostart = false;   // --autostart
    bool        durationSet = false; // --duration SEC (指定時に自動停止・自動終了)
    double      duration = 60.0;
    std::string status = "status.json"; // --status path.json ("" で無効)
    bool        calibSet = false;    // --calib K  (力の校正係数 [N/V])
    double      calib = 0.0;
    std::string plateK;              // --plate-k ML=990,R=601 (板ごとの k。ラベル無しの板は ch 名)
    double      weightKg = 55.0;     // --weight-kg M (体重校正の初期値 [kg])
    bool        zeroSet = false;     // --zero-offset V0 (無負荷時の電圧 [V])
    double      zeroOffset = 0.0;
    bool        noExposureTime = false; // --no-exposure-time (MC を受信時刻で記録)
    // --mc-delay-ms (MC の残留遅延補正 [ms])。既定値は 2026-12-09 の衝撃試験 (34 回、
    // Motive 3.1.0 Beta 1 / 露光時刻なし→カメラデータ受信時刻で代用 / GL7000 1MS) の平均 7.65±0.38ms から。
    // Motive の設定・バージョンや機材を変えたら衝撃試験でやり直す
    double      mcDelayMs = 7.5;
    double      forceDelayMs = 0.0;  // --force-delay-ms (床反力の残留遅延補正 [ms])
    double      displayDelayMs = 200.0; // --display-delay-ms (Live 表示を遅らせる量 [ms])
    double      gl7000Scan = 0.0;    // --gl7000-scan SEC (全チャンネルを読んで配線確認、終了)
    std::string impact;             // --impact CSV (衝撃試験を解析して終了)
    std::string impactMc;            // --impact-mc NAME   (既定: 最初の *.Y)
    std::string impactForce;         // --impact-force NAME (既定: Force.N → Force.V)
    std::string cpr;                 // --cpr CSV (ばね板の線形性・パワー・仕事を解析して終了)
    std::string cprPlate;            // --cpr-plate NAME (板の剛体ラベル。既定: 記録時の最初の剛体)
    std::string cprForce;            // --cpr-force NAME (既定: Force.N)
    double      cprCutoff = 10.0;    // --cpr-cutoff HZ (速度・パワー用の低域通過)
    bool        cprVertical = false; // --cpr-axis y (圧迫軸を鉛直に固定。既定 pca)
    bool        noMotiveRecord = false; // --no-motive-record (記録時に Motive の Take 録画を指示しない)
};

static CliArgs parseArgs(int argc, char** argv) {
    CliArgs a;
    for (int i = 1; i < argc; ++i) {
        std::string s = argv[i];
        auto val = [&](const char* def) -> std::string {
            return (i + 1 < argc) ? std::string(argv[++i]) : std::string(def);
        };
        if      (s == "--gl7000-channel") a.gl7000Channel = val("");
        else if (s == "--gl7000-range")   a.gl7000Range = val("");
        else if (s == "--gl7000-sample")  a.gl7000Sample = val("");
        else if (s == "--gl7000-mode")    a.gl7000Mode = val("fifo");
        else if (s == "--serial") {
            val("");
            std::fprintf(stderr, "warning: --serial is no longer supported (Arduino input was removed; force input is GL7000 only)\n");
        }
        else if (s == "--target")     a.targets.push_back(val(""));
        else if (s == "--track")      { a.trackSet = true; a.track = (val("rigidbody") == "skeleton") ? 0 : 1; }
        else if (s == "--id")         a.id = std::atoi(val("1").c_str());
        else if (s == "--bone")       a.bone = std::atoi(val("0").c_str());
        else if (s == "--record")     a.record = val("");
        else if (s == "--record-hz") {
            val("");
            std::fprintf(stderr, "warning: --record-hz is ignored (every sample is now recorded)\n");
        }
        else if (s == "--autostart")  a.autostart = true;
        else if (s == "--duration")   { a.durationSet = true; a.duration = std::atof(val("60").c_str()); }
        else if (s == "--status")     a.status = val("status.json");
        else if (s == "--calib")      { a.calibSet = true; a.calib = std::atof(val("0").c_str()); }
        else if (s == "--plate-k")    a.plateK = val("");
        else if (s == "--weight-kg")  a.weightKg = std::atof(val("55").c_str());
        else if (s == "--zero-offset"){ a.zeroSet = true; a.zeroOffset = std::atof(val("0").c_str()); }
        else if (s == "--no-exposure-time") a.noExposureTime = true;
        else if (s == "--mc-delay-ms")    a.mcDelayMs = std::atof(val("0").c_str());
        else if (s == "--force-delay-ms") a.forceDelayMs = std::atof(val("0").c_str());
        else if (s == "--display-delay-ms") a.displayDelayMs = std::atof(val("200").c_str());
        else if (s == "--gl7000-scan")    a.gl7000Scan = std::atof(val("30").c_str());
        else if (s == "--impact")         a.impact = val("");
        else if (s == "--impact-mc")      a.impactMc = val("");
        else if (s == "--impact-force")   a.impactForce = val("");
        else if (s == "--cpr")            a.cpr = val("");
        else if (s == "--cpr-plate")      a.cprPlate = val("");
        else if (s == "--cpr-force")      a.cprForce = val("");
        else if (s == "--cpr-cutoff")     a.cprCutoff = std::atof(val("10").c_str());
        else if (s == "--cpr-axis")       a.cprVertical = (val("pca") == "y");
        else if (s == "--no-motive-record") a.noMotiveRecord = true;
    }
    if (a.trackSet) {
        a.targets.push_back(a.track == 0
            ? "sk:" + std::to_string(a.id) + ":@" + std::to_string(a.bone)
            : "rb:" + std::to_string(a.id));
    }
    return a;
}

// --gl7000-scan SEC: 全アナログチャンネルを読み、動いたチャンネルを表示して終了 (配線確認用)
static int runGl7000ScanCli(double seconds, const std::string& range, const std::string& sample) {
    const double binSec = 0.5;
    DataBus bus;
    GL7000Source gl(bus);
    std::printf("GL7000 scan: %.0f s, range %s, sample %s ... press the force plates now\n",
                seconds, range.c_str(), sample.c_str());
    std::fflush(stdout);
    std::vector<GL7000Source::ScanResult> res;
    if (!gl.scanChannels(range, sample, seconds, binSec, res)) {
        std::printf("scan failed: %s\n", gl.lastError().c_str());
        return 1;
    }
    std::printf("IDN: %s\n", gl.idn().c_str());
    std::vector<size_t> idx;
    int off = 0;
    for (size_t i = 0; i < res.size(); ++i) {
        if (res[i].n == 0) ++off; else idx.push_back(i);
    }
    std::sort(idx.begin(), idx.end(), [&](size_t a, size_t b) {
        return (res[a].vmax - res[a].vmin) > (res[b].vmax - res[b].vmin);
    });
    std::printf("%d channels, %d without valid samples (OFF/over-range)\n", (int)res.size(), off);
    std::printf("channel   n       min[V]    max[V]    p-p[V]    mean[V]\n");
    for (size_t r = 0; r < idx.size(); ++r) {
        const auto& s = res[idx[r]];
        std::printf("%-8s %7zu %9.4f %9.4f %9.4f %9.4f\n", s.name.c_str(), s.n, s.vmin, s.vmax,
                    s.vmax - s.vmin, s.mean);
    }
    // 振れ幅の大きい上位チャンネルのタイムライン (binSec ごとの平均、ベースラインからの差)
    std::printf("\ntimeline (%.1f s bins, mean - first-bin mean, mV) for top channels:\n", binSec);
    for (size_t r = 0; r < idx.size() && r < 8; ++r) {
        const auto& s = res[idx[r]];
        std::printf("%-8s", s.name.c_str());
        double base = s.binMean.empty() ? 0.0 : s.binMean[0];
        for (double m : s.binMean) std::printf(" %4.0f", (m - base) * 1e3);
        std::printf("\n");
    }
    return 0;
}

int main(int argc, char** argv) {
    CliArgs cli = parseArgs(argc, argv);
    if (!cli.impact.empty()) return runImpactCli(cli.impact, cli.impactMc, cli.impactForce);
    if (!cli.cpr.empty()) {
        CprParams prm;
        prm.cutoffHz = cli.cprCutoff;
        prm.useVerticalAxis = cli.cprVertical;
        return runCprCli(cli.cpr, cli.cprPlate, cli.cprForce, prm);
    }
    if (cli.gl7000Scan > 0.0)
        return runGl7000ScanCli(cli.gl7000Scan,
                                cli.gl7000Range.empty() ? "2V" : cli.gl7000Range,
                                cli.gl7000Sample.empty() ? "10MS" : cli.gl7000Sample);
    // ---- GLFW / OpenGL 初期化 ----
    if (!glfwInit()) { std::fprintf(stderr, "glfwInit failed\n"); return 1; }
    const char* glsl_version = "#version 130";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);

    GLFWwindow* window = glfwCreateWindow(1600, 900, "Motion Force Analyzer", nullptr, nullptr);
    if (!window) { glfwTerminate(); return 1; }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1); // vsync (60 or 144Hz)

    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress)) {
        std::fprintf(stderr, "gladLoadGL failed\n");
        return 1;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImPlot::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    // DPI スケーリング (4K 対応)
    float xscale = 1.0f, yscale = 1.0f;
    glfwGetWindowContentScale(window, &xscale, &yscale);
    float dpi = (xscale > yscale ? xscale : yscale);
    if (dpi < 1.0f) dpi = 1.0f;
    ImGui::GetStyle().ScaleAllSizes(dpi);
    io.FontGlobalScale = dpi;

    ImGui::StyleColorsDark();
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init(glsl_version);

    // ---- データ系 ----
    DataBus       bus;
    NatNetSource  natnet(bus);
    GL7000Source  gl7000(bus);
    Recorder      recorder(bus);
    Player        player;
    Metronome     metronome;

    // UI 状態
    Mode   mode = Mode::Live;
    // 床反力計の実配線 (Analog Unit2 CH3)。複数枚なら "CH2-3=M1+,CH5-3=M2+,CH4-3=Knee,CH3-3=Foot"
    // ('+' の板の合計が Force.N。板ごとは Force.<label>.V/N)
    char   gl7000Channel[160] = "CH2-3";
    char   gl7000Range[16]    = "2V";     // 人が乗ると ~1.06V になり 1V レンジを超えるため 2V
    char   gl7000SampInt[16]  = "10MS";
    int    gl7000Mode = 0;              // 0=FIFO (推奨), 1=Poll (ONECSV)
    // NatNet 追跡ターゲット。CLI 指定分はアセット構成の取得後に解決する
    std::vector<std::string> pendingTargetSpecs = cli.targets;
    std::string targetMsg;
    int    selAsset = 0;    // 追加用コンボ: アセット
    int    selBone  = 0;    // 追加用コンボ: ボーン
    // 既定の記録先は日付フォルダ。同名があれば Recorder が _2, _3 ... を付ける (上書きしない)
    char   csvPath[512]  = "";
    char   loadPath[512] = "";
    std::snprintf(csvPath,  sizeof(csvPath),  "%s", defaultDataPath("cpr01.csv").c_str());
    std::snprintf(loadPath, sizeof(loadPath), "%s", csvPath);
    // 記録開始時に Motive にも Take の録画を指示する (生の 2D/3D マーカーを Motive 側にも残す)
    bool   motiveRecord = !cli.noMotiveRecord;
    bool   motiveRecording = false;   // こちらから StartRecording を送った
    std::string recMsg;               // 記録開始/停止の結果
    std::string motiveTakeName, motiveTakeResult;
    double windowSec     = 10.0;   // 時系列表示の時間窓
    bool   paused        = false;
    // Live 表示の遅延 [ms]。ソースごとに届くまでの遅れ(GL7000 FIFO はまとめて届く)が
    // 違うので、現在 - 遅延 までを描いて全チャンネルの右端と X-Y の対応をそろえる
    double displayDelayMs = cli.displayDelayMs;

    // 力の校正: Force.N = (Force.V - forceZeroV) * forceVoltToNewton
    // 既定値は 2026-12-09 の体重校正 (55.05kg = 539.86N、CH2-3、2V レンジ、2 回の平均) から。
    // V0 は日・レンジで数 mV 変わるので、計測前に無負荷で Zero を押すこと
    double forceVoltToNewton = 610.0; // [N/V] 0 なら Force.N を出さない
    double forceZeroV        = 0.033; // 無負荷時の電圧 [V]
    double zeroAvgSec        = 0.5;   // Zero ボタンで平均を取る区間 [s]
    std::string zeroMsg;
    // 板ごとの校正。Channel 指定を解釈し直したとき、同じラベル (単独なら同じ ch) の値は引き継ぐ。
    // 新しい板の初期値は上の k / V0 (CH2-3 の体重校正値。ほかの板は体重で校正し直すこと)
    struct PlateCal { std::string key; double k; double v0; };
    std::vector<GL7000Source::PlateSpec> plateSpecs;
    std::vector<PlateCal> plateCal;
    std::string plateSpecErr, plateSpecParsed = "\x01";
    double weightKg = cli.weightKg;   // 体重校正: 乗る人の質量 [kg]
    int    weightPlate = 0;
    std::string weightMsg;
    auto plateKey = [](const GL7000Source::PlateSpec& p) { return p.label.empty() ? p.ch : p.label; };
    auto syncPlates = [&]() {
        if (plateSpecParsed == gl7000Channel) return;
        plateSpecParsed = gl7000Channel;
        std::vector<GL7000Source::PlateSpec> ps;
        if (!GL7000Source::parsePlateSpec(gl7000Channel, ps, &plateSpecErr)) return;  // 前の解釈を保つ
        std::vector<PlateCal> cal;
        for (const auto& p : ps) {
            PlateCal c{plateKey(p), forceVoltToNewton, forceZeroV};
            for (const auto& o : plateCal) if (o.key == c.key) c = o;
            cal.push_back(c);
        }
        plateSpecs = ps;
        plateCal = cal;
    };
    auto plateCalString = [&]() {   // メタデータ用 "M1:CH2-3:k=610:v0=0.033:sum;..."
        std::string m;
        for (size_t i = 0; i < plateSpecs.size() && i < plateCal.size(); ++i) {
            char buf[160];
            std::snprintf(buf, sizeof(buf), "%s%s:%s:k=%.6g:v0=%.6g%s", m.empty() ? "" : ";",
                          plateSpecs[i].label.empty() ? "Force" : plateSpecs[i].label.c_str(),
                          plateSpecs[i].ch.c_str(), plateCal[i].k, plateCal[i].v0,
                          plateSpecs[i].sum ? ":sum" : "");
            m += buf;
        }
        return m;
    };

    // 時刻同期の設定
    bool   mcUseExposureTime = !cli.noExposureTime;  // MC のサンプル時刻 = 露光中央時刻
    double mcDelayMs         = cli.mcDelayMs;        // MC の残留遅延 [ms] (実測値を差し引く)
    double forceDelayMs      = cli.forceDelayMs;     // 床反力の残留遅延 [ms]
    natnet.setUseExposureTime(mcUseExposureTime);
    natnet.setTimeOffset(mcDelayMs * 1e-3);
    gl7000.setTimeOffset(forceDelayMs * 1e-3);

    // CLI 引数によるデフォルト値の上書き(ヘッドレス自動運転用)
    if (!cli.gl7000Channel.empty()) std::snprintf(gl7000Channel, sizeof(gl7000Channel), "%s", cli.gl7000Channel.c_str());
    if (!cli.gl7000Range.empty())   std::snprintf(gl7000Range,   sizeof(gl7000Range),   "%s", cli.gl7000Range.c_str());
    if (!cli.gl7000Sample.empty())  std::snprintf(gl7000SampInt, sizeof(gl7000SampInt), "%s", cli.gl7000Sample.c_str());
    if (cli.gl7000Mode == "poll")   gl7000Mode = 1;
    if (!cli.record.empty()) std::snprintf(csvPath, sizeof(csvPath), "%s", cli.record.c_str());
    if (cli.calibSet)        forceVoltToNewton = cli.calib;
    if (cli.zeroSet)         forceZeroV = cli.zeroOffset;
    // 接続直後のサンプルから反映されるよう、ループ前にも一度設定しておく
    // (--calib / --zero-offset は全部の板に同じ値)
    syncPlates();
    if (!plateSpecErr.empty()) std::fprintf(stderr, "--gl7000-channel: %s\n", plateSpecErr.c_str());
    // --plate-k: 板ごとの k を上書き。適用できない項目は警告する
    for (size_t pos = 0; pos < cli.plateK.size();) {
        size_t end = cli.plateK.find(',', pos);
        if (end == std::string::npos) end = cli.plateK.size();
        std::string item = cli.plateK.substr(pos, end - pos);
        pos = end + 1;
        size_t eq = item.find('=');
        double k = eq == std::string::npos ? 0.0 : std::atof(item.c_str() + eq + 1);
        bool found = false;
        if (k > 0.0)
            for (auto& c : plateCal)
                if (c.key == item.substr(0, eq)) { c.k = k; found = true; }
        if (!found) std::fprintf(stderr, "--plate-k: '%s' を適用できません (板のラベル=正の数)\n", item.c_str());
    }
    auto applyPlateCal = [&]() {
        for (size_t i = 0; i < plateCal.size(); ++i)
            gl7000.setPlateCalibration((int)i, plateCal[i].k, plateCal[i].v0);
    };
    applyPlateCal();

    bool   autoConnectIssued  = false;
    bool   autoRecordStarted  = false;
    double autoRecordStartAt  = 0.0;
    double lastStatusWriteAt  = 0.0;

    // メトロノーム状態
    float  metronomeBpm      = 110.0f;  // AHA推奨: 100-120
    int    metronomeCycleLen = 30;      // 30:2 (圧迫30回ごとに換気)

    // 再生状態
    double playPos   = 0.0;
    double playSpeed = 1.0;
    bool   playing   = false;

    // XY 用チャンネル選択
    int xyChX = -1, xyChY = -1;
    double xySyncHz = 100.0;   // X-Y / 相関を計算する共通時刻グリッドの周波数
    double xyMaxGap = 0.1;     // 補間でまたいでよい最大のサンプル間隔 [s]
    std::vector<double> xyT, xs, ys;

    // 衝撃試験の遅延解析 (Replay)
    int          impMcCh = -1, impForceCh = -1;
    ImpactParams impParams;
    ImpactResult impResult;
    bool         impHave = false;       // impResult が今のファイルの結果か
    bool         impShowMarks = true;   // 時系列に検出時刻の縦線を出す
    std::string  impMsg;
    std::vector<double> impMarkF, impMarkM;

    // 胸骨圧迫 (ばね板) 解析 (Replay)
    std::string cprPlate, cprForce;
    CprParams   cprParams;
    CprResult   cprRes;
    bool        cprHave = false;
    std::string cprMsg;
    std::vector<double> cprScX, cprScY, cprFitX, cprFitY, cprPT, cprPP, cprPW;

    // 時系列プロットのY軸レンジ (GL7000等、電圧チャンネルの振れ幅に合わせて固定したい場合用)
    bool   fixedYRange = true;
    double plotYMin = -1.0;
    double plotYMax = 3.0;

    // 時系列プロットのチャンネル表示 ON/OFF。チャンネル名で保持するので
    // Live/Replay を切り替えても同名チャンネルの設定は引き継がれる。未登録は表示。
    std::map<std::string, bool> channelVisible;
    channelVisible["Motive.Frame"] = false;   // フレーム番号は値が大きいので既定で非表示
    auto isVisible = [&](const std::string& name) -> bool& {
        auto it = channelVisible.find(name);
        if (it == channelVisible.end()) it = channelVisible.emplace(name, true).first;
        return it->second;
    };

    // 次の項目 (幅 w) が今の行に収まるなら SameLine する (スケルトン全ボーンでチャンネルが多いとき用)
    auto sameLineIfFits = [](float w) {
        float x2 = ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + w;
        float limit = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
        if (x2 < limit) ImGui::SameLine();
    };

    // スナップショット用バッファ (再利用してアロケーション回避)
    std::vector<double> tA, vA, tB, vB;

    // CSV 先頭に書くメタデータ(後から同期条件・校正条件を確認できるように)
    auto recordMetadata = [&]() {
        std::string m;
        auto kv = [&](const std::string& k, const std::string& v) { m += k + "=" + v + "\n"; };
        kv("mc_exposure_time", mcUseExposureTime ? "1" : "0");
        kv("mc_delay_ms", std::to_string(mcDelayMs));
        kv("natnet_latency_ms", std::to_string(natnet.latencySeconds() * 1e3));
        kv("force_delay_ms", std::to_string(forceDelayMs));
        kv("gl7000_mode", gl7000.activeMode() == GL7000Source::Mode::Fifo ? "fifo" : "poll");
        kv("gl7000_channel", gl7000Channel);
        kv("gl7000_range", gl7000Range);
        kv("gl7000_sample", gl7000SampInt);
        kv("force_calib_n_per_v", std::to_string(plateCal.empty() ? forceVoltToNewton : plateCal[0].k));
        kv("force_zero_offset_v", std::to_string(plateCal.empty() ? forceZeroV : plateCal[0].v0));
        kv("force_plates", plateCalString());   // 板ごとの ch / k / V0 / 合計に入れたか
        std::string tl, rbs, sks;
        for (const auto& t : natnet.targets()) {
            tl += (tl.empty() ? "" : ";") + t.label;
            if (!t.isSkeleton) rbs += (rbs.empty() ? "" : ";") + t.label;
        }
        for (const auto& a : natnet.assets())
            if (a.isSkeleton) sks += (sks.empty() ? "" : ";") + a.name + "(" + std::to_string(a.bones.size()) + " bones)";
        kv("natnet_targets", tl);
        kv("natnet_rigid_bodies", rbs);   // 板の剛体など (CPR 解析の既定)
        kv("natnet_skeletons", sks);
        kv("natnet_connection", natnet.connectionType());
        kv("natnet_skeleton_local_warning", natnet.skeletonLooksLocal() ? "1" : "0");
        kv("motive_take", motiveTakeName);
        kv("motive_take_result", motiveTakeResult);
        {
            std::time_t now = std::time(nullptr);
            std::tm lt{};
            localtime_s(&lt, &now);
            char buf[32];
            std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%S", &lt);
            kv("start_local_time", buf);
        }
        return m;
    };

    // 記録の末尾に書く完全性の情報 (記録スレッドから呼ばれる。値はどれも atomic)
    recorder.setFooterProvider([&]() {
        std::string f;
        f += "gl7000_overflows=" + std::to_string(gl7000.overflowCount()) + "\n";
        f += "natnet_frames_total=" + std::to_string(natnet.framesReceived()) + "\n";
        f += "natnet_frames_dropped_total=" + std::to_string(natnet.framesDropped()) + "\n";
        return f;
    });

    // 記録開始: Motive の Take 録画 (任意) → CSV。Take 名は CSV のファイル名にそろえる
    auto startRecording = [&]() {
        recMsg.clear();
        motiveTakeName.clear();
        motiveTakeResult.clear();
        std::string want = Recorder::uniquePath(csvPath);
        if (motiveRecord && natnet.connected()) {
            motiveTakeName = std::filesystem::u8path(want).stem().u8string();
            int resp = 0;
            std::string err;
            bool ok1 = natnet.sendCommand("SetRecordTakeName," + motiveTakeName, &resp, &err);
            bool ok2 = ok1 && natnet.sendCommand("StartRecording", &resp, &err);
            motiveRecording = ok2;
            motiveTakeResult = ok2 ? ("sent (response " + std::to_string(resp) + ")") : ("failed: " + err);
        } else if (motiveRecord) {
            motiveTakeResult = "not sent (NatNet not connected)";
        }
        if (!recorder.start(want, recordMetadata())) {
            recMsg = "記録を開始できません: " + recorder.lastError();
            if (motiveRecording) { natnet.sendCommand("StopRecording"); motiveRecording = false; }
            return false;
        }
        recMsg = "記録中: " + recorder.path();
        if (motiveRecord) recMsg += "   Motive Take '" + motiveTakeName + "': " + motiveTakeResult;
        return true;
    };
    auto stopRecording = [&]() {
        recorder.stop();
        std::string tail;
        if (motiveRecording) {
            int resp = 0;
            std::string err;
            bool ok = natnet.sendCommand("StopRecording", &resp, &err);
            tail = ok ? "   Motive 録画停止を送信" : ("   Motive 録画停止に失敗: " + err + " (Motive で手動停止)");
            motiveRecording = false;
        }
        std::string e = recorder.lastError();
        recMsg = (e.empty() ? "保存しました: " + recorder.path() + " (" + std::to_string(recorder.rowsWritten()) + " rows, lost " +
                              std::to_string(recorder.samplesLost()) + ")"
                            : "エラー: " + e) + tail;
        std::snprintf(loadPath, sizeof(loadPath), "%s", recorder.path().c_str());
    };

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();

        // ---- ヘッドレス自動運転(--autostart) ----
        // GL7000/NatNet 接続 → 両方つながったら記録開始 → --duration 経過で
        // 記録停止しウィンドウを閉じる、という一連の流れをボタン操作なしで行う。
        // --target 指定は NatNet のアセット構成取得後に解決するので、
        // 解決が終わる(pendingTargetSpecs が空になる)まで記録は始めない。

        // ---- NatNet アセット構成の更新と、CLI 指定ターゲットの解決 ----
        if (natnet.connected() && natnet.assetsChanged()) natnet.refreshAssets();
        if (!pendingTargetSpecs.empty() && natnet.connected() && natnet.hasAssets()) {
            for (const std::string& spec : pendingTargetSpecs) {
                std::string err;
                if (!natnet.addTargetBySpec(spec, &err)) {
                    std::fprintf(stderr, "target error: %s\n", err.c_str());
                    targetMsg = err;
                }
            }
            pendingTargetSpecs.clear();
        }

        if (cli.autostart && mode == Mode::Live) {
            if (!autoConnectIssued) {
                if (!gl7000.connected()) gl7000.start(gl7000Channel, gl7000Range, gl7000SampInt, (GL7000Source::Mode)gl7000Mode);
                if (!natnet.connected()) natnet.start();
                autoConnectIssued = true;
            }
            if (!autoRecordStarted && gl7000.connected() && natnet.connected() &&
                pendingTargetSpecs.empty() && !recorder.recording()) {
                startRecording();
                autoRecordStarted = true;
                autoRecordStartAt = NowSeconds();
            }
            if (autoRecordStarted && cli.durationSet && recorder.recording() &&
                (NowSeconds() - autoRecordStartAt) >= cli.duration) {
                stopRecording();
                glfwSetWindowShouldClose(window, true);
            }
        }

        // ---- 状態ファイル出力(--status, 既定 status.json) ----
        // Claude からはこの GUI を操作できないため、外部プロセスが
        // 接続状況・記録状況・各チャンネル最新値を確認できるように
        // 5Hz 程度でファイルに書き出す。
        if (!cli.status.empty()) {
            double nowStatus = NowSeconds();
            if (nowStatus - lastStatusWriteAt >= 0.2) {
                lastStatusWriteAt = nowStatus;
                std::ofstream sf(cli.status, std::ios::out | std::ios::trunc);
                if (sf) {
                    sf << "{\n";
                    sf << "  \"gl7000_connected\": " << (gl7000.connected() ? "true" : "false") << ",\n";
                    sf << "  \"gl7000_mode\": \"" << (gl7000.activeMode() == GL7000Source::Mode::Fifo ? "fifo" : "poll") << "\",\n";
                    sf << "  \"gl7000_timing_uncertainty_ms\": " << gl7000.timingUncertainty() * 1e3 << ",\n";
                    sf << "  \"gl7000_overflows\": " << gl7000.overflowCount() << ",\n";
                    sf << "  \"natnet_connected\": " << (natnet.connected() ? "true" : "false") << ",\n";
                    sf << "  \"natnet_connection\": \"" << natnet.connectionType() << "\",\n";
                    sf << "  \"natnet_frames\": " << natnet.framesReceived() << ",\n";
                    sf << "  \"natnet_frames_exposure_time\": " << natnet.framesWithExposureTime() << ",\n";
                    sf << "  \"natnet_frames_camera_recv_time\": " << natnet.framesWithCameraRecvTime() << ",\n";
                    sf << "  \"natnet_frames_dropped\": " << natnet.framesDropped() << ",\n";
                    sf << "  \"natnet_skeleton_local_warning\": " << (natnet.skeletonLooksLocal() ? "true" : "false") << ",\n";
                    sf << "  \"natnet_targets\": [";
                    {
                        auto tg = natnet.targets();
                        for (size_t i = 0; i < tg.size(); ++i)
                            sf << (i ? ", " : "") << "\"" << tg[i].label << "\"";
                    }
                    sf << "],\n";
                    sf << "  \"pending_targets\": " << pendingTargetSpecs.size() << ",\n";
                    sf << "  \"natnet_latency_ms\": " << natnet.latencySeconds() * 1e3 << ",\n";
                    sf << "  \"mc_exposure_time\": " << (mcUseExposureTime ? "true" : "false") << ",\n";
                    sf << "  \"mc_delay_ms\": " << mcDelayMs << ",\n";
                    sf << "  \"display_delay_ms\": " << displayDelayMs << ",\n";
                    sf << "  \"force_delay_ms\": " << forceDelayMs << ",\n";
                    sf << "  \"recording\": " << (recorder.recording() ? "true" : "false") << ",\n";
                    sf << "  \"rows_written\": " << recorder.rowsWritten() << ",\n";
                    sf << "  \"samples_lost\": " << recorder.samplesLost() << ",\n";
                    {
                        std::string rp = recorder.path(), re = recorder.lastError(), tk = motiveTakeResult;
                        for (std::string* q : { &rp, &re, &tk })
                            for (char& ch : *q) if (ch == '\\' || ch == '"') ch = '/';
                        sf << "  \"record_path\": \"" << rp << "\",\n";
                        sf << "  \"record_error\": \"" << re << "\",\n";
                        sf << "  \"motive_take_result\": \"" << tk << "\",\n";
                    }
                    sf << "  \"force_calib_n_per_v\": " << (plateCal.empty() ? forceVoltToNewton : plateCal[0].k) << ",\n";
                    sf << "  \"force_zero_offset_v\": " << (plateCal.empty() ? forceZeroV : plateCal[0].v0) << ",\n";
                    sf << "  \"force_plates\": \"" << plateCalString() << "\",\n";
                    sf << "  \"channels\": {\n";
                    int nCh = bus.channelCount();
                    for (int c = 0; c < nCh; ++c) {
                        Sample s{};
                        const Channel* ch = bus.channel(c);
                        bool ok = ch && ch->latest(s);
                        sf << "    \"" << bus.channelName(c) << "\": " << (ok ? s.v : 0.0)
                           << (c + 1 < nCh ? ",\n" : "\n");
                    }
                    sf << "  },\n";
                    // 起動以降の総サンプル数(差分を取ればサンプリングレートや取りこぼしを確認できる)
                    sf << "  \"sample_counts\": {\n";
                    for (int c = 0; c < nCh; ++c) {
                        const Channel* ch = bus.channel(c);
                        sf << "    \"" << bus.channelName(c) << "\": " << (ch ? ch->seq() : 0)
                           << (c + 1 < nCh ? ",\n" : "\n");
                    }
                    sf << "  },\n";
                    sf << "  \"t\": " << nowStatus << "\n";
                    sf << "}\n";
                }
            }
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        // 全画面ドックスペース的に1ウィンドウで構成
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration |
                                 ImGuiWindowFlags_NoMove |
                                 ImGuiWindowFlags_NoBringToFrontOnFocus;
        ImGui::Begin("main", nullptr, flags);

        // ====== 上部: 接続とモード ======
        ImGui::SeparatorText("Connection & Mode");
        if (ImGui::RadioButton("Live", mode == Mode::Live)) mode = Mode::Live;
        ImGui::SameLine();
        if (ImGui::RadioButton("Replay", mode == Mode::Replay)) mode = Mode::Replay;

        if (mode == Mode::Live) {
            // --- 床反力計: GL7000 (USB) 接続 ---
            {
                ImGui::Text("Force (GL7000):");
                ImGui::SameLine();
                ImGui::BeginDisabled(gl7000.connected());
                ImGui::SetNextItemWidth(gl7000Channel[0] && std::strchr(gl7000Channel, ',') ? 300.0f : 100.0f);
                ImGui::InputText("Channel", gl7000Channel, sizeof(gl7000Channel));
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("1 枚: CH2-3 (Force.V / Force.N)\n"
                                      "複数: CH2-3=M1+,CH5-3=M2+,CH4-3=Knee,CH3-3=Foot\n"
                                      "  板ごとに Force.<ラベル>.V/N、'+' を付けた板の合計が Force.N\n"
                                      "  (胸骨圧迫: 模型を載せた 2 枚に '+')。レンジは全 ch 共通");
                syncPlates();
                ImGui::SameLine();
                ImGui::SetNextItemWidth(90);
                ImGui::InputText("Range", gl7000Range, sizeof(gl7000Range));
                ImGui::SameLine();
                ImGui::SetNextItemWidth(90);
                ImGui::InputText("Sample", gl7000SampInt, sizeof(gl7000SampInt));
                ImGui::SameLine();
                ImGui::BeginDisabled(gl7000.connected());
                ImGui::SetNextItemWidth(90);
                ImGui::Combo("Mode", &gl7000Mode, "FIFO\0Poll\0");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("FIFO: 本体バッファから全サンプルを番号付きで取得(推奨、時刻が正確)\n"
                                      "Poll: 最新値を1点ずつ問い合わせ(旧方式、取りこぼし/重複あり)");
                ImGui::EndDisabled();
                ImGui::SameLine();
                if (!gl7000.connected()) {
                    if (ImGui::Button("Connect GL7000"))
                        gl7000.start(gl7000Channel, gl7000Range, gl7000SampInt,
                                     (GL7000Source::Mode)gl7000Mode);
                } else {
                    if (ImGui::Button("Disconnect GL7000")) gl7000.stop();
                }
                ImGui::SameLine();
                ImGui::TextColored(gl7000.connected() ? ImVec4(0,1,0,1) : ImVec4(1,0.4f,0.4f,1),
                                   gl7000.connected() ? "GL7000: OK" : "GL7000: --");
                if (gl7000.connected()) {
                    bool fifo = gl7000.activeMode() == GL7000Source::Mode::Fifo;
                    ImGui::SameLine();
                    ImGui::TextDisabled("[%s]", fifo ? "FIFO" : "Poll");
                    double w = gl7000.timingUncertainty();
                    if (fifo && w >= 0.0) {
                        ImGui::SameLine();
                        ImGui::TextDisabled("timing ±%.2f ms", w * 0.5e3);
                    }
                    if (gl7000.overflowCount() > 0) {
                        ImGui::SameLine();
                        ImGui::TextColored(ImVec4(1,0.4f,0.4f,1), "overflow x%d", gl7000.overflowCount());
                    }
                    if (!gl7000.idn().empty()) ImGui::TextDisabled("IDN: %s", gl7000.idn().c_str());
                }
                std::string gErr = gl7000.lastError();
                if (!gErr.empty()) ImGui::TextColored(ImVec4(1,0.4f,0.4f,1), "%s", gErr.c_str());
            }

            // --- 力の校正 (V → N) とゼロ点オフセット (板ごと) ---
            if (!plateSpecErr.empty()) ImGui::TextColored(ImVec4(1,0.4f,0.4f,1), "Channel: %s", plateSpecErr.c_str());
            for (size_t i = 0; i < plateSpecs.size() && i < plateCal.size(); ++i) {
                ImGui::PushID((int)i);
                const auto& ps = plateSpecs[i];
                if (ps.label.empty()) ImGui::Text("Force calib:");
                else ImGui::Text("%-6s %s%s", ps.label.c_str(), ps.ch.c_str(), ps.sum ? " [+]" : "    ");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(110);
                ImGui::InputDouble("k [N/V]", &plateCal[i].k, 0.0, 0.0, "%.3f");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(110);
                ImGui::InputDouble("V0 [V]", &plateCal[i].v0, 0.0, 0.0, "%.5f");
                // 最新値 (N があれば N)
                int cN = bus.findChannel(GL7000Source::plateForceName(plateSpecs, (int)i));
                int cV = bus.findChannel(GL7000Source::plateVoltName(plateSpecs, (int)i));
                const Channel* chN = cN >= 0 ? bus.channel(cN) : nullptr;
                const Channel* chV = cV >= 0 ? bus.channel(cV) : nullptr;
                Sample sl;
                if (gl7000.connected()) {
                    ImGui::SameLine();
                    if (plateCal[i].k != 0.0 && chN && chN->latest(sl)) ImGui::TextDisabled("%8.1f N", sl.v);
                    else if (chV && chV->latest(sl)) ImGui::TextDisabled("%8.4f V", sl.v);
                }
                if (plateCal[i].k == 0.0) { ImGui::SameLine(); ImGui::TextDisabled("(k=0: N disabled)"); }
                ImGui::PopID();
            }
            if (ImGui::Button("Zero")) {
                // 無負荷 (模型の板は模型を載せて誰も触れていない) 状態で押す:
                // 直近 zeroAvgSec 秒の電圧平均を各板の V0 にする
                zeroMsg = "Zeroed:";
                for (size_t i = 0; i < plateSpecs.size() && i < plateCal.size(); ++i) {
                    int chV = bus.findChannel(GL7000Source::plateVoltName(plateSpecs, (int)i));
                    const Channel* ch = (chV >= 0) ? bus.channel(chV) : nullptr;
                    std::vector<double> zt, zv;
                    if (ch) ch->snapshot(zt, zv, NowSeconds() - zeroAvgSec);
                    char buf[96];
                    if (!zv.empty()) {
                        double sum = 0.0;
                        for (double v : zv) sum += v;
                        plateCal[i].v0 = sum / (double)zv.size();
                        std::snprintf(buf, sizeof(buf), " %s V0=%.5f (%zu)", plateCal[i].key.c_str(), plateCal[i].v0, zv.size());
                    } else {
                        std::snprintf(buf, sizeof(buf), " %s FAILED (no recent samples)", plateCal[i].key.c_str());
                    }
                    zeroMsg += buf;
                }
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("全部の板の V0 を直近 %.1f 秒の平均にする。\n"
                                  "模型の板は模型を載せたまま誰も触れず、膝・足の板には誰も乗らない状態で押す", zeroAvgSec);
            // 体重校正: Zero 後、1 人が 1 枚の板だけに静かに立った状態で押す → k = m g / (V - V0)
            ImGui::SameLine();
            ImGui::TextDisabled("|");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(80);
            ImGui::InputDouble("kg", &weightKg, 0.0, 0.0, "%.2f");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(90);
            if (weightPlate >= (int)plateCal.size()) weightPlate = 0;
            if (ImGui::BeginCombo("##wplate", plateCal.empty() ? "" : plateCal[weightPlate].key.c_str())) {
                for (int i = 0; i < (int)plateCal.size(); ++i)
                    if (ImGui::Selectable(plateCal[i].key.c_str(), i == weightPlate)) weightPlate = i;
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            if (ImGui::Button("k from weight") && weightPlate < (int)plateCal.size()) {
                int chV = bus.findChannel(GL7000Source::plateVoltName(plateSpecs, weightPlate));
                const Channel* ch = (chV >= 0) ? bus.channel(chV) : nullptr;
                std::vector<double> zt, zv;
                if (ch) ch->snapshot(zt, zv, NowSeconds() - 2.0);
                char buf[160];
                if (zv.size() > 10) {
                    double sum = 0.0, sq = 0.0;
                    for (double v : zv) { sum += v; sq += v * v; }
                    double mean = sum / (double)zv.size();
                    double sd = std::sqrt(std::max(0.0, sq / (double)zv.size() - mean * mean));
                    double dv = mean - plateCal[weightPlate].v0;
                    if (dv > 0.01) {
                        plateCal[weightPlate].k = weightKg * 9.80665 / dv;
                        std::snprintf(buf, sizeof(buf), "%s: k=%.1f N/V (V=%.4f sd %.4f, V0=%.4f, %.2f kg)",
                                      plateCal[weightPlate].key.c_str(), plateCal[weightPlate].k, mean, sd,
                                      plateCal[weightPlate].v0, weightKg);
                    } else {
                        std::snprintf(buf, sizeof(buf), "%s: V-V0=%.4f V が小さすぎます (板に乗っていますか / 先に Zero)",
                                      plateCal[weightPlate].key.c_str(), dv);
                    }
                } else {
                    std::snprintf(buf, sizeof(buf), "no recent samples");
                }
                weightMsg = buf;
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("先に無負荷で Zero → 体重 (kg) を入れ、その板 1 枚だけに静かに立って押す。\n"
                                  "直近 2 秒の平均電圧から k = m*9.80665 / (V - V0) を設定する");
            if (!zeroMsg.empty()) ImGui::TextDisabled("%s", zeroMsg.c_str());
            if (!weightMsg.empty()) ImGui::TextDisabled("%s", weightMsg.c_str());
            // atomic store なので毎フレーム反映しても軽い
            applyPlateCal();

            // --- NatNet 接続 ---
            ImGui::Text("Mocap (NatNet):");
            ImGui::SameLine();
            if (!natnet.connected()) {
                if (ImGui::Button("Connect NatNet")) natnet.start();
            } else {
                if (ImGui::Button("Disconnect NatNet")) natnet.stop();
                ImGui::SameLine();
                if (ImGui::Button("Refresh assets")) natnet.refreshAssets();
            }
            ImGui::SameLine();
            ImGui::TextColored(natnet.connected() ? ImVec4(0,1,0,1) : ImVec4(1,0.4f,0.4f,1),
                               natnet.connected() ? "NatNet: OK" : "NatNet: --");
            if (natnet.connected()) {
                ImGui::SameLine();
                ImGui::TextDisabled("[%s]", natnet.connectionType().c_str());
            } else if (!natnet.lastError().empty()) {
                ImGui::TextColored(ImVec4(1,0.4f,0.4f,1), "%s", natnet.lastError().c_str());
            }
            if (natnet.skeletonLooksLocal()) {
                ImGui::TextColored(ImVec4(1.0f, 0.65f, 0.0f, 1.0f),
                    "警告: スケルトンが Local 座標で配信されているようです。"
                    "Motive の Streaming 設定で Skeleton Coordinates を Global にしてください。");
            }

            // --- 追跡ターゲット (複数可) ---
            // 記録中はチャンネル構成(CSV の列)が変わらないよう編集を禁止する
            const bool recLocked = recorder.recording();
            std::vector<NatNetSource::Target> tg = natnet.targets();
            ImGui::Text("Targets:");
            if (tg.empty()) { ImGui::SameLine(); ImGui::TextDisabled("(none)"); }
            ImGui::BeginDisabled(recLocked);
            for (int i = 0; i < (int)tg.size(); ++i) {
                std::string lbl = tg[i].label + "  x";
                sameLineIfFits(ImGui::CalcTextSize(lbl.c_str()).x + ImGui::GetStyle().FramePadding.x * 2);
                ImGui::PushID(i);
                if (ImGui::SmallButton(lbl.c_str())) natnet.removeTarget(i);
                ImGui::PopID();
            }
            if (!tg.empty()) {
                ImGui::SameLine();
                if (ImGui::SmallButton("Clear all")) natnet.clearTargets();
            }

            std::vector<NatNetSource::AssetInfo> assets = natnet.assets();
            if (assets.empty()) {
                ImGui::TextDisabled(natnet.connected()
                    ? "アセット構成を取得できていません (Refresh assets を押してください)"
                    : "NatNet 接続後にスケルトン / 剛体を選んで追加できます");
            } else {
                if (selAsset >= (int)assets.size()) selAsset = 0;
                auto assetLabel = [](const NatNetSource::AssetInfo& a) {
                    return std::string(a.isSkeleton ? "Skeleton: " : "Rigid Body: ") + a.name +
                           " (ID " + std::to_string(a.id) + ")";
                };
                ImGui::SetNextItemWidth(260);
                if (ImGui::BeginCombo("##asset", assetLabel(assets[selAsset]).c_str())) {
                    for (int i = 0; i < (int)assets.size(); ++i)
                        if (ImGui::Selectable(assetLabel(assets[i]).c_str(), i == selAsset)) {
                            selAsset = i; selBone = 0;
                        }
                    ImGui::EndCombo();
                }
                const NatNetSource::AssetInfo& a = assets[selAsset];
                if (a.isSkeleton && !a.bones.empty()) {
                    if (selBone >= (int)a.bones.size()) selBone = 0;
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(200);
                    if (ImGui::BeginCombo("##bone", a.bones[selBone].name.c_str())) {
                        for (int i = 0; i < (int)a.bones.size(); ++i)
                            if (ImGui::Selectable((a.bones[i].name + "##" + std::to_string(i)).c_str(), i == selBone))
                                selBone = i;
                        ImGui::EndCombo();
                    }
                }
                ImGui::SameLine();
                if (ImGui::Button("Add target")) {
                    bool ok = a.isSkeleton
                        ? (!a.bones.empty() && natnet.addSkeletonTarget(a.id, a.bones[selBone].id))
                        : natnet.addRigidBodyTarget(a.id);
                    targetMsg = ok ? "" : "追加済み、またはボーンがありません";
                }
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("胸骨圧迫なら手首(Hand)・肘(ForeArm)・肩(UArm/Shoulder)・腰(Hip) などを追加");
                if (a.isSkeleton && !a.bones.empty()) {
                    ImGui::SameLine();
                    if (ImGui::Button("Add all bones")) {
                        int added = natnet.addAllBones(a.id);
                        // 全ボーンを時系列に出すと読めないので、追加したボーンは既定で非表示にする
                        for (const auto& t : natnet.targets())
                            if (t.isSkeleton && t.assetId == a.id && !channelVisible.count(t.label + ".X"))
                                for (const char* ax : { ".X", ".Y", ".Z" }) channelVisible[t.label + ax] = false;
                        targetMsg = added > 0 ? "" : "全ボーン追加済みです";
                    }
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("スケルトンの全ボーンを記録対象にする (生データを全部残す場合はこれ)。\n"
                                          "時系列グラフでは非表示で追加する (Show で個別に表示)");
                }
            }
            ImGui::EndDisabled();
            if (recLocked) { ImGui::SameLine(); ImGui::TextDisabled("(記録中は変更不可)"); }
            if (!targetMsg.empty()) ImGui::TextColored(ImVec4(1,0.4f,0.4f,1), "%s", targetMsg.c_str());

            // --- 時刻同期 ---
            // 記録中に変えると同じ CSV 内で時間軸がずれるので、記録中は固定する
            ImGui::Text("Sync:");
            ImGui::SameLine();
            ImGui::BeginDisabled(recLocked);
            ImGui::Checkbox("MC: exposure time", &mcUseExposureTime);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("ON: MC のサンプル時刻をカメラ露光の中央時刻にする (受信時刻 - Motive の遅延)");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(90);
            ImGui::InputDouble("MC delay [ms]", &mcDelayMs, 0.0, 0.0, "%.1f");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(90);
            ImGui::InputDouble("Force delay [ms]", &forceDelayMs, 0.0, 0.0, "%.1f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("衝撃試験などで実測した残留遅延。各サンプル時刻からこの値を差し引く");
            ImGui::EndDisabled();
            double lat = natnet.latencySeconds();
            if (lat >= 0.0) {
                // 露光中央時刻が来ていればそれ、無ければカメラデータ受信時刻で補正している
                bool exp = natnet.framesWithExposureTime() > 0 &&
                           natnet.framesWithExposureTime() >= natnet.framesWithCameraRecvTime();
                ImGui::SameLine();
                ImGui::TextDisabled("MC latency %.1f ms (%s)", lat * 1e3, exp ? "mid-exposure" : "camera recv");
            }
            natnet.setUseExposureTime(mcUseExposureTime);
            natnet.setTimeOffset(mcDelayMs * 1e-3);
            gl7000.setTimeOffset(forceDelayMs * 1e-3);
        }

        // ====== CPR メトロノーム ======
        ImGui::SeparatorText("CPR Metronome");
        {
            ImGui::SetNextItemWidth(200);
            if (ImGui::SliderFloat("BPM", &metronomeBpm, 40.0f, 180.0f, "%.0f")) {
                if (metronome.running()) metronome.setBpm(metronomeBpm);
            }
            ImGui::SameLine();
            ImGui::TextDisabled("(AHA推奨: 100-120)");

            ImGui::SetNextItemWidth(150);
            if (ImGui::InputInt("Compressions/cycle", &metronomeCycleLen)) {
                if (metronomeCycleLen < 0) metronomeCycleLen = 0;
                metronome.setCycleLength(metronomeCycleLen);
            }
            ImGui::SameLine();
            ImGui::TextDisabled("(30:2 で圧迫30回ごとに換気)");

            if (!metronome.running()) {
                if (ImGui::Button("Start Metronome")) {
                    metronome.setBpm(metronomeBpm);
                    metronome.setCycleLength(metronomeCycleLen);
                    metronome.resetCount();
                    metronome.start(metronomeBpm);
                }
            } else {
                if (ImGui::Button("Stop Metronome")) metronome.stop();
                ImGui::SameLine();
                if (ImGui::Button("Reset Count")) metronome.resetCount();
            }

            // ---- ビート点滅表示 ----
            ImGui::SameLine();
            double sinceBeat = NowSeconds() - metronome.lastBeatTime();
            bool flashOn = metronome.running() && metronome.beatCount() > 0 &&
                           sinceBeat >= 0.0 && sinceBeat < 0.12;
            ImVec4 flashColor = metronome.lastBeatWasAccent()
                ? ImVec4(1.0f, 0.65f, 0.0f, 1.0f)   // アクセント(サイクル区切り): オレンジ
                : ImVec4(0.2f, 0.85f, 0.3f, 1.0f);  // 通常拍: 緑
            ImGui::ColorButton("##beat", flashOn ? flashColor : ImVec4(0.25f, 0.25f, 0.25f, 1.0f),
                                ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop,
                                ImVec2(28, 28));

            uint64_t beatCnt = metronome.beatCount();
            if (metronome.running() && beatCnt > 0) {
                ImGui::SameLine();
                int cl = metronome.cycleLength();
                if (cl > 0) {
                    int inCycle = (int)((beatCnt - 1) % (uint64_t)cl) + 1;
                    ImGui::Text("Beat %llu  (%d/%d)", (unsigned long long)beatCnt, inCycle, cl);
                } else {
                    ImGui::Text("Beat %llu", (unsigned long long)beatCnt);
                }
            }
        }

        // ====== 記録コントロール ======
        ImGui::SeparatorText("Recording");
        if (mode == Mode::Live) {
            ImGui::InputText("CSV Path", csvPath, sizeof(csvPath));
            if (!recorder.recording()) {
                if (ImGui::Button("● Start Rec")) startRecording();
                ImGui::SameLine();
                ImGui::Checkbox("Motive Take も録画", &motiveRecord);
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("記録開始/停止のときに Motive に StartRecording / StopRecording を送る。\n"
                                      "Take 名は CSV のファイル名と同じ。Motive 側に生の 2D/3D マーカーが残るので、\n"
                                      "後からスケルトンを解き直したり CSV を検証したりできる。\n"
                                      "CSV の Motive.Frame 列が Take のフレーム番号に対応する");
            } else {
                if (ImGui::Button("■ Stop Rec")) stopRecording();
                ImGui::SameLine();
                ImGui::TextColored(ImVec4(1,0.3f,0.3f,1), "REC %zu rows", recorder.rowsWritten());
                if (recorder.samplesLost() > 0) {
                    ImGui::SameLine();
                    ImGui::TextColored(ImVec4(1,0.4f,0.4f,1), "(lost %zu samples)", recorder.samplesLost());
                }
            }
            ImGui::SameLine();
            ImGui::Checkbox("Pause view", &paused);
            if (!recMsg.empty()) {
                bool bad = recMsg.find("エラー") != std::string::npos || recMsg.find("できません") != std::string::npos ||
                           recMsg.find("failed") != std::string::npos || recMsg.find("失敗") != std::string::npos;
                ImGui::TextColored(bad ? ImVec4(1, 0.45f, 0.3f, 1) : ImVec4(0.6f, 0.9f, 0.6f, 1), "%s", recMsg.c_str());
            }
            if (recorder.recording()) {
                std::string e = recorder.lastError();
                if (!e.empty()) ImGui::TextColored(ImVec4(1, 0.3f, 0.3f, 1), "%s", e.c_str());
            }
        }

        // ====== 再生コントロール ======
        if (mode == Mode::Replay) {
            ImGui::InputText("Load CSV", loadPath, sizeof(loadPath));
            ImGui::SameLine();
            if (ImGui::Button("Load")) {
                if (player.load(loadPath)) {
                    playPos = 0.0; playing = false;
                    // XY 既定チャンネル: 最初の2つ
                    xyChX = player.channelCount() > 0 ? 0 : -1;
                    xyChY = player.channelCount() > 1 ? 1 : -1;
                    impMcCh    = defaultImpactMcChannel(player);
                    impForceCh = defaultImpactForceChannel(player);
                    impHave = false; impMsg.clear();
                    impMarkF.clear(); impMarkM.clear();
                    cprPlate = defaultCprPlate(player);
                    cprForce = defaultCprForce(player);
                    cprHave = false; cprMsg.clear();
                }
            }
            if (player.loaded()) {
                ImGui::Text("Duration: %.2f s, rows: %zu",
                            player.duration(), player.rowCount());
                if (!player.metadata().empty()) {
                    ImGui::SameLine();
                    if (ImGui::TreeNode("Recording conditions")) {
                        for (const auto& kv : player.metadata())
                            ImGui::TextDisabled("%s = %s", kv.first.c_str(), kv.second.c_str());
                        ImGui::TreePop();
                    }
                }
                if (ImGui::Button(playing ? "Pause" : "Play")) playing = !playing;
                ImGui::SameLine();
                if (ImGui::Button("Stop")) { playing = false; playPos = 0.0; }
                ImGui::SameLine();
                ImGui::SetNextItemWidth(200);
                // playSpeed は double なので SliderScalar で扱う(float* キャストは値を壊す)
                const double speedMin = 0.1, speedMax = 4.0;
                ImGui::SliderScalar("Speed", ImGuiDataType_Double, &playSpeed, &speedMin, &speedMax, "%.1fx");
                ImGui::SetNextItemWidth(-1);
                float pp = (float)playPos;
                if (ImGui::SliderFloat("Seek", &pp, 0.0f, (float)player.duration(), "%.2f s"))
                    playPos = pp;

                // ---- 衝撃試験の遅延解析 ----
                // 剛体を床反力計に当てた記録から、MC の衝突時刻と床反力の立ち上がり時刻の
                // ずれ (= 残留遅延) を求め、Live の MC delay / Force delay に反映する。
                if (ImGui::CollapsingHeader("Impact delay analysis")) {
                    const int nc = player.channelCount();
                    auto chCombo = [&](const char* label, int& sel) {
                        ImGui::SetNextItemWidth(180);
                        if (ImGui::BeginCombo(label, sel >= 0 ? player.channelName(sel).c_str() : "(select)")) {
                            for (int c = 0; c < nc; ++c)
                                if (ImGui::Selectable(player.channelName(c).c_str(), c == sel)) sel = c;
                            ImGui::EndCombo();
                        }
                    };
                    chCombo("MC (vertical)", impMcCh);
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("当てる剛体の鉛直座標 (Motive 既定は Y が上)");
                    ImGui::SameLine();
                    chCombo("Force", impForceCh);
                    ImGui::SameLine();
                    ImGui::BeginDisabled(impMcCh < 0 || impForceCh < 0);
                    if (ImGui::Button("Analyze")) {
                        impResult = analyzeImpacts(player.channelTimes(impMcCh), player.channelValues(impMcCh),
                                                   player.channelTimes(impForceCh), player.channelValues(impForceCh),
                                                   impParams);
                        impHave = true; impMsg.clear();
                        impMarkF.clear(); impMarkM.clear();
                        for (const ImpactEvent& e : impResult.events) {
                            impMarkF.push_back(e.tForce);
                            if (e.mcOk) impMarkM.push_back(e.tMc);
                        }
                    }
                    ImGui::EndDisabled();
                    ImGui::SameLine();
                    ImGui::Checkbox("Marks", &impShowMarks);
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("時系列に検出時刻を縦線で表示 (impact F: 力の立ち上がり / impact MC: 衝突)");

                    if (ImGui::TreeNode("Parameters")) {
                        ImGui::SetNextItemWidth(90);
                        ImGui::InputDouble("Detect frac", &impParams.detectFrac, 0, 0, "%.2f");
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("衝撃の検出しきい値 (全体の最大値に対する割合)");
                        ImGui::SameLine(); ImGui::SetNextItemWidth(90);
                        ImGui::InputDouble("Onset frac", &impParams.onsetFrac, 0, 0, "%.2f");
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("立ち上がり時刻とするレベル (各衝撃のピークに対する割合)");
                        ImGui::SameLine(); ImGui::SetNextItemWidth(90);
                        ImGui::InputDouble("Min sep [s]", &impParams.minSepSec, 0, 0, "%.2f");
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("これより近い衝撃は1回にまとめる (跳ね返り)");
                        ImGui::SetNextItemWidth(90);
                        ImGui::InputDouble("Search [s]", &impParams.searchSec, 0, 0, "%.3f");
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("力の立ち上がり ± この範囲で MC の衝突点を探す");
                        ImGui::SameLine(); ImGui::SetNextItemWidth(90);
                        ImGui::InputInt("Fit points", &impParams.fitPoints);
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("衝突点の前後それぞれで直線を当てはめる MC の点数");
                        impParams.detectFrac = std::clamp(impParams.detectFrac, 0.01, 0.99);
                        impParams.onsetFrac  = std::clamp(impParams.onsetFrac, 0.01, 0.99);
                        impParams.minSepSec  = std::max(impParams.minSepSec, 0.0);
                        impParams.searchSec  = std::max(impParams.searchSec, 0.005);
                        impParams.fitPoints  = std::clamp(impParams.fitPoints, 2, 20);
                        ImGui::TreePop();
                    }

                    if (impHave) {
                        const ImpactResult& r = impResult;
                        if (!r.message.empty())
                            ImGui::TextColored(ImVec4(1,0.4f,0.4f,1), "%s", r.message.c_str());
                        if (r.nValid > 0) {
                            ImGui::Text("delay (force - MC): median %.2f ms   mean %.2f ms   sd %.2f ms   (n=%d / %zu impacts)",
                                        r.medianDelay * 1e3, r.meanDelay * 1e3, r.sdDelay * 1e3,
                                        r.nValid, r.events.size());
                            const double baseMc = metaDouble(player, "mc_delay_ms");
                            const double baseF  = metaDouble(player, "force_delay_ms");
                            double sugMc, sugF;
                            suggestDelays(baseMc, baseF, r.medianDelay, sugMc, sugF);
                            ImGui::TextDisabled("recorded with MC delay %.2f / Force delay %.2f ms  ->  suggested MC %.2f / Force %.2f ms",
                                                baseMc, baseF, sugMc, sugF);
                            ImGui::BeginDisabled(recorder.recording());
                            if (ImGui::Button("Apply to Live sync")) {
                                mcDelayMs = sugMc; forceDelayMs = sugF;
                                char buf[128];
                                std::snprintf(buf, sizeof(buf), "Applied: MC delay %.2f ms, Force delay %.2f ms",
                                              mcDelayMs, forceDelayMs);
                                impMsg = buf;
                            }
                            ImGui::EndDisabled();
                            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                                ImGui::SetTooltip("中央値を Live の Sync 設定 (MC delay / Force delay) に反映する");
                            if (!impMsg.empty()) { ImGui::SameLine(); ImGui::TextDisabled("%s", impMsg.c_str()); }
                        }
                        if (!r.events.empty() &&
                            ImGui::BeginTable("impacts", 6, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                              ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit,
                                              ImVec2(0, ImGui::GetTextLineHeightWithSpacing() * 7))) {
                            ImGui::TableSetupScrollFreeze(0, 1);
                            ImGui::TableSetupColumn("#");
                            ImGui::TableSetupColumn("t force [s]");
                            ImGui::TableSetupColumn("t MC [s]");
                            ImGui::TableSetupColumn("delay [ms]");
                            ImGui::TableSetupColumn("peak");
                            ImGui::TableSetupColumn("note", ImGuiTableColumnFlags_WidthStretch);
                            ImGui::TableHeadersRow();
                            for (size_t i = 0; i < r.events.size(); ++i) {
                                const ImpactEvent& e = r.events[i];
                                ImGui::TableNextRow();
                                ImGui::TableNextColumn(); ImGui::Text("%zu", i + 1);
                                ImGui::TableNextColumn(); ImGui::Text("%.4f", e.tForce);
                                ImGui::TableNextColumn(); if (e.mcOk) ImGui::Text("%.4f", e.tMc); else ImGui::TextDisabled("-");
                                ImGui::TableNextColumn(); if (e.mcOk) ImGui::Text("%.2f", e.delay * 1e3); else ImGui::TextDisabled("-");
                                ImGui::TableNextColumn(); ImGui::Text("%.4g", e.forcePeak);
                                ImGui::TableNextColumn(); ImGui::TextUnformatted(e.note.c_str());
                            }
                            ImGui::EndTable();
                        }
                    }
                }

                // ---- 胸骨圧迫: ばね板の線形性 / 速度・パワー・仕事 ----
                if (ImGui::CollapsingHeader("CPR analysis (spring linearity / power / work)")) {
                    auto prefixes = playerXyzPrefixes(player);
                    ImGui::SetNextItemWidth(200);
                    if (ImGui::BeginCombo("Plate (rigid body)", cprPlate.empty() ? "(select)" : cprPlate.c_str())) {
                        for (const auto& pre : prefixes)
                            if (ImGui::Selectable(pre.c_str(), pre == cprPlate)) cprPlate = pre;
                        ImGui::EndCombo();
                    }
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("模型の胸の板に付けた剛体 (X/Y/Z を使う)");
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(160);
                    if (ImGui::BeginCombo("Force##cpr", cprForce.c_str())) {
                        for (int c = 0; c < player.channelCount(); ++c)
                            if (ImGui::Selectable(player.channelName(c).c_str(), player.channelName(c) == cprForce))
                                cprForce = player.channelName(c);
                        ImGui::EndCombo();
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Analyze##cpr")) {
                        std::string err;
                        cprHave = runCprOn(player, cprPlate, cprForce, cprParams, cprRes, err);
                        cprMsg = err;
                        cprScX.clear(); cprScY.clear(); cprFitX.clear(); cprFitY.clear();
                        cprPT.clear(); cprPP.clear(); cprPW.clear();
                        if (cprHave) {
                            const size_t n = cprRes.t.size();
                            const size_t stride = std::max<size_t>(1, n / 6000);
                            double dmin = 1e300, dmax = -1e300;
                            for (size_t i = 0; i < n; i += stride) {
                                cprScX.push_back(cprRes.dRaw[i] * 1e3); cprScY.push_back(cprRes.fRaw[i]);
                                dmin = std::min(dmin, cprRes.dRaw[i]); dmax = std::max(dmax, cprRes.dRaw[i]);
                            }
                            for (size_t i = 0; i < n; i += std::max<size_t>(1, n / 20000)) {
                                cprPT.push_back(cprRes.t[i]);
                                cprPP.push_back(cprRes.p[i]); cprPW.push_back(cprRes.w[i]);
                            }
                            if (cprRes.all.n >= 3 && dmax > dmin) {
                                cprFitX = { dmin * 1e3, dmax * 1e3 };
                                cprFitY = { cprRes.all.k * dmin + cprRes.all.b, cprRes.all.k * dmax + cprRes.all.b };
                            }
                        }
                    }
                    ImGui::SameLine();
                    ImGui::BeginDisabled(!cprHave || !cprRes.ok);
                    if (ImGui::Button("Export##cpr")) exportCpr(loadPath, cprRes, cprPlate, cprForce, cprParams, cprMsg);
                    ImGui::EndDisabled();
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                        ImGui::SetTooltip("<CSV名>_cpr_series.csv (t, d, v, F, P, W)、_cpr_cycles.csv (1 回ごと)、\n"
                                          "_cpr_summary.json を CSV と同じフォルダに書く (元の CSV は変更しない)");

                    if (ImGui::TreeNode("Parameters##cpr")) {
                        ImGui::SetNextItemWidth(90);
                        ImGui::InputDouble("Cutoff [Hz]", &cprParams.cutoffHz, 0, 0, "%.1f");
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("速度・パワーを出す前の低域通過 (4 次 zero-phase Butterworth)。\n胸骨圧迫 (~2Hz) なら 6〜15Hz");
                        ImGui::SameLine(); ImGui::SetNextItemWidth(90);
                        ImGui::InputDouble("Grid [Hz]", &cprParams.gridHz, 0, 0, "%.0f");
                        ImGui::SameLine();
                        ImGui::Checkbox("Vertical axis", &cprParams.useVerticalAxis);
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("OFF: 板の軌跡の主成分を圧迫軸にする / ON: 鉛直 (-Y) に固定");
                        ImGui::SetNextItemWidth(90);
                        ImGui::InputDouble("Contact frac", &cprParams.contactFrac, 0, 0, "%.3f");
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("力がピーク (95パーセンタイル) のこの割合を超えた点を回帰に使う / 下回る点で原点を決める");
                        ImGui::SameLine(); ImGui::SetNextItemWidth(90);
                        ImGui::InputDouble("Cycle frac", &cprParams.cycleFrac, 0, 0, "%.2f");
                        cprParams.cutoffHz = std::clamp(cprParams.cutoffHz, 0.5, 100.0);
                        cprParams.gridHz = std::clamp(cprParams.gridHz, 20.0, 2000.0);
                        cprParams.contactFrac = std::clamp(cprParams.contactFrac, 0.0, 0.9);
                        cprParams.cycleFrac = std::clamp(cprParams.cycleFrac, 0.05, 0.95);
                        ImGui::TreePop();
                    }
                    if (!cprMsg.empty()) ImGui::TextColored(ImVec4(1, 0.7f, 0.3f, 1), "%s", cprMsg.c_str());
                    if (cprHave) {
                        const CprResult& R = cprRes;
                        if (!R.message.empty()) ImGui::TextColored(ImVec4(1, 0.7f, 0.3f, 1), "%s", R.message.c_str());
                        if (R.ok) {
                            ImGui::Text("Axis tilt %.1f deg from vertical   rest samples %zu   F p95 %.1f N",
                                        R.tiltDeg, R.nRest, R.forcePeak);
                            ImGui::SeparatorText("Spring linearity (F = k d + b, contact samples)");
                            ImGui::Text("all:         k = %.3f N/mm   b = %.2f N   r = %.5f   R2 = %.5f   rms resid %.2f N   (n=%zu)",
                                        R.all.k * 1e-3, R.all.b, R.all.r, R.all.r2, R.all.rmsResid, R.all.n);
                            ImGui::Text("compression: k = %.3f N/mm   r = %.5f   (n=%zu)", R.comp.k * 1e-3, R.comp.r, R.comp.n);
                            ImGui::Text("recoil:      k = %.3f N/mm   r = %.5f   (n=%zu)", R.recoil.k * 1e-3, R.recoil.r, R.recoil.n);
                            ImGui::Text("nonlinearity: quad/linear at max depth %.2f %%   max residual %.2f %% FS   "
                                        "F leads d by %.1f ms (r=%.4f)",
                                        R.quadNonlinPct, R.maxResidPctFs, R.bestLagMs, R.bestLagR);
                            if (ImGui::IsItemHovered())
                                ImGui::SetTooltip("2 次当てはめの 2 次項が 1 次項に比べてどれだけか (小さいほど線形)。\n"
                                                  "F leads d: 相関が最大になる時間ずれ。純粋なばね + 同期が正確なら ~0。\n"
                                                  "正なら力が変位より先行 (粘性 / 摩擦 / MC delay の不足)");
                            ImGui::SeparatorText("Compressions / power / work");
                            ImGui::Text("cycles %zu   depth %.1f ± %.1f mm   rate %.1f /min   peak F %.1f N",
                                        R.cycles.size(), R.meanDepth * 1e3, R.sdDepth * 1e3, R.meanRateCpm, R.meanPeakForce);
                            ImGui::Text("work / cycle: compression %+.3f J   recoil %+.3f J   net (loop area) %+.3f J",
                                        R.meanWComp, R.meanWRecoil, R.meanWNet);
                            ImGui::Text("total: positive %.2f J   negative %.2f J   net %.2f J", R.wPositive, R.wNegative, R.wTotal);

                            if (ImPlot::BeginPlot("F - d", ImVec2(ImGui::GetContentRegionAvail().x * 0.5f, 280))) {
                                ImPlot::SetupAxes("d [mm]", "F [N]", ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
                                if (!cprScX.empty()) {
                                    ImPlot::PlotScatter("samples", cprScX.data(), cprScY.data(), (int)cprScX.size());
                                }
                                if (cprFitX.size() == 2) ImPlot::PlotLine("fit", cprFitX.data(), cprFitY.data(), 2);
                                ImPlot::EndPlot();
                            }
                            ImGui::SameLine();
                            if (ImPlot::BeginPlot("Power / Work", ImVec2(-1, 280))) {
                                ImPlot::SetupAxes("time [s]", "P [W]", ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
                                ImPlot::SetupAxis(ImAxis_Y2, "W [J]", ImPlotAxisFlags_AuxDefault | ImPlotAxisFlags_AutoFit);
                                if (!cprPT.empty()) {
                                    ImPlot::SetAxes(ImAxis_X1, ImAxis_Y1);
                                    ImPlot::PlotLine("P", cprPT.data(), cprPP.data(), (int)cprPT.size());
                                    ImPlot::SetAxes(ImAxis_X1, ImAxis_Y2);
                                    ImPlot::PlotLine("W (cumulative)", cprPT.data(), cprPW.data(), (int)cprPT.size());
                                }
                                ImPlot::EndPlot();
                            }
                            if (!R.cycles.empty() && ImGui::TreeNode("Cycles##cpr")) {
                                if (ImGui::BeginTable("cprcycles", 9, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                                      ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit,
                                                      ImVec2(0, ImGui::GetTextLineHeightWithSpacing() * 9))) {
                                    ImGui::TableSetupScrollFreeze(0, 1);
                                    for (const char* h : { "#", "t peak [s]", "depth [mm]", "start [mm]", "peak F [N]",
                                                           "F end [N]", "W comp [J]", "W recoil [J]", "rate [/min]" })
                                        ImGui::TableSetupColumn(h);
                                    ImGui::TableHeadersRow();
                                    for (size_t i = 0; i < R.cycles.size(); ++i) {
                                        const CprCycle& c = R.cycles[i];
                                        ImGui::TableNextRow();
                                        ImGui::TableNextColumn(); ImGui::Text("%zu", i + 1);
                                        ImGui::TableNextColumn(); ImGui::Text("%.3f", c.tPeak);
                                        ImGui::TableNextColumn(); ImGui::Text("%.1f", c.depth * 1e3);
                                        ImGui::TableNextColumn(); ImGui::Text("%.1f", c.dStart * 1e3);
                                        ImGui::TableNextColumn(); ImGui::Text("%.1f", c.peakForce);
                                        ImGui::TableNextColumn(); ImGui::Text("%.1f", c.forceAtEnd);
                                        ImGui::TableNextColumn(); ImGui::Text("%+.3f", c.wComp);
                                        ImGui::TableNextColumn(); ImGui::Text("%+.3f", c.wRecoil);
                                        ImGui::TableNextColumn(); if (c.period > 0) ImGui::Text("%.1f", 60.0 / c.period); else ImGui::TextDisabled("-");
                                    }
                                    ImGui::EndTable();
                                }
                                ImGui::TreePop();
                            }
                        }
                    }
                }
            }
        }

        ImGui::InputDouble("Window (s)", &windowSec, 1.0, 5.0, "%.1f");
        if (windowSec < 0.5) windowSec = 0.5;

        // Live の表示遅延と、各チャンネルが今どれだけ遅れて届いているか (遅延の目安)
        double liveNow = NowSeconds();
        if (mode == Mode::Live) {
            ImGui::SetNextItemWidth(120);
            ImGui::InputDouble("Display delay [ms]", &displayDelayMs, 10.0, 100.0, "%.0f");
            if (displayDelayMs < 0.0) displayDelayMs = 0.0;
            if (displayDelayMs > 5000.0) displayDelayMs = 5000.0;
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("現在 - この時間 までを表示する。全チャンネルのデータがそろった区間だけを\n"
                                  "描くので、力と MC の位相や X-Y の対応がずれない。\n"
                                  "右の lag (最新サンプルの遅れ) の最大より少し大きくする");
            double maxLag = -1.0;
            std::string maxLagName;
            for (int c = 0; c < bus.channelCount(); ++c) {
                const Channel* ch = bus.channel(c);
                Sample s;
                if (!ch || !ch->latest(s)) continue;
                double lag = liveNow - s.t;
                if (lag < 0.0 || lag > 2.0) continue;   // 止まっているチャンネルは除外
                if (lag > maxLag) { maxLag = lag; maxLagName = bus.channelName(c); }
            }
            // 毎フレームの値は激しく変わって読めないので、1 秒ごとにその 1 秒間の最大を表示する
            static double lagAccum = -1.0, lagShown = -1.0, lagWindowStart = -1.0;
            static std::string lagAccumName, lagShownName;
            if (maxLag > lagAccum) { lagAccum = maxLag; lagAccumName = maxLagName; }
            if (lagWindowStart < 0.0) lagWindowStart = liveNow;
            if (liveNow - lagWindowStart >= 1.0) {
                lagShown = lagAccum; lagShownName = lagAccumName;
                lagAccum = -1.0; lagAccumName.clear();
                lagWindowStart = liveNow;
            }
            ImGui::SameLine();
            if (lagShown >= 0.0) {
                bool short_ = lagShown * 1e3 > displayDelayMs;
                ImGui::TextColored(short_ ? ImVec4(1, 0.6f, 0.2f, 1) : ImVec4(0.6f, 0.6f, 0.6f, 1),
                                   "lag max %.0f ms (%s, peak/1s)%s", lagShown * 1e3, lagShownName.c_str(),
                                   short_ ? "  > display delay" : "");
            } else {
                ImGui::TextDisabled("lag: -");
            }
        }
        // Live の表示区間 [viewStart, viewEnd]。Pause 中はバッファ全体
        double viewEnd   = liveNow - displayDelayMs * 1e-3;
        double viewStart = viewEnd - windowSec;

        ImGui::Checkbox("Fix Y range", &fixedYRange);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(100);
        ImGui::InputDouble("Y min", &plotYMin, 0.0, 0.0, "%.2f");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(100);
        ImGui::InputDouble("Y max", &plotYMax, 0.0, 0.0, "%.2f");

        // ---- 時系列に表示するチャンネル ----
        {
            int nShow = (mode == Mode::Live) ? bus.channelCount()
                                             : (player.loaded() ? player.channelCount() : 0);
            auto nameAt = [&](int c) {
                return (mode == Mode::Live) ? bus.channelName(c) : player.channelName(c);
            };
            ImGui::Text("Show:");
            const float boxW = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x;
            for (int c = 0; c < nShow; ++c) {
                std::string name = nameAt(c);
                sameLineIfFits(boxW + ImGui::CalcTextSize(name.c_str()).x);
                ImGui::Checkbox(name.c_str(), &isVisible(name));
            }
            if (nShow > 0) {
                ImGui::SameLine();
                if (ImGui::SmallButton("All"))
                    for (int c = 0; c < nShow; ++c) isVisible(nameAt(c)) = true;
                ImGui::SameLine();
                if (ImGui::SmallButton("None"))
                    for (int c = 0; c < nShow; ++c) isVisible(nameAt(c)) = false;
            }
        }

        // ====== メイングラフ領域 ======
        ImGui::SeparatorText("Plots");
        // 左右2分割: 時系列 と XY
        float avail = ImGui::GetContentRegionAvail().x;
        float leftW = avail * 0.62f;

        // ---- 左: 時系列 ----
        ImGui::BeginChild("timeseries", ImVec2(leftW, 0), true);
        if (ImPlot::BeginPlot("Time Series", ImVec2(-1, -1))) {
            ImPlotAxisFlags yFlags = fixedYRange ? ImPlotAxisFlags_None : ImPlotAxisFlags_AutoFit;
            // Live 表示中は X 軸を表示区間に固定 (右端 = 現在 - 表示遅延 で一定速度で流れる)
            bool liveScroll = (mode == Mode::Live && !paused);
            ImPlot::SetupAxes("time [s]", "value",
                              liveScroll ? ImPlotAxisFlags_None : ImPlotAxisFlags_AutoFit, yFlags);
            if (liveScroll)
                ImPlot::SetupAxisLimits(ImAxis_X1, viewStart, viewEnd, ImGuiCond_Always);
            if (fixedYRange)
                ImPlot::SetupAxisLimits(ImAxis_Y1, plotYMin, plotYMax, ImGuiCond_Always);

            if (mode == Mode::Live) {
                double since = paused ? -1.0 : viewStart;
                double until = paused ? -1.0 : viewEnd;
                int nCh = bus.channelCount();
                for (int c = 0; c < nCh; ++c) {
                    const Channel* ch = bus.channel(c);
                    if (!ch || !isVisible(bus.channelName(c))) continue;  // 非表示ならコピーもしない
                    ch->snapshot(tA, vA, since, until);
                    if (!tA.empty())
                        ImPlot::PlotLine(bus.channelName(c).c_str(),
                                         tA.data(), vA.data(), (int)tA.size());
                }
            } else if (player.loaded()) {
                for (int c = 0; c < player.channelCount(); ++c) {
                    if (!isVisible(player.channelName(c))) continue;
                    player.slice(c, playPos, tA, vA);
                    if (!tA.empty())
                        ImPlot::PlotLine(player.channelName(c).c_str(),
                                         tA.data(), vA.data(), (int)tA.size());
                }
                // 再生位置の縦線
                double xline = playPos;
                ImPlot::PlotInfLines("##pos", &xline, 1);
                if (impHave && impShowMarks) {
                    if (!impMarkF.empty()) ImPlot::PlotInfLines("impact F", impMarkF.data(), (int)impMarkF.size());
                    if (!impMarkM.empty()) ImPlot::PlotInfLines("impact MC", impMarkM.data(), (int)impMarkM.size());
                }
            }
            ImPlot::EndPlot();
        }
        ImGui::EndChild();

        ImGui::SameLine();

        // ---- 右: XY + 統計 ----
        ImGui::BeginChild("xy", ImVec2(0, 0), true);

        // チャンネル選択(Replay時)
        int chCount = (mode == Mode::Live) ? bus.channelCount() : player.channelCount();
        auto chName = [&](int c)->std::string {
            return (mode == Mode::Live) ? bus.channelName(c) : player.channelName(c);
        };

        if (chCount > 0) {
            if (xyChX < 0) xyChX = 0;
            if (xyChY < 0) xyChY = (chCount > 1 ? 1 : 0);

            // コンボ
            if (ImGui::BeginCombo("X ch", chName(xyChX).c_str())) {
                for (int c = 0; c < chCount; ++c)
                    if (ImGui::Selectable(chName(c).c_str(), c == xyChX)) xyChX = c;
                ImGui::EndCombo();
            }
            if (ImGui::BeginCombo("Y ch", chName(xyChY).c_str())) {
                for (int c = 0; c < chCount; ++c)
                    if (ImGui::Selectable(chName(c).c_str(), c == xyChY)) xyChY = c;
                ImGui::EndCombo();
            }
        }

        // XY データ取得
        tA.clear(); vA.clear(); tB.clear(); vB.clear();
        if (mode == Mode::Live) {
            double since = paused ? -1.0 : viewStart;
            double until = paused ? -1.0 : viewEnd;
            const Channel* cx = bus.channel(xyChX);
            const Channel* cy = bus.channel(xyChY);
            if (cx) cx->snapshot(tA, vA, since, until);
            if (cy) cy->snapshot(tB, vB, since, until);
        } else if (player.loaded()) {
            player.slice(xyChX, playPos, tA, vA);
            player.slice(xyChY, playPos, tB, vB);
        }

        // 2チャンネルはサンプル時刻が別々なので、両者が重なる区間に共通の時刻グリッド
        // (xySyncHz) を張り、それぞれを線形補間した値の組で X-Y / 統計を計算する。
        // xyMaxGap より長い欠損(トラッキングロスト等)はまたがない。
        ImGui::SetNextItemWidth(90);
        ImGui::InputDouble("Sync Hz", &xySyncHz, 0.0, 0.0, "%.0f");
        if (xySyncHz < 1.0) xySyncHz = 1.0;
        if (xySyncHz > 2000.0) xySyncHz = 2000.0;
        ImGui::SameLine();
        ImGui::SetNextItemWidth(90);
        ImGui::InputDouble("Max gap [s]", &xyMaxGap, 0.0, 0.0, "%.3f");
        if (xyMaxGap < 0.001) xyMaxGap = 0.001;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("これより長くサンプルが途切れた区間は補間しない");
        size_t np = resampleCommon(tA, vA, tB, vB, xySyncHz, xyMaxGap, xyT, xs, ys);

        if (ImPlot::BeginPlot("X-Y", ImVec2(-1, 260))) {
            ImPlot::SetupAxes(chCount>0?chName(xyChX).c_str():"X",
                              chCount>0?chName(xyChY).c_str():"Y",
                              ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
            if (np > 1) {
                ImPlot::PlotLine("path", xs.data(), ys.data(), (int)np);
                // 最新点を強調
                double lx = xs.back(), ly = ys.back();
                ImPlot::PlotScatter("now", &lx, &ly, 1);
            }
            ImPlot::EndPlot();
        }

        // ---- 統計 ----
        ImGui::SeparatorText("Statistics");
        Stats sx = computeStats(xs);
        Stats sy = computeStats(ys);
        double r  = correlation(xs, ys);
        if (chCount > 0) {
            ImGui::Text("%s:  mean %.3f  sd %.3f  min %.3f  max %.3f",
                        chName(xyChX).c_str(), sx.mean, sx.stdev, sx.mn, sx.mx);
            ImGui::Text("%s:  mean %.3f  sd %.3f  min %.3f  max %.3f",
                        chName(xyChY).c_str(), sy.mean, sy.stdev, sy.mn, sy.mx);
            ImGui::Text("correlation r = %.4f  (n=%zu @ %.0f Hz common grid)", r, np, xySyncHz);
        }

        // ---- 現在値の数値表示 ----
        ImGui::SeparatorText("Live values");
        if (mode == Mode::Live) {
            for (int c = 0; c < bus.channelCount(); ++c) {
                const Channel* ch = bus.channel(c);
                if (!ch) continue;
                Sample s{};
                if (ch->latest(s))
                    ImGui::Text("%-12s : %10.4f", bus.channelName(c).c_str(), s.v);
            }
        }

        ImGui::EndChild();

        ImGui::End();

        // ---- 再生位置を進める ----
        if (mode == Mode::Replay && playing && player.loaded()) {
            playPos += io.DeltaTime * playSpeed;
            if (playPos > player.duration()) { playPos = player.duration(); playing = false; }
        }

        // ---- レンダリング ----
        ImGui::Render();
        int dw, dh;
        glfwGetFramebufferSize(window, &dw, &dh);
        glViewport(0, 0, dw, dh);
        glClearColor(0.08f, 0.08f, 0.09f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }

    // ---- 後片付け ----
    metronome.stop();
    if (recorder.recording()) stopRecording();
    recorder.stop();
    gl7000.stop();
    natnet.stop();

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImPlot::DestroyContext();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
