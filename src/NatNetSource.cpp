// NatNetSource.cpp
#include "NatNetSource.h"

#include <NatNetTypes.h>
#include <NatNetClient.h>
#include <NatNetCAPI.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cctype>

namespace {
    // スケルトンのボーンデータの ID は (skeletonID << 16) | boneID の複合値。
    // 下位16bit を取ればボーンID になる(複合でない場合もそのまま一致する)。
    inline int boneIdOf(int compositeId) { return compositeId & 0xFFFF; }

    bool isInteger(const std::string& s) {
        if (s.empty()) return false;
        size_t i = (s[0] == '-') ? 1 : 0;
        if (i >= s.size()) return false;
        for (; i < s.size(); ++i)
            if (!std::isdigit((unsigned char)s[i])) return false;
        return true;
    }

    std::vector<std::string> splitColon(const std::string& s) {
        std::vector<std::string> out;
        size_t start = 0;
        for (;;) {
            size_t p = s.find(':', start);
            out.push_back(s.substr(start, p == std::string::npos ? std::string::npos : p - start));
            if (p == std::string::npos) break;
            start = p + 1;
        }
        return out;
    }
}

NatNetSource::NatNetSource(DataBus& bus) : bus_(bus) {}

NatNetSource::~NatNetSource() {
    stop();
}

bool NatNetSource::start(const std::string& serverAddr, const std::string& localAddr) {
    if (client_) return connected_.load();
    client_ = new NatNetClient();
    client_->SetFrameReceivedCallback(&NatNetSource::onFrameStatic, this);

    // Motive の Streaming 設定 (Transmission Type) が Multicast か Unicast かで
    // 接続方式を合わせる必要があるので、SDK の MinimalClient と同様に両方試す
    sNatNetClientConnectParams params;
    params.connectionType   = ConnectionType_Multicast;
    params.serverAddress    = serverAddr.c_str();
    params.localAddress     = localAddr.c_str();
    params.multicastAddress = nullptr;

    ErrorCode ec = client_->Connect(params);
    connType_ = "multicast";
    if (ec != ErrorCode_OK) {
        ErrorCode ecMulti = ec;
        client_->Disconnect();
        params.connectionType = ConnectionType_Unicast;
        ec = client_->Connect(params);
        connType_ = "unicast";
        if (ec != ErrorCode_OK) {
            client_->Disconnect();
            delete client_;
            client_ = nullptr;
            connected_.store(false);
            connType_.clear();
            lastError_ = "NatNet connect failed (multicast err " + std::to_string((int)ecMulti) +
                         ", unicast err " + std::to_string((int)ec) +
                         "). Motive の Streaming が ON か、Local Interface が " + serverAddr + " か確認";
            std::fprintf(stderr, "%s\n", lastError_.c_str());
            return false;
        }
    }
    lastError_.clear();
    lastFrameNo_ = -1;
    chFrame_.store(bus_.addChannel("Motive.Frame"));
    connected_.store(true);
    latencyEma_.store(-1.0);
    refreshAssets();
    return true;
}

bool NatNetSource::sendCommand(const std::string& cmd, int* response, std::string* err) {
    if (!client_) { if (err) *err = "NatNet 未接続"; return false; }
    void* resp = nullptr;
    int   nBytes = 0;
    ErrorCode ec = client_->SendMessageAndWait(cmd.c_str(), 3, 500, &resp, &nBytes);
    if (ec != ErrorCode_OK) {
        if (err) *err = "コマンド送信失敗 (err " + std::to_string((int)ec) + "): " + cmd;
        return false;
    }
    if (response) *response = (resp && nBytes >= (int)sizeof(int)) ? *(int*)resp : 0;
    return true;
}

void NatNetSource::stop() {
    if (client_) {
        client_->Disconnect();
        delete client_;
        client_ = nullptr;
    }
    connected_.store(false);
    connType_.clear();
}

// ------------------------------------------------------------
// アセット構成
// ------------------------------------------------------------
bool NatNetSource::refreshAssets() {
    if (!client_) return false;
    sDataDescriptions* desc = nullptr;
    if (client_->GetDataDescriptionList(&desc) != ErrorCode_OK || !desc) return false;

    std::vector<AssetInfo> list;
    for (int i = 0; i < desc->nDataDescriptions; ++i) {
        const sDataDescription& d = desc->arrDataDescriptions[i];
        if (d.type == Descriptor_RigidBody && d.Data.RigidBodyDescription) {
            const sRigidBodyDescription* rb = d.Data.RigidBodyDescription;
            AssetInfo a;
            a.isSkeleton = false;
            a.id   = rb->ID;
            a.name = rb->szName;
            list.push_back(std::move(a));
        } else if (d.type == Descriptor_Skeleton && d.Data.SkeletonDescription) {
            const sSkeletonDescription* sk = d.Data.SkeletonDescription;
            AssetInfo a;
            a.isSkeleton = true;
            a.id   = sk->skeletonID;
            a.name = sk->szName;
            for (int b = 0; b < sk->nRigidBodies; ++b) {
                const sRigidBodyDescription& bd = sk->RigidBodies[b];
                BoneInfo bi;
                bi.id       = bd.ID;
                bi.parentId = bd.parentID;
                bi.name     = bd.szName;
                bi.offset[0] = bd.offsetx; bi.offset[1] = bd.offsety; bi.offset[2] = bd.offsetz;
                a.bones.push_back(std::move(bi));
            }
            list.push_back(std::move(a));
        }
    }
    NatNet_FreeDescriptions(desc);

    {
        std::lock_guard<std::mutex> lk(assetsMtx_);
        assets_ = std::move(list);
    }
    assetsChanged_.store(false);
    checkLocal_.store(true);   // 次のフレームで Local 座標判定をやり直す
    return true;
}

std::vector<NatNetSource::AssetInfo> NatNetSource::assets() const {
    std::lock_guard<std::mutex> lk(assetsMtx_);
    return assets_;
}

bool NatNetSource::hasAssets() const {
    std::lock_guard<std::mutex> lk(assetsMtx_);
    return !assets_.empty();
}

std::string NatNetSource::labelFor(bool isSkeleton, int assetId, int boneId) const {
    std::lock_guard<std::mutex> lk(assetsMtx_);
    int nSkeletons = 0;
    for (const auto& a : assets_) if (a.isSkeleton) ++nSkeletons;
    for (const auto& a : assets_) {
        if (a.isSkeleton != isSkeleton || a.id != assetId) continue;
        if (!isSkeleton)
            return a.name.empty() ? ("RB" + std::to_string(assetId)) : a.name;
        for (const auto& b : a.bones) {
            if (b.id != boneId) continue;
            std::string bone = b.name.empty() ? ("Bone" + std::to_string(boneId)) : b.name;
            // 複数スケルトンがあるときだけスケルトン名を前置して衝突を避ける
            return (nSkeletons > 1) ? (a.name + "." + bone) : bone;
        }
    }
    // 構成未取得 / 見つからない場合は ID ベースの名前
    return isSkeleton ? ("SK" + std::to_string(assetId) + ".Bone" + std::to_string(boneId))
                      : ("RB" + std::to_string(assetId));
}

// ------------------------------------------------------------
// ターゲット
// ------------------------------------------------------------
bool NatNetSource::addTarget(Target t) {
    std::string base = labelFor(t.isSkeleton, t.assetId, t.boneId);
    std::lock_guard<std::mutex> lk(targetsMtx_);
    for (const auto& e : targets_)
        if (e.isSkeleton == t.isSkeleton && e.assetId == t.assetId &&
            (!t.isSkeleton || e.boneId == t.boneId))
            return false;
    // ラベル重複(別アセットの同名ボーン等)は連番で回避
    std::string label = base;
    for (int n = 2;; ++n) {
        bool dup = false;
        for (const auto& e : targets_) if (e.label == label) { dup = true; break; }
        if (!dup) break;
        label = base + "_" + std::to_string(n);
    }
    t.label = label;
    t.chX = bus_.addChannel(label + ".X");
    t.chY = bus_.addChannel(label + ".Y");
    t.chZ = bus_.addChannel(label + ".Z");
    targets_.push_back(t);
    return true;
}

bool NatNetSource::addSkeletonTarget(int skeletonId, int boneId) {
    Target t;
    t.isSkeleton = true;
    t.assetId = skeletonId;
    t.boneId  = boneId;
    return addTarget(t);
}

bool NatNetSource::addRigidBodyTarget(int rigidBodyId) {
    Target t;
    t.isSkeleton = false;
    t.assetId = rigidBodyId;
    return addTarget(t);
}

int NatNetSource::addAllBones(int skeletonId) {
    std::vector<AssetInfo> list = assets();
    int n = 0;
    for (const auto& a : list)
        if (a.isSkeleton && a.id == skeletonId)
            for (const auto& b : a.bones)
                if (addSkeletonTarget(a.id, b.id)) ++n;
    return n;
}

bool NatNetSource::addTargetBySpec(const std::string& spec, std::string* err) {
    auto fail = [&](const std::string& m) { if (err) *err = m; return false; };
    std::vector<std::string> p = splitColon(spec);
    std::vector<AssetInfo> list = assets();

    if (p.size() == 2 && (p[0] == "rb" || p[0] == "RB")) {
        for (const auto& a : list)
            if (!a.isSkeleton && (a.name == p[1] || (isInteger(p[1]) && a.id == std::atoi(p[1].c_str()))))
                return addRigidBodyTarget(a.id) || fail("already added: " + spec);
        if (isInteger(p[1])) return addRigidBodyTarget(std::atoi(p[1].c_str())) || fail("already added: " + spec);
        return fail("rigid body not found: " + p[1]);
    }
    if (p.size() == 3 && (p[0] == "sk" || p[0] == "SK")) {
        const AssetInfo* sk = nullptr;
        for (const auto& a : list)
            if (a.isSkeleton && (a.name == p[1] || (isInteger(p[1]) && a.id == std::atoi(p[1].c_str()))))
                sk = &a;
        if (!sk) return fail("skeleton not found: " + p[1]);
        const std::string& b = p[2];
        if (b == "*") {
            addAllBones(sk->id);   // 追加済みのボーンは飛ばす
            return true;
        }
        if (!b.empty() && b[0] == '@' && isInteger(b.substr(1))) {   // 配列 index 指定(旧 --bone 互換)
            int idx = std::atoi(b.c_str() + 1);
            if (idx < 0 || idx >= (int)sk->bones.size()) return fail("bone index out of range: " + b);
            return addSkeletonTarget(sk->id, sk->bones[idx].id) || fail("already added: " + spec);
        }
        for (const auto& bi : sk->bones)
            if (bi.name == b || (isInteger(b) && bi.id == std::atoi(b.c_str())))
                return addSkeletonTarget(sk->id, bi.id) || fail("already added: " + spec);
        return fail("bone not found: " + b);
    }
    return fail("invalid target spec (use rb:<name|id> or sk:<skeleton>:<bone>): " + spec);
}

void NatNetSource::removeTarget(int index) {
    std::lock_guard<std::mutex> lk(targetsMtx_);
    if (index >= 0 && index < (int)targets_.size())
        targets_.erase(targets_.begin() + index);
}

void NatNetSource::clearTargets() {
    std::lock_guard<std::mutex> lk(targetsMtx_);
    targets_.clear();
}

std::vector<NatNetSource::Target> NatNetSource::targets() const {
    std::lock_guard<std::mutex> lk(targetsMtx_);
    return targets_;
}

// ------------------------------------------------------------
// フレーム受信 (NatNet スレッド)
// ------------------------------------------------------------
void NatNetSource::onFrameStatic(sFrameOfMocapData* data, void* user) {
    static_cast<NatNetSource*>(user)->onFrame(data);
}

void NatNetSource::onFrame(sFrameOfMocapData* data) {
    if (!data) return;
    double now = NowSeconds();
    frames_.fetch_add(1);

    // ---- サンプル時刻 = カメラ露光の中央時刻 ----
    // CameraMidExposureTimestamp はホスト(Motive PC)の QPC tick。Motive と本アプリは同一 PC
    // なので SecondsSinceHostTimestamp() で「露光から今まで何秒経ったか」が正確に分かる。
    // 受信時刻からそれを引けば、ネットワーク/処理遅延を除いた計測時刻になる。
    // 実機 (Motive 3.1.0 Beta 1) では CameraMidExposureTimestamp が 0 で届くことがあったので、
    // その場合は CameraDataReceivedTimestamp (Motive がカメラのデータを受け取った時刻) で代用する。
    // 露光中央との差 (カメラ内処理・転送の数 ms、ほぼ一定) は衝撃試験の MC delay で補正する。
    double tSample = now;
    auto latencyOf = [&](uint64_t hostTs, double* out) {
        if (!client_ || hostTs == 0) return false;
        double lat = client_->SecondsSinceHostTimestamp(hostTs);
        if (lat < 0.0 || lat >= 0.5) return false;   // 異常値(別PC/未対応 Motive 等)は無視
        *out = lat;
        return true;
    };
    double lat = 0.0;
    bool   haveLat = false;
    if (latencyOf(data->CameraMidExposureTimestamp, &lat)) {
        framesExposure_.fetch_add(1);
        haveLat = true;
    } else if (latencyOf(data->CameraDataReceivedTimestamp, &lat)) {
        framesCameraRecv_.fetch_add(1);
        haveLat = true;
    }
    if (haveLat) {
        double prev = latencyEma_.load();
        latencyEma_.store(prev < 0.0 ? lat : prev * 0.95 + lat * 0.05);
        if (useExposureTime_.load()) tSample = now - lat;
    }
    tSample -= timeOffset_.load();

    // Motive のフレーム番号 (CSV と Take の突き合わせ用) と、飛んだフレームの数
    {
        int64_t fno = data->iFrame;
        if (lastFrameNo_ >= 0 && fno > lastFrameNo_ + 1 && fno - lastFrameNo_ < 100000)
            framesDropped_.fetch_add((uint64_t)(fno - lastFrameNo_ - 1));
        lastFrameNo_ = fno;
        int ch = chFrame_.load();
        if (ch >= 0) bus_.push(ch, tSample, (double)fno);
    }

    // params bit1: Motive 側のモデル構成が変わった → UI スレッドで再取得してもらう
    if (data->params & 0x02) assetsChanged_.store(true);

    // Skeleton の座標系が Local(親基準)になっていないかの判定。
    // Local だと非ルートボーンの位置は「親からのオフセット」=記述の offset とほぼ一致する。
    if (checkLocal_.load() && data->nSkeletons > 0) {
        std::lock_guard<std::mutex> lk(assetsMtx_);
        int checked = 0, matched = 0;
        for (int s = 0; s < data->nSkeletons; ++s) {
            const sSkeletonData& sk = data->Skeletons[s];
            for (const auto& a : assets_) {
                if (!a.isSkeleton || a.id != sk.skeletonID) continue;
                for (int b = 0; b < sk.nRigidBodies; ++b) {
                    const sRigidBodyData& rb = sk.RigidBodyData[b];
                    if (!(rb.params & 0x01)) continue;
                    for (const auto& bi : a.bones) {
                        if (bi.id != boneIdOf(rb.ID) || bi.parentId <= 0) continue;
                        double dx = rb.x - bi.offset[0], dy = rb.y - bi.offset[1], dz = rb.z - bi.offset[2];
                        ++checked;
                        if (std::sqrt(dx*dx + dy*dy + dz*dz) < 0.005) ++matched;
                    }
                }
            }
        }
        if (checked >= 3) {
            skeletonLocal_.store(matched * 10 >= checked * 8);   // 8割以上一致なら Local とみなす
            checkLocal_.store(false);
        }
    }

    std::lock_guard<std::mutex> lk(targetsMtx_);
    for (const Target& t : targets_) {
        const sRigidBodyData* found = nullptr;
        if (t.isSkeleton) {
            for (int s = 0; s < data->nSkeletons && !found; ++s) {
                const sSkeletonData& sk = data->Skeletons[s];
                if (sk.skeletonID != t.assetId) continue;
                for (int b = 0; b < sk.nRigidBodies; ++b)
                    if (boneIdOf(sk.RigidBodyData[b].ID) == t.boneId) { found = &sk.RigidBodyData[b]; break; }
            }
        } else {
            for (int i = 0; i < data->nRigidBodies; ++i)
                if (data->RigidBodies[i].ID == t.assetId) { found = &data->RigidBodies[i]; break; }
        }
        if (!found || !(found->params & 0x01)) continue;   // 見つからない / トラッキングロスト
        bus_.push(t.chX, tSample, found->x);
        bus_.push(t.chY, tSample, found->y);
        bus_.push(t.chZ, tSample, found->z);
    }
}
