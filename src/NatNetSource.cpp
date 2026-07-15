// NatNetSource.cpp
#include "NatNetSource.h"

#include <NatNetTypes.h>
#include <NatNetClient.h>
#include <NatNetCAPI.h>

#include <cstdio>
#include <sstream>

NatNetSource::NatNetSource(DataBus& bus) : bus_(bus) {
    chX = bus_.addChannel("Target.X");
    chY = bus_.addChannel("Target.Y");
    chZ = bus_.addChannel("Target.Z");
}

NatNetSource::~NatNetSource() {
    stop();
}

bool NatNetSource::start(const std::string& serverAddr, const std::string& localAddr) {
    client_ = new NatNetClient();
    client_->SetFrameReceivedCallback(&NatNetSource::onFrameStatic, this);

    sNatNetClientConnectParams params;
    params.connectionType   = ConnectionType_Multicast;
    params.serverAddress    = serverAddr.c_str();
    params.localAddress     = localAddr.c_str();
    params.multicastAddress = nullptr;

    ErrorCode ec = client_->Connect(params);
    if (ec != ErrorCode_OK) {
        delete client_;
        client_ = nullptr;
        connected_.store(false);
        return false;
    }
    connected_.store(true);
    infoPrinted_.store(false);   // 再接続時に情報を出し直す
    return true;
}

void NatNetSource::stop() {
    if (client_) {
        client_->Disconnect();
        delete client_;
        client_ = nullptr;
    }
    connected_.store(false);
}

std::string NatNetSource::lastInfo() const {
    std::lock_guard<std::mutex> lk(infoMtx_);
    return info_;
}

void NatNetSource::onFrameStatic(sFrameOfMocapData* data, void* user) {
    static_cast<NatNetSource*>(user)->onFrame(data);
}

void NatNetSource::onFrame(sFrameOfMocapData* data) {
    if (!data) return;
    double now = NowSeconds();

    // 初回のみ Skeleton / RigidBody 構成を記録
    if (!infoPrinted_.load()) {
        std::ostringstream oss;
        // Rigid Bodies
        oss << "== Rigid Bodies (" << data->nRigidBodies << ") ==\n";
        for (int i = 0; i < data->nRigidBodies; ++i) {
            const sRigidBodyData& rb = data->RigidBodies[i];
            char line[128];
            std::snprintf(line, sizeof(line),
                "  RB ID=%d pos=(%.3f, %.3f, %.3f)\n",
                rb.ID, rb.x, rb.y, rb.z);
            oss << line;
        }
        // Skeletons
        oss << "== Skeletons (" << data->nSkeletons << ") ==\n";
        for (int s = 0; s < data->nSkeletons; ++s) {
            const sSkeletonData& sk = data->Skeletons[s];
            oss << "  Skeleton ID=" << sk.skeletonID
                << " bones=" << sk.nRigidBodies << "\n";
            for (int b = 0; b < sk.nRigidBodies; ++b) {
                const sRigidBodyData& rb = sk.RigidBodyData[b];
                char line[128];
                std::snprintf(line, sizeof(line),
                    "    bone[%2d] pos=(%.3f, %.3f, %.3f)\n",
                    b, rb.x, rb.y, rb.z);
                oss << line;
            }
        }
        {
            std::lock_guard<std::mutex> lk(infoMtx_);
            info_ = oss.str();
        }
        // データが1つでもあれば記録済みとする
        if (data->nRigidBodies > 0 || data->nSkeletons > 0)
            infoPrinted_.store(true);
    }

    int mode = mode_.load();

    if (mode == (int)TrackMode::RigidBody) {
        int targetId = rigidBodyId_.load();
        for (int i = 0; i < data->nRigidBodies; ++i) {
            const sRigidBodyData& rb = data->RigidBodies[i];
            if (rb.ID != targetId) continue;
            bool tracked = (rb.params & 0x01) != 0;
            if (!tracked) return;
            bus_.push(chX, now, rb.x);
            bus_.push(chY, now, rb.y);
            bus_.push(chZ, now, rb.z);
            return;
        }
    } else {
        int targetSkel = skeletonId_.load();
        int targetBone = boneIndex_.load();
        for (int s = 0; s < data->nSkeletons; ++s) {
            const sSkeletonData& sk = data->Skeletons[s];
            if (sk.skeletonID != targetSkel) continue;
            if (targetBone < 0 || targetBone >= sk.nRigidBodies) return;
            const sRigidBodyData& rb = sk.RigidBodyData[targetBone];
            bool tracked = (rb.params & 0x01) != 0;
            if (!tracked) return;
            bus_.push(chX, now, rb.x);
            bus_.push(chY, now, rb.y);
            bus_.push(chZ, now, rb.z);
            return;
        }
    }
}
