// NatNetSource.h
// Motive から Skeleton のボーン / Rigid Body の座標を受信し、DataBus に push する。
// 別スレッドで NatNet コールバックが走る。
//
// * 接続時に GetDataDescriptionList() でアセット構成(スケルトン名・ボーン名・剛体名)を取得し、
//   UI からは名前で対象を選べる。
// * 追跡対象(ターゲット)は複数同時に持てる。各ターゲットは "<label>.X/Y/Z" の
//   3チャンネルとして DataBus に登録される(label はボーン名 / 剛体名)。

#pragma once
#include <string>
#include <vector>
#include <atomic>
#include <mutex>
#include "DataBus.h"

class NatNetClient;
struct sFrameOfMocapData;

class NatNetSource {
public:
    struct BoneInfo {
        int         id = 0;          // ボーンID (sRigidBodyData::ID の下位16bit と対応)
        int         parentId = 0;    // 親ボーンID (ルートは 0 以下)
        std::string name;
        float       offset[3] = {0, 0, 0};   // 親からのオフセット [m]
    };
    struct AssetInfo {
        bool                  isSkeleton = false;
        int                   id = 0;    // skeletonID / 剛体の Streaming ID
        std::string           name;
        std::vector<BoneInfo> bones;     // スケルトンのみ
    };
    struct Target {
        bool        isSkeleton = false;
        int         assetId = 0;
        int         boneId = 0;          // スケルトンのみ
        std::string label;               // チャンネル名の接頭辞
        int         chX = -1, chY = -1, chZ = -1;
    };

    NatNetSource(DataBus& bus);
    ~NatNetSource();

    // 接続 (Motive と同一 PC ならデフォルト引数でOK)。接続後にアセット構成を取得する。
    bool start(const std::string& serverAddr = "127.0.0.1",
               const std::string& localAddr  = "127.0.0.1");
    void stop();
    bool connected() const { return connected_.load(); }

    // ---- アセット構成 ----
    bool refreshAssets();                        // Motive に問い合わせ直す(UI スレッドから)
    std::vector<AssetInfo> assets() const;
    bool hasAssets() const;
    // Motive 側でモデル構成が変わった(フレームの params bit1)。UI スレッドで refreshAssets() すること
    bool assetsChanged() const { return assetsChanged_.load(); }

    // Motive の Streaming 設定が Skeleton=Local 座標らしいと検出したら true
    // (ボーン位置が親からのオフセットとほぼ一致している)。手首等の位置が世界座標にならない。
    bool skeletonLooksLocal() const { return skeletonLocal_.load(); }

    // ---- 時刻補正 ----
    // true: サンプル時刻を「カメラ露光の中央時刻」にする(受信時刻 - Motive が報告する遅延)。
    //       Motive と同一 PC なのでホストの高分解能クロックで正確に換算できる。
    // false: 受信時刻のまま(旧挙動)。
    void setUseExposureTime(bool on) { useExposureTime_.store(on); }
    // 実測した系の残留遅延 [s]。サンプル時刻からさらに差し引く(衝撃試験などで求める)
    void setTimeOffset(double sec)  { timeOffset_.store(sec); }
    // 露光中央 → 受信までの遅延 [s] (指数移動平均)。未取得なら負
    double latencySeconds() const   { return latencyEma_.load(); }

    // ---- ターゲット ----
    // 追加に成功したら true。同じ対象が登録済みなら false。
    bool addSkeletonTarget(int skeletonId, int boneId);
    bool addRigidBodyTarget(int rigidBodyId);
    // CLI 用の文字列指定。アセット構成取得後に呼ぶこと。
    //   "rb:<剛体名|ID>"
    //   "sk:<スケルトン名|ID>:<ボーン名|ボーンID>"   ("@N" でボーン配列 index 指定)
    bool addTargetBySpec(const std::string& spec, std::string* err = nullptr);
    void removeTarget(int index);
    void clearTargets();
    std::vector<Target> targets() const;

private:
    static void onFrameStatic(sFrameOfMocapData* data, void* user);
    void        onFrame(sFrameOfMocapData* data);
    bool        addTarget(Target t);
    std::string labelFor(bool isSkeleton, int assetId, int boneId) const;

    DataBus&          bus_;
    NatNetClient*     client_ = nullptr;
    std::atomic<bool> connected_{false};

    mutable std::mutex     assetsMtx_;
    std::vector<AssetInfo> assets_;
    std::atomic<bool>      assetsChanged_{false};
    std::atomic<bool>      checkLocal_{false};
    std::atomic<bool>      skeletonLocal_{false};

    std::atomic<bool>      useExposureTime_{true};
    std::atomic<double>    timeOffset_{0.0};
    std::atomic<double>    latencyEma_{-1.0};

    mutable std::mutex     targetsMtx_;
    std::vector<Target>    targets_;
};
