// Minimal SA-MP 0.3.7 / open.mp RakNet 3.62 client over abstract datagram transport
// (used with WebSocket <-> UDP relay in browser and direct UDP in native self-tests).
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace samp {

enum class ConnState {
    Disconnected,
    RequestingCookie,
    RequestingOpen,
    RequestingConnection,
    Connected,
    Joined,
    Spawned,
};

struct OnFootData {
    uint16_t lrKey = 0;
    uint16_t udKey = 0;
    uint16_t keys = 0;
    float pos[3] = {0, 0, 0};
    float quat[4] = {1, 0, 0, 0};  // w, x, y, z
    uint8_t health = 100;
    uint8_t armour = 0;
    uint8_t weapon = 0;
    uint8_t specialAction = 0;
    float vel[3] = {0, 0, 0};
    float surfOffset[3] = {0, 0, 0};
    uint16_t surfId = 0;
    uint16_t animId = 0;
    uint16_t animFlags = 0;
};

struct InCarData {
    uint16_t vehicleId = 0;
    uint16_t lrKey = 0;
    uint16_t udKey = 0;
    uint16_t keys = 0;
    float quat[4] = {1, 0, 0, 0};  // w, x, y, z
    float pos[3] = {0, 0, 0};
    float vel[3] = {0, 0, 0};
    float vehicleHealth = 1000.0f;
    uint8_t playerHealth = 100;
    uint8_t playerArmour = 0;
    uint8_t weapon = 0;
    uint8_t siren = 0;
    uint8_t landingGear = 0;
    uint16_t trailerId = 0;
    uint32_t hydraThrust = 0;
};

struct DialogInfo {
    int16_t id = -1;
    uint8_t style = 0;  // 0=MSGBOX, 1=INPUT, 2=LIST, 3=PASSWORD, 4=TABLIST, 5=TABLIST_HEADERS
    std::string title;
    std::string button1;
    std::string button2;
    std::string body;
};

struct RemotePlayer {
    uint16_t id = 0;
    std::string name;
    uint32_t color = 0xFFFFFFFF;
    uint32_t skin = 0;
    bool streamedIn = false;
    uint16_t vehicleId = 0;
    uint8_t seatId = 0;
    float pos[3] = {0, 0, 0};
    float angle = 0.0f;
    float vel[3] = {0, 0, 0};
    uint8_t health = 100;
    uint8_t armour = 0;
    uint8_t weapon = 0;
    uint32_t lastSyncMs = 0;
};

struct RemoteVehicle {
    uint16_t id = 0;
    uint32_t modelId = 411;
    float pos[3] = {0, 0, 0};
    float quat[4] = {1, 0, 0, 0};
    bool hasQuat = false;
    float angle = 0.0f;
    float vel[3] = {0, 0, 0};
    uint8_t color1 = 0;
    uint8_t color2 = 0;
    float health = 1000.0f;
    uint16_t driverId = 0xFFFF;
    uint8_t siren = 0;
};

struct SpawnInfo {
    bool valid = false;
    uint8_t team = 0;
    uint32_t skin = 0;
    float pos[3] = {2495.0f, -1686.0f, 13.8f};
    float angle = 0.0f;
};

struct WorldObject {
    uint16_t id = 0;
    uint32_t modelId = 0;
    float pos[3] = {0, 0, 0};
    float rot[3] = {0, 0, 0};  // degrees
    float drawDistance = 0.0f;
};

struct RemovedBuilding {
    int32_t modelId = -1;
    float pos[3] = {0, 0, 0};
    float radius = 0.0f;
};

struct TextLabel3D {
    uint16_t id = 0;
    uint32_t color = 0xFFFFFFFF;
    float pos[3] = {0, 0, 0};
    float drawDistance = 40.0f;
    bool testLOS = false;
    uint16_t attachPlayerId = 0xFFFF;
    uint16_t attachVehicleId = 0xFFFF;
    std::string text;
};

struct WorldPickup {
    int32_t id = 0;
    int32_t modelId = 0;
    int32_t type = 0;
    float pos[3] = {0, 0, 0};
};

struct CustomModelDef {
    uint32_t poolId = 0;
    uint8_t type = 0;          // 1 = Skin, 2 = Object
    int32_t virtualWorld = -1;
    int32_t baseId = 0;
    int32_t newId = 0;
    uint32_t dffChecksum = 0;
    uint32_t txdChecksum = 0;
    uint32_t dffSize = 0;
    uint32_t txdSize = 0;
};

struct Callbacks {
    std::function<void(const uint8_t *data, size_t len)> sendRawDatagram;
    std::function<void(uint32_t rgba, const std::string &text)> onChatMessage;
    std::function<void(const std::string &status)> onStateChange;
    std::function<void(float x, float y, float z, float angle, bool hasAngle)> onLocalTeleport;
    std::function<void(uint32_t skin)> onLocalSkin;
    std::function<void(uint8_t weather)> onWeather;
    std::function<void(uint8_t hour, uint8_t minute)> onTime;
    std::function<void(const RemotePlayer &p)> onPlayerStreamIn;
    std::function<void(uint16_t playerId)> onPlayerStreamOut;
    std::function<void(const RemotePlayer &p)> onPlayerSync;
    std::function<void(const RemoteVehicle &v)> onVehicleStreamIn;
    std::function<void(uint16_t vehicleId)> onVehicleStreamOut;
    std::function<void(const RemotePlayer &driver, const RemoteVehicle &v)> onVehicleSync;
    std::function<void(uint16_t playerId, uint16_t vehicleId, uint8_t passenger)> onRemoteEnterVehicle;
    std::function<void(uint16_t playerId, uint16_t vehicleId)> onRemoteExitVehicle;
    std::function<void(uint16_t vehicleId, uint8_t seatId)> onPutLocalInVehicle;
    std::function<void(const DialogInfo &dlg)> onShowDialog;
    std::function<void(float x, float y, float z)> onCameraPos;
    std::function<void(float x, float y, float z)> onCameraLookAt;
    std::function<void()> onCameraBehind;
    std::function<void(bool isPos, float fx, float fy, float fz, float tx, float ty, float tz, uint32_t timeMs, uint8_t cut)> onInterpolateCamera;
    std::function<void(uint8_t interiorId)> onSetInterior;
    std::function<void(const WorldObject &obj)> onObjectCreate;
    std::function<void(uint16_t objectId, float x, float y, float z)> onObjectSetPos;
    std::function<void(uint16_t objectId, float rx, float ry, float rz)> onObjectSetRot;
    std::function<void(uint16_t objectId)> onObjectDestroy;
    std::function<void(const RemovedBuilding &rb)> onRemoveBuilding;
    std::function<void(const TextLabel3D &label)> onTextLabelShow;
    std::function<void(uint16_t labelId)> onTextLabelHide;
    std::function<void(const WorldPickup &pickup)> onPickupCreate;
    std::function<void(int32_t pickupId)> onPickupDestroy;
    std::function<void(const CustomModelDef &def)> onCustomModelDef;
    std::function<void(uint8_t fileType, uint32_t checksum, const std::string &url)> onCustomModelUrl;
    std::function<void(uint8_t rpcId)> onUnhandledRpc;
};

// Pure crypto helpers exposed for unit testing.
bool EncryptSampDatagram(const uint8_t *src, size_t len, uint16_t serverPort, uint8_t *out);
bool GenerateSampAuthResponse(const char *challenge, size_t len, char out[41]);

class RakNetClient {
public:
    void setCallbacks(Callbacks cb) { cb_ = std::move(cb); }

    void connect(const std::string &nickname, uint16_t serverPort, const std::string &password = "", bool useDL = false);
    void disconnect();

    // Feed one raw incoming UDP datagram received from WebSocket relay (or UDP socket).
    void onRawDatagram(const uint8_t *data, size_t len, uint32_t nowMs);

    // Periodic tick (handles handshake retries, ACKs, keepalive pings).
    void tick(uint32_t nowMs);

    // Gameplay outbound APIs (active once state() >= ConnState::Spawned).
    void sendOnFootSync(const OnFootData &sync);
    void sendInCarSync(const InCarData &sync);
    void sendEnterVehicle(uint16_t vehicleId, uint8_t passenger = 0);
    void sendExitVehicle(uint16_t vehicleId);
    void sendDialogResponse(int16_t dialogId, uint8_t response, int16_t listItem, const std::string &inputText);
    void sendPickedUpPickup(int32_t pickupId);
    void sendChat(const std::string &text);
    void sendCommand(const std::string &cmd);
    void requestClass(uint16_t classId);
    void requestSpawn();
    void sendSpawn();

    ConnState state() const { return state_; }
    uint16_t localPlayerId() const { return localPlayerId_; }
    const std::string &nickname() const { return nickname_; }
    const SpawnInfo &spawnInfo() const { return spawnInfo_; }
    const std::map<uint16_t, RemotePlayer> &players() const { return players_; }
    const std::map<uint16_t, RemoteVehicle> &vehicles() const { return vehicles_; }
    const std::map<uint8_t, uint32_t> &rpcStats() const { return rpcCounts_; }
    uint32_t customModelCount() const { return customModelCount_; }

private:
    struct SplitAssembly {
        uint32_t count = 0;
        uint32_t received = 0;
        std::vector<std::vector<uint8_t>> chunks;
    };

    void setState(ConnState s, const char *label);
    void sendEncrypted(const uint8_t *plain, size_t len);
    void sendOpenConnRequest(uint16_t cookie);
    void sendPacket(const uint8_t *payload, size_t bitLen, uint8_t reliability, uint8_t channel = 0);
    void sendRpc(uint8_t rpcId, const uint8_t *payload, size_t bitLen);
    void flushAcks();
    void handleInternalMessage(const uint8_t *data, size_t bitLen, uint32_t nowMs);
    void handleRpc(uint8_t rpcId, const uint8_t *data, size_t bitLen, uint32_t nowMs);
    void handleFootSync(const uint8_t *data, size_t bitLen, uint32_t nowMs);
    void handleVehicleSync(const uint8_t *data, size_t bitLen, uint32_t nowMs);

    Callbacks cb_;
    ConnState state_ = ConnState::Disconnected;
    std::string nickname_ = "WebPlayer";
    std::string password_;
    uint16_t serverPort_ = 7777;
    uint16_t cookie_ = 0;
    uint16_t localPlayerId_ = 0;
    uint32_t challenge_ = 0;
    uint16_t nextMsgNum_ = 0;
    uint16_t nextOrderIdx_[32] = {};
    uint32_t lastHandshakeMs_ = 0;
    uint32_t lastPingMs_ = 0;
    uint32_t lastAckFlushMs_ = 0;
    bool useDL_ = false;
    bool finishDownloadSent_ = false;
    bool spectating_ = false;
    uint32_t initGameMs_ = 0;
    uint32_t customModelCount_ = 0;
    uint32_t lastModelReqMs_ = 0;
    bool spawnRequested_ = false;
    SpawnInfo spawnInfo_;
    std::vector<uint16_t> pendingAcks_;
    std::map<uint16_t, SplitAssembly> splitPackets_;
    std::map<uint16_t, RemotePlayer> players_;
    std::map<uint16_t, RemoteVehicle> vehicles_;
    std::map<uint8_t, uint32_t> rpcCounts_;
    std::set<uint32_t> requestedDffs_;
    std::set<uint32_t> requestedTxds_;
};

}  // namespace samp
