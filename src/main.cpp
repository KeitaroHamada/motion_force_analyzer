// main.cpp
// Squat Analyzer Viewer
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
#include <cmath>
#include <string>
#include <vector>
#include <algorithm>

#include "DataBus.h"
#include "NatNetSource.h"
#include "SerialSource.h"
#include "Recorder.h"
#include "Player.h"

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

int main(int, char**) {
    // ---- GLFW / OpenGL 初期化 ----
    if (!glfwInit()) { std::fprintf(stderr, "glfwInit failed\n"); return 1; }
    const char* glsl_version = "#version 130";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);

    GLFWwindow* window = glfwCreateWindow(1600, 900, "Squat Analyzer Viewer", nullptr, nullptr);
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
    SerialSource  serial(bus);
    Recorder      recorder(bus);
    Player        player;

    // UI 状態
    Mode   mode = Mode::Live;
    char   comPort[16]   = "COM7";
    int    trackMode     = 0;       // 0=Skeleton, 1=RigidBody
    int    skeletonId    = 1;
    int    boneIndex     = 0;
    int    rigidBodyId   = 1;
    char   csvPath[512]  = "squat_record.csv";
    char   loadPath[512] = "squat_record.csv";
    double windowSec     = 10.0;   // 時系列表示の時間窓
    double recordHz      = 200.0;
    bool   paused        = false;

    // 再生状態
    double playPos   = 0.0;
    double playSpeed = 1.0;
    bool   playing   = false;

    // XY 用チャンネル選択
    int xyChX = -1, xyChY = -1;

    // スナップショット用バッファ (再利用してアロケーション回避)
    std::vector<double> tA, vA, tB, vB;

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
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
            // --- Serial 接続 ---
            ImGui::SetNextItemWidth(200);
            ImGui::InputText("COM Port", comPort, sizeof(comPort));
            ImGui::SameLine();
            if (!serial.connected()) {
                if (ImGui::Button("Connect Serial")) serial.start(comPort, 115200);
            } else {
                if (ImGui::Button("Disconnect Serial")) serial.stop();
            }
            ImGui::SameLine();
            ImGui::TextColored(serial.connected() ? ImVec4(0,1,0,1) : ImVec4(1,0.4f,0.4f,1),
                               serial.connected() ? "Serial: OK" : "Serial: --");

            // --- NatNet 追跡モード切替 ---
            ImGui::Text("Track:");
            ImGui::SameLine();
            if (ImGui::RadioButton("Skeleton", trackMode == 0)) trackMode = 0;
            ImGui::SameLine();
            if (ImGui::RadioButton("Rigid Body", trackMode == 1)) trackMode = 1;

            if (trackMode == 0) {
                // Skeleton モード
                ImGui::SetNextItemWidth(120);
                ImGui::InputInt("Skeleton ID", &skeletonId);
                ImGui::SameLine();
                ImGui::SetNextItemWidth(120);
                ImGui::InputInt("Bone Index", &boneIndex);
                natnet.setSkeletonTarget(skeletonId, boneIndex);
            } else {
                // Rigid Body モード
                ImGui::SetNextItemWidth(120);
                ImGui::InputInt("Rigid Body ID", &rigidBodyId);
                natnet.setRigidBodyTarget(rigidBodyId);
            }

            // ボタンは次の行に (横並びで押し出されないように)
            if (!natnet.connected()) {
                if (ImGui::Button("Connect NatNet")) natnet.start();
            } else {
                if (ImGui::Button("Disconnect NatNet")) natnet.stop();
            }
            ImGui::SameLine();
            ImGui::TextColored(natnet.connected() ? ImVec4(0,1,0,1) : ImVec4(1,0.4f,0.4f,1),
                               natnet.connected() ? "NatNet: OK" : "NatNet: --");

            // ボーン / RigidBody 構成情報
            std::string info = natnet.lastInfo();
            if (!info.empty()) {
                if (ImGui::CollapsingHeader("Motive assets layout")) {
                    ImGui::TextUnformatted(info.c_str());
                }
            }
        }

        // ====== 記録コントロール ======
        ImGui::SeparatorText("Recording");
        if (mode == Mode::Live) {
            ImGui::InputText("CSV Path", csvPath, sizeof(csvPath));
            ImGui::InputDouble("Record Hz", &recordHz, 10.0, 100.0, "%.0f");
            if (!recorder.recording()) {
                if (ImGui::Button("● Start Rec")) recorder.start(csvPath, recordHz);
            } else {
                if (ImGui::Button("■ Stop Rec")) recorder.stop();
                ImGui::SameLine();
                ImGui::TextColored(ImVec4(1,0.3f,0.3f,1), "REC %zu rows", recorder.rowsWritten());
            }
            ImGui::SameLine();
            ImGui::Checkbox("Pause view", &paused);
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
                }
            }
            if (player.loaded()) {
                ImGui::Text("Duration: %.2f s, rows: %zu",
                            player.duration(), player.rowCount());
                if (ImGui::Button(playing ? "Pause" : "Play")) playing = !playing;
                ImGui::SameLine();
                if (ImGui::Button("Stop")) { playing = false; playPos = 0.0; }
                ImGui::SameLine();
                ImGui::SetNextItemWidth(200);
                ImGui::SliderFloat("Speed", (float*)&playSpeed, 0.1f, 4.0f, "%.1fx");
                ImGui::SetNextItemWidth(-1);
                float pp = (float)playPos;
                if (ImGui::SliderFloat("Seek", &pp, 0.0f, (float)player.duration(), "%.2f s"))
                    playPos = pp;
            }
        }

        ImGui::InputDouble("Window (s)", &windowSec, 1.0, 5.0, "%.1f");

        // ====== メイングラフ領域 ======
        ImGui::SeparatorText("Plots");
        // 左右2分割: 時系列 と XY
        float avail = ImGui::GetContentRegionAvail().x;
        float leftW = avail * 0.62f;

        // ---- 左: 時系列 ----
        ImGui::BeginChild("timeseries", ImVec2(leftW, 0), true);
        if (ImPlot::BeginPlot("Time Series", ImVec2(-1, -1))) {
            ImPlot::SetupAxes("time [s]", "value",
                              ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);

            if (mode == Mode::Live) {
                double now = NowSeconds();
                double since = paused ? -1.0 : (now - windowSec);
                int nCh = bus.channelCount();
                for (int c = 0; c < nCh; ++c) {
                    const Channel* ch = bus.channel(c);
                    if (!ch) continue;
                    ch->snapshot(tA, vA, since);
                    if (!tA.empty())
                        ImPlot::PlotLine(bus.channelName(c).c_str(),
                                         tA.data(), vA.data(), (int)tA.size());
                }
            } else if (player.loaded()) {
                for (int c = 0; c < player.channelCount(); ++c) {
                    player.slice(c, playPos, tA, vA);
                    if (!tA.empty())
                        ImPlot::PlotLine(player.channelName(c).c_str(),
                                         tA.data(), vA.data(), (int)tA.size());
                }
                // 再生位置の縦線
                double xline = playPos;
                ImPlot::PlotInfLines("##pos", &xline, 1);
            }
            ImPlot::EndPlot();
        }
        ImGui::EndChild();

        ImGui::SameLine();

        // ---- 右: XY + 統計 ----
        ImGui::BeginChild("xy", ImVec2(0, 0), true);

        // チャンネル選択(Replay時)
        auto chNameLive = [&](int c)->std::string { return bus.channelName(c); };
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
            double now = NowSeconds();
            double since = paused ? -1.0 : (now - windowSec);
            const Channel* cx = bus.channel(xyChX);
            const Channel* cy = bus.channel(xyChY);
            if (cx) cx->snapshot(tA, vA, since);
            if (cy) cy->snapshot(tB, vB, since);
        } else if (player.loaded()) {
            player.slice(xyChX, playPos, tA, vA);
            player.slice(xyChY, playPos, tB, vB);
        }

        // 2チャンネルはサンプル時刻が別々なので、短い方に合わせて素朴にペアリング
        // (時刻同期を厳密にするには補間が必要。まずは点数を揃えるだけ)
        size_t np = std::min(vA.size(), vB.size());
        std::vector<double> xs, ys;
        if (np > 0) {
            xs.assign(vA.end() - np, vA.end());
            ys.assign(vB.end() - np, vB.end());
        }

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
            ImGui::Text("correlation r = %.4f  (n=%zu)", r, np);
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
    recorder.stop();
    serial.stop();
    natnet.stop();

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImPlot::DestroyContext();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
