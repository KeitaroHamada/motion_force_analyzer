// NatNetSource.h
// Motive から Skeleton のボーン、または Rigid Body の座標を受信し、
// DataBus に push する。別スレッドで NatNet コールバックが走る。

#pragma once
#include <string>
#include <atomic>
#include <mutex>
#include "DataBus.h"

class NatNetClient;
struct sFrameOfMocapData;

class NatNetSource {
public:
    // 追跡モード
    enum class TrackMode { Skeleton, RigidBody };

    NatNetSource(DataBus& bus);
    ~NatNetSource();

    // Skeleton のボーンを対象にする
    void setSkeletonTarget(int skeletonId, int boneIndex) {
        mode_ = (int)TrackMode::Skeleton;
        skeletonId_ = skeletonId;
        boneIndex_  = boneIndex;
    }
    // Rigid Body を対象にする
    void setRigidBodyTarget(int rigidBodyId) {
        mode_ = (int)TrackMode::RigidBody;
        rigidBodyId_ = rigidBodyId;
    }

    // 接続 (Motive と同一 PC ならデフォルト引数でOK)
    bool start(const std::string& serverAddr = "127.0.0.1",
               const std::string& localAddr  = "127.0.0.1");
    void stop();

    bool connected() const { return connected_.load(); }
    // 初回フレームで判明した Skeleton / RigidBody 構成をUIに出す
    std::string lastInfo() const;

    // DataBus に登録したチャンネル index (x,y,z)
    int chX = -1, chY = -1, chZ = -1;

private:
    static void onFrameStatic(sFrameOfMocapData* data, void* user);
    void        onFrame(sFrameOfMocapData* data);

    DataBus&          bus_;
    NatNetClient*     client_ = nullptr;
    std::atomic<bool> connected_{false};

    std::atomic<int>  mode_{(int)TrackMode::Skeleton};
    std::atomic<int>  skeletonId_{1};
    std::atomic<int>  boneIndex_{0};
    std::atomic<int>  rigidBodyId_{1};

    mutable std::mutex infoMtx_;
    std::string        info_;
    std::atomic<bool>  infoPrinted_{false};
};
