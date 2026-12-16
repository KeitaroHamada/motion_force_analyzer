// Recorder.h
// 記録: 全チャンネルの「全サンプル」を CSV へ書く(別スレッド、描画をブロックしない)。
//
// CSV 形式 (v2, イベント行):
//   # MotionForceAnalyzer CSV v2 ...       ← '#' で始まるメタデータ行(同期設定など)
//   time_s,<ch0>,<ch0>_t,<ch1>,<ch1>_t,...
//   各行 = ある時刻 time_s に取得されたサンプル。その時刻にサンプルがある
//   チャンネルだけ値が入り、それ以外は空欄。NatNet の1フレーム(全ボーンの X/Y/Z)や
//   GL7000 の1サンプル(Force.V/N)は同じ時刻なので同じ行にまとまる。
//   <ch>_t は time_s と同じ値(旧形式との互換のため残している)。
//   # end_... 行 (末尾)                     ← 記録終了時の行数・取りこぼし数など
//
// 旧形式(v1)は「一定周期で各チャンネルの最新値を1行に並べる」方式だったため、
// 記録周期より速いソースの取りこぼしや、遅いソースの重複行が生じていた。
//
// 行は時刻順に並ぶよう、到着の遅いソース(GL7000 の FIFO 等)を待つため
// 一定時間(holdback)保留してから書き出す。
//
// 生データを確実に残すため:
//   * 既存ファイルは上書きしない (同名があれば "<名前>_2.csv", "_3" ... にする)。親フォルダは作る
//   * ファイルは start() の中で開き、開けなければ false + lastError()
//   * 約 1 秒ごとに flush (アプリが落ちても直前までは残る)
//   * 終了時に "# end_..." 行 (行数・取りこぼし数・footer provider の内容) を末尾に書く

#pragma once
#include <string>
#include <thread>
#include <atomic>
#include <vector>
#include <fstream>
#include <functional>
#include <mutex>
#include "DataBus.h"

class Recorder {
public:
    Recorder(DataBus& bus);
    ~Recorder();

    // 記録開始。metadata は "key=value" を改行区切りで渡すと "# key=value" 行として先頭に書く。
    // path が既にあれば上書きせず連番を付ける (実際のパスは path())
    bool start(const std::string& path, const std::string& metadata = "");
    void stop();
    bool recording() const { return recording_.load(); }
    std::string path() const { return path_; }
    size_t rowsWritten() const { return rows_.load(); }
    // リングバッファの上書きで記録できなかったサンプル数(通常 0)
    size_t samplesLost() const { return lost_.load(); }
    // 記録終了時に末尾へ書く "key=value\n..." を返す関数 (GL7000 の overflow 数など)。
    // 記録スレッドから呼ばれるので、中身はスレッド安全に読むこと
    void setFooterProvider(std::function<std::string()> f) { footer_ = std::move(f); }
    // 直近の start() の失敗理由 / 書き込みエラー (無ければ空)
    std::string lastError() const { std::lock_guard<std::mutex> lk(errMtx_); return error_; }
    // 同名ファイルがあれば "<stem>_2<ext>", "_3" ... の空いている名前を返す
    static std::string uniquePath(const std::string& path);

private:
    void loop();
    void setError(const std::string& e) { std::lock_guard<std::mutex> lk(errMtx_); error_ = e; }

    DataBus&          bus_;
    std::thread       thread_;
    std::atomic<bool> recording_{false};
    std::string       path_;
    std::string       metadata_;
    int                   nCh_ = 0;      // 記録開始時のチャンネル数(CSV の列)
    std::vector<uint64_t> cursor_;       // チャンネルごとの読み出し位置
    std::atomic<size_t> rows_{0};
    std::atomic<size_t> lost_{0};
    std::ofstream       ofs_;
    std::function<std::string()> footer_;
    mutable std::mutex  errMtx_;
    std::string         error_;
    double              startTime_ = 0.0;
};
