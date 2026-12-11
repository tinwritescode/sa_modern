// Minimal SA-MP 0.3.7 / open.mp RakNet 3.62 client implementation.
// Wire encryption, auth response, and BitStream framing match openmultiplayer/RakNet (RAKNET_LEGACY).
#include "raknet_client.h"
#include "samp_bitstream.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace samp {

namespace {

// RakNet 3.62 (RAKNET_LEGACY) packet IDs
constexpr uint8_t ID_INTERNAL_PING = 6;
constexpr uint8_t ID_CONNECTED_PONG = 9;
constexpr uint8_t ID_CONNECTION_REQUEST = 11;
constexpr uint8_t ID_AUTH_KEY = 12;
constexpr uint8_t ID_RPC = 20;
constexpr uint8_t ID_OPEN_CONNECTION_REQUEST = 24;
constexpr uint8_t ID_OPEN_CONNECTION_REPLY = 25;
constexpr uint8_t ID_OPEN_CONNECTION_COOKIE = 26;
constexpr uint8_t ID_NEW_INCOMING_CONNECTION = 30;
constexpr uint8_t ID_NO_FREE_INCOMING_CONNECTIONS = 31;
constexpr uint8_t ID_DISCONNECTION_NOTIFICATION = 32;
constexpr uint8_t ID_CONNECTION_LOST = 33;
constexpr uint8_t ID_CONNECTION_REQUEST_ACCEPTED = 34;
constexpr uint8_t ID_CONNECTION_BANNED = 36;
constexpr uint8_t ID_INVALID_PASSWORD = 37;
constexpr uint8_t ID_TIMESTAMP = 40;
constexpr uint8_t ID_VEHICLE_SYNC = 200;
constexpr uint8_t ID_AIM_SYNC = 203;
constexpr uint8_t ID_BULLET_SYNC = 206;
constexpr uint8_t ID_PLAYER_SYNC = 207;
constexpr uint8_t ID_PASSENGER_SYNC = 211;

// RakNet 3.62 (RAKNET_LEGACY) reliability enum (+6 offset)
constexpr uint8_t REL_UNRELIABLE = 6;
constexpr uint8_t REL_UNRELIABLE_SEQ = 7;
constexpr uint8_t REL_RELIABLE = 8;
constexpr uint8_t REL_RELIABLE_ORDERED = 9;
constexpr uint8_t REL_RELIABLE_SEQ = 10;

constexpr uint16_t SAMP_COOKIE_XOR = 0x6969;
constexpr uint32_t SAMP_NETGAME_VERSION_037 = 4057;   // SA-MP 0.3.7
constexpr uint32_t SAMP_NETGAME_VERSION_03DL = 4062;  // SA-MP 0.3.DL-R1

// SA-MP / open.mp RPC IDs
constexpr uint8_t RPC_SET_PLAYER_POS = 12;
constexpr uint8_t RPC_SET_PLAYER_POS_FINDZ = 13;
constexpr uint8_t RPC_SET_PLAYER_HEALTH = 14;
constexpr uint8_t RPC_TOGGLE_CONTROLLABLE = 15;
constexpr uint8_t RPC_SET_PLAYER_FACING_ANGLE = 19;
constexpr uint8_t RPC_RESET_WEAPONS = 21;
constexpr uint8_t RPC_GIVE_WEAPON = 22;
constexpr uint8_t RPC_SET_VEHICLE_PARAMS = 24;
constexpr uint8_t RPC_CLIENT_JOIN = 25;
constexpr uint8_t RPC_ENTER_VEHICLE = 26;
constexpr uint8_t RPC_SET_PLAYER_TIME = 29;
constexpr uint8_t RPC_WORLD_PLAYER_ADD = 32;
constexpr uint8_t RPC_SHOW_TEXT_LABEL = 36;
constexpr uint8_t RPC_DISABLE_CHECKPOINT = 37;
constexpr uint8_t RPC_SET_RACE_CHECKPOINT = 38;
constexpr uint8_t RPC_DISABLE_RACE_CHECKPOINT = 39;
constexpr uint8_t RPC_PLAY_AUDIO_STREAM = 41;
constexpr uint8_t RPC_STOP_AUDIO_STREAM = 42;
constexpr uint8_t RPC_REMOVE_BUILDING = 43;
constexpr uint8_t RPC_CREATE_OBJECT = 44;
constexpr uint8_t RPC_SET_OBJECT_POS = 45;
constexpr uint8_t RPC_SET_OBJECT_ROT = 46;
constexpr uint8_t RPC_DESTROY_OBJECT = 47;
constexpr uint8_t RPC_COMMAND = 50;
constexpr uint8_t RPC_SPAWN = 52;
constexpr uint8_t RPC_SET_MAP_ICON = 56;
constexpr uint8_t RPC_HIDE_TEXT_LABEL = 58;
constexpr uint8_t RPC_SHOW_DIALOG = 61;
constexpr uint8_t RPC_DIALOG_RESPONSE = 62;
constexpr uint8_t RPC_DESTROY_PICKUP = 63;
constexpr uint8_t RPC_SET_PLAYER_ARMOUR = 66;
constexpr uint8_t RPC_SET_ARMED_WEAPON = 67;
constexpr uint8_t RPC_SET_SPAWN_INFO = 68;
constexpr uint8_t RPC_PUT_PLAYER_IN_VEHICLE = 70;
constexpr uint8_t RPC_REMOVE_FROM_VEHICLE = 71;
constexpr uint8_t RPC_GAME_TEXT = 73;
constexpr uint8_t RPC_ATTACH_OBJECT_TO_PLAYER = 75;
constexpr uint8_t RPC_INTERPOLATE_CAMERA = 82;
constexpr uint8_t RPC_SET_OBJECT_MATERIAL = 84;
constexpr uint8_t RPC_STOP_FLASH_GANG_ZONE = 85;
constexpr uint8_t RPC_APPLY_ANIMATION = 86;
constexpr uint8_t RPC_CLEAR_ANIMATIONS = 87;
constexpr uint8_t RPC_SET_SPECIAL_ACTION = 88;
constexpr uint8_t RPC_CLIENT_MESSAGE = 93;
constexpr uint8_t RPC_SET_WORLD_TIME = 94;
constexpr uint8_t RPC_CREATE_PICKUP = 95;
constexpr uint8_t RPC_MOVE_OBJECT = 99;
constexpr uint8_t RPC_CHAT = 101;
constexpr uint8_t RPC_CLIENT_CHECK = 103;
constexpr uint8_t RPC_TEXTDRAW_SET_STRING = 105;
constexpr uint8_t RPC_VEHICLE_DAMAGE_STATUS = 106;
constexpr uint8_t RPC_SET_CHECKPOINT = 107;
constexpr uint8_t RPC_SHOW_GANG_ZONE = 108;
constexpr uint8_t RPC_SET_ATTACHED_OBJECT = 113;
constexpr uint8_t RPC_GIVE_TAKE_DAMAGE = 115;
constexpr uint8_t RPC_HIDE_GANG_ZONE = 120;
constexpr uint8_t RPC_FLASH_GANG_ZONE = 121;
constexpr uint8_t RPC_STOP_OBJECT = 122;
constexpr uint8_t RPC_TOGGLE_SPECTATING = 124;
constexpr uint8_t RPC_REQUEST_CLASS = 128;
constexpr uint8_t RPC_REQUEST_SPAWN = 129;
constexpr uint8_t RPC_PICKED_UP_PICKUP = 131;
constexpr uint8_t RPC_SHOW_TEXTDRAW = 134;
constexpr uint8_t RPC_HIDE_TEXTDRAW = 135;
constexpr uint8_t RPC_SERVER_JOIN = 137;
constexpr uint8_t RPC_SERVER_QUIT = 138;
constexpr uint8_t RPC_INIT_GAME = 139;
constexpr uint8_t RPC_REMOVE_MAP_ICON = 144;
constexpr uint8_t RPC_SET_VEHICLE_HEALTH = 147;
constexpr uint8_t RPC_SET_WEATHER = 152;
constexpr uint8_t RPC_SET_PLAYER_SKIN = 153;
constexpr uint8_t RPC_EXIT_VEHICLE = 154;
constexpr uint8_t RPC_SET_INTERIOR = 156;
constexpr uint8_t RPC_SET_CAMERA_POS = 157;
constexpr uint8_t RPC_SET_CAMERA_LOOK_AT = 158;
constexpr uint8_t RPC_SET_VEHICLE_POS = 159;
constexpr uint8_t RPC_SET_CAMERA_BEHIND = 162;
constexpr uint8_t RPC_WORLD_PLAYER_REMOVE = 163;
constexpr uint8_t RPC_WORLD_VEHICLE_ADD = 164;
constexpr uint8_t RPC_WORLD_VEHICLE_REMOVE = 165;
constexpr uint8_t RPC_SHOW_ACTOR = 171;
constexpr uint8_t RPC_HIDE_ACTOR = 172;
constexpr uint8_t RPC_APPLY_ACTOR_ANIM = 173;
constexpr uint8_t RPC_CLEAR_ACTOR_ANIM = 174;
constexpr uint8_t RPC_MODEL_REQUEST = 179;
constexpr uint8_t RPC_REQUEST_DFF = 181;
constexpr uint8_t RPC_REQUEST_TXD = 182;
constexpr uint8_t RPC_MODEL_URL = 183;
constexpr uint8_t RPC_FINISH_DOWNLOAD = 184;
constexpr uint8_t RPC_DOWNLOAD_COMPLETED = 185;

// Compact self-contained SHA-1 for SAMPRakNet::GenerateAuthResponse.
struct Sha1 {
    uint32_t state[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
    uint64_t bitCount = 0;
    uint8_t block[64] = {};
    size_t blockLen = 0;

    static uint32_t rol(uint32_t v, unsigned n) { return (v << n) | (v >> (32 - n)); }

    void transform(const uint8_t b[64]) {
        uint32_t w[80];
        for (int i = 0; i < 16; ++i) {
            w[i] = (uint32_t(b[i * 4]) << 24) | (uint32_t(b[i * 4 + 1]) << 16) |
                   (uint32_t(b[i * 4 + 2]) << 8) | uint32_t(b[i * 4 + 3]);
        }
        for (int i = 16; i < 80; ++i) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = state[0], bb = state[1], c = state[2], d = state[3], e = state[4];
        for (int i = 0; i < 80; ++i) {
            uint32_t f, k;
            if (i < 20) { f = (bb & c) | ((~bb) & d); k = 0x5A827999u; }
            else if (i < 40) { f = bb ^ c ^ d; k = 0x6ED9EBA1u; }
            else if (i < 60) { f = (bb & c) | (bb & d) | (c & d); k = 0x8F1BBCDCu; }
            else { f = bb ^ c ^ d; k = 0xCA62C1D6u; }
            uint32_t tmp = rol(a, 5) + f + e + k + w[i];
            e = d; d = c; c = rol(bb, 30); bb = a; a = tmp;
        }
        state[0] += a; state[1] += bb; state[2] += c; state[3] += d; state[4] += e;
    }

    void update(const uint8_t *data, size_t len) {
        bitCount += uint64_t(len) * 8;
        for (size_t i = 0; i < len; ++i) {
            block[blockLen++] = data[i];
            if (blockLen == 64) { transform(block); blockLen = 0; }
        }
    }

    void final(uint8_t digest[20]) {
        uint64_t totalBits = bitCount;
        block[blockLen++] = 0x80;
        if (blockLen > 56) {
            while (blockLen < 64) block[blockLen++] = 0;
            transform(block);
            blockLen = 0;
        }
        while (blockLen < 56) block[blockLen++] = 0;
        for (int i = 7; i >= 0; --i) block[blockLen++] = static_cast<uint8_t>((totalBits >> (i * 8)) & 0xFF);
        transform(block);
        for (int i = 0; i < 5; ++i) {
            digest[i * 4 + 0] = static_cast<uint8_t>((state[i] >> 24) & 0xFF);
            digest[i * 4 + 1] = static_cast<uint8_t>((state[i] >> 16) & 0xFF);
            digest[i * 4 + 2] = static_cast<uint8_t>((state[i] >> 8) & 0xFF);
            digest[i * 4 + 3] = static_cast<uint8_t>(state[i] & 0xFF);
        }
    }
};

}  // namespace

bool GenerateSampAuthResponse(const char *challenge, size_t len, char out[41]) {
    if (!challenge || len > 255) return false;
    const void *nul = std::memchr(challenge, 0, len);
    if (nul) len = static_cast<size_t>(static_cast<const char *>(nul) - challenge);

    Sha1 sha;
    sha.update(reinterpret_cast<const uint8_t *>(challenge), len);
    uint8_t digest[20];
    sha.final(digest);

    static const uint8_t transform[100] = {
        0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D,
        0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x80,
        0x08, 0x06, 0x00, 0x00, 0x00, 0xE4, 0xB5, 0xB7, 0x0A, 0x00, 0x00, 0x00,
        0x09, 0x70, 0x48, 0x59, 0x73, 0x00, 0x00, 0x0B, 0x13, 0x00, 0x00, 0x0B,
        0x13, 0x01, 0x00, 0x9A, 0x9C, 0x18, 0x00, 0x00, 0x00, 0x04, 0x67, 0x41,
        0x4D, 0x41, 0x00, 0x00, 0xB1, 0x8E, 0x7C, 0xFB, 0x51, 0x93, 0x00, 0x00,
        0x00, 0x20, 0x63, 0x48, 0x52, 0x4D, 0x00, 0x00, 0x7A, 0x25, 0x00, 0x00,
        0x80, 0x83, 0x00, 0x00, 0xF9, 0xFF, 0x00, 0x00, 0x80, 0xE9, 0x00, 0x00,
        0x75, 0x30, 0x00, 0x00,
    };
    static const uint8_t salt[20] = {
        0xFF, 0x25, 0x34, 0x39, 0x4D, 0x00, 0x90, 0x90, 0x90, 0x90,
        0x56, 0x57, 0x50, 0x8B, 0x44, 0x24, 0x14, 0x8D, 0x0C, 0x80,
    };
    static const uint8_t xorValues[4] = {0x2F, 0x45, 0x6F, 0xDB};
    static const char hex[] = "0123456789ABCDEF";

    for (unsigned i = 0; i < 20; ++i) {
        uint8_t v = digest[(i & ~3u) + 3 - (i & 3)];
        for (uint8_t entry : transform) v ^= entry ^ xorValues[i / 5];
        v ^= salt[i];
        out[i * 2] = hex[v >> 4];
        out[i * 2 + 1] = hex[v & 15];
    }
    out[40] = '\0';
    return true;
}

bool EncryptSampDatagram(const uint8_t *src, size_t len, uint16_t serverPort, uint8_t *out) {
    if (!src || !out || len == 0 || len >= 1499) return false;
    static const uint8_t key[256] = {
        0x27, 0x69, 0xFD, 0x87, 0x60, 0x7D, 0x83, 0x02, 0xF2, 0x3F, 0x71, 0x99, 0xA3, 0x7C, 0x1B, 0x9D,
        0x76, 0x30, 0x23, 0x25, 0xC5, 0x82, 0x9B, 0xEB, 0x1E, 0xFA, 0x46, 0x4F, 0x98, 0xC9, 0x37, 0x88,
        0x18, 0xA2, 0x68, 0xD6, 0xD7, 0x22, 0xD1, 0x74, 0x7A, 0x79, 0x2E, 0xD2, 0x6D, 0x48, 0x0F, 0xB1,
        0x62, 0x97, 0xBC, 0x8B, 0x59, 0x7F, 0x29, 0xB6, 0xB9, 0x61, 0xBE, 0xC8, 0xC1, 0xC6, 0x40, 0xEF,
        0x11, 0x6A, 0xA5, 0xC7, 0x3A, 0xF4, 0x4C, 0x13, 0x6C, 0x2B, 0x1C, 0x54, 0x56, 0x55, 0x53, 0xA8,
        0xDC, 0x9C, 0x9A, 0x16, 0xDD, 0xB0, 0xF5, 0x2D, 0xFF, 0xDE, 0x8A, 0x90, 0xFC, 0x95, 0xEC, 0x31,
        0x85, 0xC2, 0x01, 0x06, 0xDB, 0x28, 0xD8, 0xEA, 0xA0, 0xDA, 0x10, 0x0E, 0xF0, 0x2A, 0x6B, 0x21,
        0xF1, 0x86, 0xFB, 0x65, 0xE1, 0x6F, 0xF6, 0x26, 0x33, 0x39, 0xAE, 0xBF, 0xD4, 0xE4, 0xE9, 0x44,
        0x75, 0x3D, 0x63, 0xBD, 0xC0, 0x7B, 0x9E, 0xA6, 0x5C, 0x1F, 0xB2, 0xA4, 0xC4, 0x8D, 0xB3, 0xFE,
        0x8F, 0x19, 0x8C, 0x4D, 0x5E, 0x34, 0xCC, 0xF9, 0xB5, 0xF3, 0xF8, 0xA1, 0x50, 0x04, 0x93, 0x73,
        0xE0, 0xBA, 0xCB, 0x45, 0x35, 0x1A, 0x49, 0x47, 0x6E, 0x2F, 0x51, 0x12, 0xE2, 0x4A, 0x72, 0x05,
        0x66, 0x70, 0xB8, 0xCD, 0x00, 0xE5, 0xBB, 0x24, 0x58, 0xEE, 0xB4, 0x80, 0x81, 0x36, 0xA9, 0x67,
        0x5A, 0x4B, 0xE8, 0xCA, 0xCF, 0x9F, 0xE3, 0xAC, 0xAA, 0x14, 0x5B, 0x5F, 0x0A, 0x3B, 0x77, 0x92,
        0x09, 0x15, 0x4E, 0x94, 0xAD, 0x17, 0x64, 0x52, 0xD3, 0x38, 0x43, 0x0D, 0x0C, 0x07, 0x3C, 0x1D,
        0xAF, 0xED, 0xE7, 0x08, 0xB7, 0x03, 0xE6, 0x8E, 0xAB, 0x91, 0x89, 0x3E, 0x2C, 0x96, 0x42, 0xD9,
        0x78, 0xDF, 0xD0, 0x57, 0x5D, 0x84, 0x41, 0x7E, 0xCE, 0xF7, 0x32, 0xC3, 0xD5, 0x20, 0x0B, 0xA7,
    };
    uint8_t checksum = 0;
    const uint8_t portKey = static_cast<uint8_t>(serverPort ^ 0xCC);
    for (size_t i = 0; i < len; ++i) {
        checksum ^= src[i] & 0xAA;
        out[i + 1] = key[src[i]];
        if (i & 1) out[i + 1] ^= portKey;
    }
    out[0] = checksum;
    return true;
}

void RakNetClient::setState(ConnState s, const char *label) {
    state_ = s;
    if (cb_.onStateChange) cb_.onStateChange(label);
}

void RakNetClient::sendEncrypted(const uint8_t *plain, size_t len) {
    if (!cb_.sendRawDatagram) return;
    uint8_t enc[1500];
    if (!EncryptSampDatagram(plain, len, serverPort_, enc)) return;
    cb_.sendRawDatagram(enc, len + 1);
}

void RakNetClient::sendOpenConnRequest(uint16_t cookie) {
    uint8_t pkt[3];
    pkt[0] = ID_OPEN_CONNECTION_REQUEST;
    pkt[1] = static_cast<uint8_t>(cookie & 0xFF);
    pkt[2] = static_cast<uint8_t>((cookie >> 8) & 0xFF);
    sendEncrypted(pkt, sizeof(pkt));
}

void RakNetClient::connect(const std::string &nickname, uint16_t serverPort, const std::string &password, bool useDL) {
    nickname_ = nickname.empty() ? "WebPlayer" : nickname.substr(0, 20);
    password_ = password;
    serverPort_ = serverPort;
    useDL_ = useDL;
    finishDownloadSent_ = false;
    spectating_ = false;
    initGameMs_ = 0;
    customModelCount_ = 0;
    lastModelReqMs_ = 0;
    cookie_ = 0;
    localPlayerId_ = 0;
    challenge_ = 0;
    nextMsgNum_ = 0;
    std::memset(nextOrderIdx_, 0, sizeof(nextOrderIdx_));
    pendingAcks_.clear();
    splitPackets_.clear();
    players_.clear();
    vehicles_.clear();
    rpcCounts_.clear();
    requestedDffs_.clear();
    requestedTxds_.clear();
    spawnInfo_ = SpawnInfo{};
    spawnRequested_ = false;
    lastHandshakeMs_ = 0;
    lastPingMs_ = 0;
    lastAckFlushMs_ = 0;
    setState(ConnState::RequestingCookie, "Requesting cookie...");
    sendOpenConnRequest(0);
}

void RakNetClient::disconnect() {
    if (state_ >= ConnState::RequestingConnection) {
        uint8_t id = ID_DISCONNECTION_NOTIFICATION;
        sendPacket(&id, 8, REL_RELIABLE_ORDERED, 0);
    }
    setState(ConnState::Disconnected, "Disconnected");
}

void RakNetClient::sendPacket(const uint8_t *payload, size_t bitLen, uint8_t reliability, uint8_t channel) {
    BitStream bs;
    if (!pendingAcks_.empty()) {
        bs.writeBit(true);
        std::sort(pendingAcks_.begin(), pendingAcks_.end());
        pendingAcks_.erase(std::unique(pendingAcks_.begin(), pendingAcks_.end()), pendingAcks_.end());
        // Compress consecutive ACKs into ranges
        struct Range { uint16_t lo, hi; };
        std::vector<Range> ranges;
        for (uint16_t n : pendingAcks_) {
            if (!ranges.empty() && n == uint16_t(ranges.back().hi + 1)) {
                ranges.back().hi = n;
            } else {
                ranges.push_back({n, n});
            }
        }
        bs.writeCompressedU16(static_cast<uint16_t>(ranges.size()));
        for (const auto &r : ranges) {
            bool eq = (r.lo == r.hi);
            bs.writeBit(eq);
            bs.write(r.lo);
            if (!eq) bs.write(r.hi);
        }
        pendingAcks_.clear();
    } else {
        bs.writeBit(false);
    }

    uint16_t msgNum = nextMsgNum_++;
    bs.write(msgNum);
    bs.writeBits(&reliability, 4, true);
    if (reliability == REL_UNRELIABLE_SEQ || reliability == REL_RELIABLE_SEQ || reliability == REL_RELIABLE_ORDERED) {
        bs.writeBits(&channel, 5, true);
        uint16_t orderIdx = nextOrderIdx_[channel & 31]++;
        bs.write(orderIdx);
    }
    bs.writeBit(false);  // not split
    bs.writeCompressedU16(static_cast<uint16_t>(bitLen));
    bs.writeAlignedBytes(payload, (bitLen + 7) >> 3);

    sendEncrypted(bs.data(), bs.bytesUsed());
}

void RakNetClient::flushAcks() {
    if (pendingAcks_.empty()) return;
    BitStream bs;
    bs.writeBit(true);
    std::sort(pendingAcks_.begin(), pendingAcks_.end());
    pendingAcks_.erase(std::unique(pendingAcks_.begin(), pendingAcks_.end()), pendingAcks_.end());
    struct Range { uint16_t lo, hi; };
    std::vector<Range> ranges;
    for (uint16_t n : pendingAcks_) {
        if (!ranges.empty() && n == uint16_t(ranges.back().hi + 1)) {
            ranges.back().hi = n;
        } else {
            ranges.push_back({n, n});
        }
    }
    bs.writeCompressedU16(static_cast<uint16_t>(ranges.size()));
    for (const auto &r : ranges) {
        bool eq = (r.lo == r.hi);
        bs.writeBit(eq);
        bs.write(r.lo);
        if (!eq) bs.write(r.hi);
    }
    pendingAcks_.clear();
    sendEncrypted(bs.data(), bs.bytesUsed());
}

void RakNetClient::sendRpc(uint8_t rpcId, const uint8_t *payload, size_t bitLen) {
    BitStream bs;
    bs.write(ID_RPC);
    bs.write(rpcId);
    bs.writeCompressedU32(static_cast<uint32_t>(bitLen));
    if (bitLen > 0 && payload) {
        bs.writeBits(payload, bitLen, false);
    } else {
        bs.writeCompressedU32(0);
    }
    sendPacket(bs.data(), bs.bitsUsed(), REL_RELIABLE_ORDERED, 0);
}

void RakNetClient::tick(uint32_t nowMs) {
    if (state_ == ConnState::Disconnected) return;

    if (state_ == ConnState::RequestingCookie && (lastHandshakeMs_ == 0 || nowMs - lastHandshakeMs_ > 1000)) {
        lastHandshakeMs_ = nowMs;
        sendOpenConnRequest(0);
    } else if (state_ == ConnState::RequestingOpen && (nowMs - lastHandshakeMs_ > 1000)) {
        lastHandshakeMs_ = nowMs;
        sendOpenConnRequest(static_cast<uint16_t>(cookie_ ^ SAMP_COOKIE_XOR));
    }

    if (!pendingAcks_.empty() && nowMs - lastAckFlushMs_ >= 40) {
        lastAckFlushMs_ = nowMs;
        flushAcks();
    }

    if (state_ >= ConnState::Connected && nowMs - lastPingMs_ >= 3000) {
        lastPingMs_ = nowMs;
        BitStream ping;
        ping.write(ID_INTERNAL_PING);
        ping.write(nowMs);
        sendPacket(ping.data(), ping.bitsUsed(), REL_UNRELIABLE, 0);
    }

    // In 0.3.DL mode, once ModelRequest (179) stream settles, notify server FinishDownload (184)
    if (useDL_ && !finishDownloadSent_ && lastModelReqMs_ != 0 && nowMs - lastModelReqMs_ >= 350) {
        finishDownloadSent_ = true;
        sendRpc(RPC_FINISH_DOWNLOAD, nullptr, 0);
    }

    // Auto-spawn only on servers that don't hold the player in TogglePlayerSpectating (RP login screen)
    if (!spectating_ && !spawnRequested_ && state_ == ConnState::Joined &&
        initGameMs_ != 0 && nowMs - initGameMs_ >= 600) {
        spawnRequested_ = true;
        requestClass(0);
    }
}

void RakNetClient::onRawDatagram(const uint8_t *data, size_t len, uint32_t nowMs) {
    if (!data || len == 0 || state_ == ConnState::Disconnected) return;

    // Unconnected handshake responses (unencrypted)
    if (state_ == ConnState::RequestingCookie || state_ == ConnState::RequestingOpen) {
        uint8_t id = data[0];
        if (id == ID_OPEN_CONNECTION_COOKIE && len == 3) {
            cookie_ = static_cast<uint16_t>(data[1] | (uint16_t(data[2]) << 8));
            lastHandshakeMs_ = nowMs;
            setState(ConnState::RequestingOpen, "Cookie received, opening connection...");
            sendOpenConnRequest(static_cast<uint16_t>(cookie_ ^ SAMP_COOKIE_XOR));
            return;
        }
        if (id == ID_OPEN_CONNECTION_REPLY && len <= 2) {
            setState(ConnState::RequestingConnection, "Authenticating...");
            BitStream req;
            req.write(ID_CONNECTION_REQUEST);
            if (!password_.empty()) {
                req.writeBits(reinterpret_cast<const uint8_t *>(password_.data()), password_.size() * 8, true);
            }
            sendPacket(req.data(), req.bitsUsed(), REL_RELIABLE, 0);
            return;
        }
        if (id == ID_CONNECTION_BANNED) {
            setState(ConnState::Disconnected, "Banned from server");
            return;
        }
        if (id == ID_NO_FREE_INCOMING_CONNECTIONS) {
            setState(ConnState::Disconnected, "Server full");
            return;
        }
    }

    // Connected RakNet datagram (unencrypted from server in legacy SA-MP/open.mp)
    BitStream bs(data, len);
    bool hasAcks = false;
    if (!bs.readBit(hasAcks)) return;
    if (hasAcks) {
        uint16_t rangeCount = 0;
        if (!bs.readCompressedU16(rangeCount)) return;
        for (uint16_t i = 0; i < rangeCount; ++i) {
            bool eq = false;
            uint16_t lo = 0, hi = 0;
            if (!bs.readBit(eq) || !bs.read(lo)) return;
            if (!eq && !bs.read(hi)) return;
        }
    }

    // Parse 0..N internal packets in this datagram
    while (bs.unreadBits() >= 16) {
        uint16_t msgNum = 0;
        uint8_t rel = 0;
        if (!bs.read(msgNum) || !bs.readBits(&rel, 4, true)) break;

        if (rel == REL_UNRELIABLE_SEQ || rel == REL_RELIABLE_SEQ || rel == REL_RELIABLE_ORDERED) {
            uint8_t chan = 0;
            uint16_t orderIdx = 0;
            if (!bs.readBits(&chan, 5, true) || !bs.read(orderIdx)) break;
        }

        bool isSplit = false;
        if (!bs.readBit(isSplit)) break;
        uint16_t splitId = 0;
        uint32_t splitIdx = 0, splitCount = 0;
        if (isSplit) {
            if (!bs.read(splitId) || !bs.readCompressedU32(splitIdx) || !bs.readCompressedU32(splitCount)) break;
        }

        uint16_t bitLen = 0;
        if (!bs.readCompressedU16(bitLen) || bitLen == 0) break;
        size_t byteLen = (bitLen + 7) >> 3;
        std::vector<uint8_t> payload(byteLen);
        if (!bs.readAlignedBytes(payload.data(), byteLen)) break;

        if (rel == REL_RELIABLE || rel == REL_RELIABLE_ORDERED || rel == REL_RELIABLE_SEQ) {
            pendingAcks_.push_back(msgNum);
        }

        if (isSplit) {
            if (splitCount == 0 || splitCount > 256 || splitIdx >= splitCount) continue;
            auto &asmSlot = splitPackets_[splitId];
            if (asmSlot.count == 0) {
                asmSlot.count = splitCount;
                asmSlot.chunks.resize(splitCount);
            }
            if (asmSlot.chunks[splitIdx].empty()) {
                asmSlot.chunks[splitIdx] = std::move(payload);
                asmSlot.received++;
            }
            if (asmSlot.received == asmSlot.count) {
                std::vector<uint8_t> merged;
                for (const auto &c : asmSlot.chunks) merged.insert(merged.end(), c.begin(), c.end());
                splitPackets_.erase(splitId);
                handleInternalMessage(merged.data(), merged.size() * 8, nowMs);
            }
        } else {
            handleInternalMessage(payload.data(), bitLen, nowMs);
        }
    }

    if (!pendingAcks_.empty()) {
        lastAckFlushMs_ = nowMs;
        flushAcks();
    }
}

void RakNetClient::handleInternalMessage(const uint8_t *data, size_t bitLen, uint32_t nowMs) {
    if (!data || bitLen < 8) return;
    uint8_t pktId = data[0];
    size_t byteLen = (bitLen + 7) >> 3;

    if (pktId == ID_TIMESTAMP && byteLen > 5) {
        // Strip 1-byte ID_TIMESTAMP + 4-byte timestamp and dispatch inner packet
        handleInternalMessage(data + 5, bitLen - 40, nowMs);
        return;
    }

    switch (pktId) {
    case ID_AUTH_KEY: {
        if (byteLen < 2) return;
        uint8_t keyLen = data[1];
        if (byteLen < size_t(keyLen) + 2) return;
        char resp[41];
        if (!GenerateSampAuthResponse(reinterpret_cast<const char *>(data + 2), keyLen, resp)) return;
        BitStream out;
        out.write(ID_AUTH_KEY);
        out.write(uint8_t(40));
        out.writeBits(reinterpret_cast<const uint8_t *>(resp), 40 * 8, true);
        sendPacket(out.data(), out.bitsUsed(), REL_RELIABLE, 0);
        return;
    }
    case ID_CONNECTION_REQUEST_ACCEPTED: {
        BitStream bs(data, byteLen);
        bs.ignoreBytes(1);
        uint32_t addr = 0;
        uint16_t port = 0, pid = 0;
        uint32_t chall = 0;
        if (!bs.read(addr) || !bs.read(port) || !bs.read(pid) || !bs.read(chall)) return;
        localPlayerId_ = pid;
        challenge_ = chall;
        setState(ConnState::Connected, "Connected, sending ClientJoin...");

        // Complete RakNet 3.62 3-way handshake so server transitions peer to CONNECTED
        BitStream nic;
        nic.write(ID_NEW_INCOMING_CONNECTION);
        nic.write(addr);
        nic.write(port);
        sendPacket(nic.data(), nic.bitsUsed(), REL_RELIABLE, 0);

        // Send RPC_ClientJoin (25) with valid GPCI serial (hex divisible by 1001)
        const uint32_t netVer = useDL_ ? SAMP_NETGAME_VERSION_03DL : SAMP_NETGAME_VERSION_037;
        BitStream join;
        join.write(netVer);
        join.write(uint8_t(1));  // modded
        join.writeDynStr8(nickname_);
        join.write(static_cast<uint32_t>(challenge_ ^ netVer));
        join.writeDynStr8("3E900000000000000000000000000000000003E9");
        join.writeDynStr8(useDL_ ? "0.3.DL-R1" : "0.3.7");
        sendRpc(RPC_CLIENT_JOIN, join.data(), join.bitsUsed());
        return;
    }
    case ID_INTERNAL_PING: {
        BitStream bs(data, byteLen);
        bs.ignoreBytes(1);
        uint32_t ts = 0;
        if (!bs.read(ts)) return;
        BitStream pong;
        pong.write(ID_CONNECTED_PONG);
        pong.write(ts);
        pong.write(nowMs);
        sendPacket(pong.data(), pong.bitsUsed(), REL_UNRELIABLE, 0);
        return;
    }
    case ID_RPC: {
        BitStream bs(data, byteLen);
        bs.ignoreBytes(1);
        uint8_t rpcId = 0;
        uint32_t rpcBitLen = 0;
        if (!bs.read(rpcId) || !bs.readCompressedU32(rpcBitLen)) return;
        size_t rpcByteLen = (rpcBitLen + 7) >> 3;
        std::vector<uint8_t> rpcData(rpcByteLen);
        if (rpcBitLen > 0 && !bs.readBits(rpcData.data(), rpcBitLen, false)) return;
        handleRpc(rpcId, rpcData.data(), rpcBitLen, nowMs);
        return;
    }
    case ID_VEHICLE_SYNC:
        handleVehicleSync(data, bitLen, nowMs);
        return;
    case ID_AIM_SYNC:
        handleAimSync(data, bitLen, nowMs);
        return;
    case ID_BULLET_SYNC:
        handleBulletSync(data, bitLen, nowMs);
        return;
    case ID_PLAYER_SYNC:
        handleFootSync(data, bitLen, nowMs);
        return;
    case ID_PASSENGER_SYNC:
        handlePassengerSync(data, bitLen, nowMs);
        return;
    case ID_DISCONNECTION_NOTIFICATION:
    case ID_CONNECTION_LOST:
        setState(ConnState::Disconnected, "Server closed connection");
        return;
    case ID_INVALID_PASSWORD:
        setState(ConnState::Disconnected, "Invalid server password");
        return;
    default:
        return;
    }
}

void RakNetClient::handleRpc(uint8_t rpcId, const uint8_t *data, size_t bitLen, uint32_t nowMs) {
    rpcCounts_[rpcId]++;
    BitStream bs(data, (bitLen + 7) >> 3);

    switch (rpcId) {
    case RPC_INIT_GAME: {
        if (state_ < ConnState::Joined) {
            setState(ConnState::Joined, "Joined server");
        }
        initGameMs_ = nowMs ? nowMs : 1;
        // In 0.3.DL, if server sent no custom models, still signal FinishDownload cleanly
        if (useDL_ && !finishDownloadSent_ && lastModelReqMs_ == 0) {
            lastModelReqMs_ = nowMs;
        }
        return;
    }
    case RPC_TOGGLE_SPECTATING: {
        uint32_t toggle = 0;
        if (bs.read(toggle)) {
            bool wasSpec = spectating_;
            spectating_ = (toggle != 0);
            if (spectating_) {
                setState(ConnState::Joined, "Spectating (login screen)");
            } else if (wasSpec && state_ < ConnState::Spawned) {
                spawnRequested_ = true;
                if (spawnInfo_.valid) {
                    sendSpawn();
                    setState(ConnState::Spawned, "Spawned in world");
                    if (cb_.onLocalTeleport) {
                        cb_.onLocalTeleport(spawnInfo_.pos[0], spawnInfo_.pos[1], spawnInfo_.pos[2], spawnInfo_.angle, true);
                    }
                    if (cb_.onCameraBehind) cb_.onCameraBehind();
                } else {
                    requestClass(0);
                }
            }
        }
        return;
    }
    case RPC_MODEL_REQUEST: {
        CustomModelDef def;
        int32_t count = 0;
        uint8_t timeOn = 0, timeOff = 0;
        if (bs.read(def.poolId) && bs.read(count)) {
            customModelCount_ = count > 0 ? static_cast<uint32_t>(count) : 0;
            lastModelReqMs_ = nowMs;
            if (bs.read(def.type) && bs.read(def.virtualWorld) && bs.read(def.baseId) &&
                bs.read(def.newId) && bs.read(def.dffChecksum) && bs.read(def.txdChecksum) &&
                bs.read(def.dffSize) && bs.read(def.txdSize)) {
                bs.read(timeOn);
                bs.read(timeOff);
                if (cb_.onCustomModelDef) cb_.onCustomModelDef(def);
                if (def.txdChecksum != 0 && requestedTxds_.insert(def.txdChecksum).second) {
                    BitStream req;
                    req.write(def.txdChecksum);
                    sendRpc(RPC_REQUEST_TXD, req.data(), req.bitsUsed());
                }
                if (def.dffChecksum != 0 && requestedDffs_.insert(def.dffChecksum).second) {
                    BitStream req;
                    req.write(def.dffChecksum);
                    sendRpc(RPC_REQUEST_DFF, req.data(), req.bitsUsed());
                }
            }
            if (!finishDownloadSent_ && count > 0 && def.poolId + 1 >= static_cast<uint32_t>(count)) {
                finishDownloadSent_ = true;
                sendRpc(RPC_FINISH_DOWNLOAD, nullptr, 0);
            }
        }
        return;
    }
    case RPC_MODEL_URL: {
        uint8_t respType = 0, fileType = 0;
        uint32_t checksum = 0;
        std::string url;
        if (bs.read(respType) && bs.read(fileType) && bs.read(checksum) && bs.readDynStr8(url)) {
            if (cb_.onCustomModelUrl) cb_.onCustomModelUrl(fileType, checksum, url);
        }
        return;
    }
    case RPC_DOWNLOAD_COMPLETED:
        return;
    case RPC_SET_SPAWN_INFO: {
        uint8_t team = 0, unk = 0;
        uint32_t skin = 0, customSkin = 0;
        float x = 0, y = 0, z = 0, angle = 0;
        bool ok = bs.read(team) && bs.read(skin);
        if (ok && useDL_) ok = bs.read(customSkin);
        if (ok && bs.read(unk) && bs.read(x) && bs.read(y) && bs.read(z) && bs.read(angle)) {
            uint32_t resolvedSkin = (useDL_ && customSkin != 0) ? customSkin : skin;
            spawnInfo_.valid = true;
            spawnInfo_.team = team;
            spawnInfo_.skin = resolvedSkin;
            spawnInfo_.pos[0] = x;
            spawnInfo_.pos[1] = y;
            spawnInfo_.pos[2] = z;
            spawnInfo_.angle = angle;
            if (cb_.onLocalSkin) cb_.onLocalSkin(resolvedSkin);
        }
        return;
    }
    case RPC_REQUEST_CLASS: {
        uint8_t selectable = 0, team = 0, unk = 0;
        uint32_t skin = 0, customSkin = 0;
        float x = 0, y = 0, z = 0, angle = 0;
        bool ok = bs.read(selectable) && bs.read(team) && bs.read(skin);
        if (ok && useDL_) ok = bs.read(customSkin);
        if (ok && bs.read(unk) && bs.read(x) && bs.read(y) && bs.read(z) && bs.read(angle)) {
            if (!spawnInfo_.valid) {
                spawnInfo_.valid = true;
                spawnInfo_.team = team;
                spawnInfo_.skin = skin;
                spawnInfo_.pos[0] = x;
                spawnInfo_.pos[1] = y;
                spawnInfo_.pos[2] = z;
                spawnInfo_.angle = angle;
            }
            if (state_ < ConnState::Spawned) {
                requestSpawn();
            }
        }
        return;
    }
    case RPC_REQUEST_SPAWN: {
        uint32_t allow = 0;
        if (bs.read(allow) && allow != 0) {
            sendSpawn();
            setState(ConnState::Spawned, "Spawned in world");
            if (spawnInfo_.valid && cb_.onLocalTeleport) {
                cb_.onLocalTeleport(spawnInfo_.pos[0], spawnInfo_.pos[1], spawnInfo_.pos[2], spawnInfo_.angle, true);
            }
        }
        return;
    }
    case RPC_SET_PLAYER_POS:
    case RPC_SET_PLAYER_POS_FINDZ: {
        float x = 0, y = 0, z = 0;
        if (bs.read(x) && bs.read(y) && bs.read(z)) {
            if (cb_.onLocalTeleport) cb_.onLocalTeleport(x, y, z, 0.0f, false);
        }
        return;
    }
    case RPC_SET_PLAYER_FACING_ANGLE: {
        float angle = 0;
        if (bs.read(angle)) {
            spawnInfo_.angle = angle;
        }
        return;
    }
    case RPC_SET_PLAYER_SKIN: {
        uint32_t pid = 0, skin = 0;
        if (bs.read(pid) && bs.read(skin)) {
            if (pid == localPlayerId_) {
                if (cb_.onLocalSkin) cb_.onLocalSkin(skin);
            } else if (players_.count(static_cast<uint16_t>(pid))) {
                players_[static_cast<uint16_t>(pid)].skin = skin;
            }
        }
        return;
    }
    case RPC_SET_WEATHER: {
        uint8_t w = 0;
        if (bs.read(w) && cb_.onWeather) cb_.onWeather(w);
        return;
    }
    case RPC_SET_WORLD_TIME: {
        uint8_t h = 12;
        if (bs.read(h) && cb_.onTime) cb_.onTime(h, 0);
        return;
    }
    case RPC_SET_PLAYER_TIME: {
        uint8_t h = 12, m = 0;
        if (bs.read(h) && bs.read(m) && cb_.onTime) cb_.onTime(h, m);
        return;
    }
    case RPC_CLIENT_MESSAGE: {
        uint32_t rgba = 0xFFFFFFFF;
        std::string msg;
        if (bs.read(rgba) && bs.readDynStr32(msg)) {
            if (cb_.onChatMessage) cb_.onChatMessage(rgba, msg);
        }
        return;
    }
    case RPC_CHAT: {
        uint16_t pid = 0;
        std::string msg;
        if (bs.read(pid) && bs.readDynStr8(msg)) {
            auto it = players_.find(pid);
            std::string prefix = (it != players_.end() ? it->second.name : ("Player " + std::to_string(pid))) + ": ";
            if (cb_.onChatMessage) cb_.onChatMessage(0xFFFFFFFF, prefix + msg);
        }
        return;
    }
    case RPC_SERVER_JOIN: {
        uint16_t pid = 0;
        uint32_t col = 0xFFFFFFFF;
        uint8_t isNpc = 0;
        std::string name;
        if (bs.read(pid) && bs.read(col) && bs.read(isNpc) && bs.readDynStr8(name)) {
            auto &p = players_[pid];
            p.id = pid;
            p.color = col;
            p.name = name;
        }
        return;
    }
    case RPC_SERVER_QUIT: {
        uint16_t pid = 0;
        uint8_t reason = 0;
        if (bs.read(pid) && bs.read(reason)) {
            auto it = players_.find(pid);
            if (it != players_.end()) {
                if (it->second.streamedIn && cb_.onPlayerStreamOut) cb_.onPlayerStreamOut(pid);
                players_.erase(it);
            }
        }
        return;
    }
    case RPC_WORLD_PLAYER_ADD: {
        uint16_t pid = 0;
        uint8_t team = 0;
        uint32_t skin = 0, customSkin = 0;
        float x = 0, y = 0, z = 0, angle = 0;
        uint32_t col = 0xFFFFFFFF;
        bool ok = bs.read(pid) && bs.read(team) && bs.read(skin);
        if (ok && useDL_) ok = bs.read(customSkin);
        if (ok && bs.read(x) && bs.read(y) && bs.read(z) && bs.read(angle) && bs.read(col)) {
            auto &p = players_[pid];
            p.id = pid;
            p.skin = skin;
            p.pos[0] = x; p.pos[1] = y; p.pos[2] = z;
            p.angle = angle;
            p.color = col;
            p.streamedIn = true;
            if (cb_.onPlayerStreamIn) cb_.onPlayerStreamIn(p);
        }
        return;
    }
    case RPC_WORLD_PLAYER_REMOVE: {
        uint16_t pid = 0;
        if (bs.read(pid)) {
            auto it = players_.find(pid);
            if (it != players_.end()) {
                it->second.streamedIn = false;
            }
            if (cb_.onPlayerStreamOut) cb_.onPlayerStreamOut(pid);
        }
        return;
    }
    case RPC_WORLD_VEHICLE_ADD: {
        uint16_t vid = 0;
        uint32_t model = 0;
        float x = 0, y = 0, z = 0, angle = 0, health = 1000.0f;
        uint8_t c1 = 0, c2 = 0;
        if (bs.read(vid) && bs.read(model) &&
            bs.read(x) && bs.read(y) && bs.read(z) && bs.read(angle) &&
            bs.read(c1) && bs.read(c2) && bs.read(health)) {
            RemoteVehicle v;
            v.id = vid;
            v.modelId = model;
            v.pos[0] = x; v.pos[1] = y; v.pos[2] = z;
            v.angle = angle;
            v.color1 = c1; v.color2 = c2;
            v.health = health;
            vehicles_[vid] = v;
            if (cb_.onVehicleStreamIn) cb_.onVehicleStreamIn(v);
        }
        return;
    }
    case RPC_WORLD_VEHICLE_REMOVE: {
        uint16_t vid = 0;
        if (bs.read(vid)) {
            vehicles_.erase(vid);
            if (cb_.onVehicleStreamOut) cb_.onVehicleStreamOut(vid);
        }
        return;
    }
    case RPC_ENTER_VEHICLE: {
        uint16_t pid = 0, vid = 0;
        uint8_t passenger = 0;
        if (bs.read(pid) && bs.read(vid) && bs.read(passenger)) {
            auto &p = players_[pid];
            p.id = pid;
            p.vehicleId = vid;
            p.seatId = passenger;
            if (cb_.onRemoteEnterVehicle) cb_.onRemoteEnterVehicle(pid, vid, passenger);
        }
        return;
    }
    case RPC_EXIT_VEHICLE: {
        uint16_t pid = 0, vid = 0;
        if (bs.read(pid) && bs.read(vid)) {
            auto it = players_.find(pid);
            if (it != players_.end()) {
                it->second.vehicleId = 0;
                it->second.seatId = 0;
            }
            if (cb_.onRemoteExitVehicle) cb_.onRemoteExitVehicle(pid, vid);
        }
        return;
    }
    case RPC_PUT_PLAYER_IN_VEHICLE: {
        uint16_t vid = 0;
        uint8_t seat = 0;
        if (bs.read(vid) && bs.read(seat)) {
            if (cb_.onPutLocalInVehicle) cb_.onPutLocalInVehicle(vid, seat);
        }
        return;
    }
    case RPC_SET_VEHICLE_POS: {
        uint16_t vid = 0;
        float x = 0, y = 0, z = 0;
        if (bs.read(vid) && bs.read(x) && bs.read(y) && bs.read(z)) {
            auto it = vehicles_.find(vid);
            if (it != vehicles_.end()) {
                it->second.pos[0] = x; it->second.pos[1] = y; it->second.pos[2] = z;
                if (cb_.onVehicleStreamIn) cb_.onVehicleStreamIn(it->second);
            }
        }
        return;
    }
    case RPC_SHOW_DIALOG: {
        DialogInfo dlg;
        if (bs.read(dlg.id) && bs.read(dlg.style) &&
            bs.readDynStr8(dlg.title) && bs.readDynStr8(dlg.button1) &&
            bs.readDynStr8(dlg.button2) && bs.readCompressedStr(dlg.body)) {
            if (cb_.onShowDialog) cb_.onShowDialog(dlg);
        }
        return;
    }
    case RPC_SET_CAMERA_POS: {
        float x = 0, y = 0, z = 0;
        if (bs.read(x) && bs.read(y) && bs.read(z) && cb_.onCameraPos) cb_.onCameraPos(x, y, z);
        return;
    }
    case RPC_SET_CAMERA_LOOK_AT: {
        float x = 0, y = 0, z = 0;
        if (bs.read(x) && bs.read(y) && bs.read(z) && cb_.onCameraLookAt) cb_.onCameraLookAt(x, y, z);
        return;
    }
    case RPC_SET_CAMERA_BEHIND: {
        if (cb_.onCameraBehind) cb_.onCameraBehind();
        return;
    }
    case RPC_INTERPOLATE_CAMERA: {
        bool isPos = false;
        float fx = 0, fy = 0, fz = 0, tx = 0, ty = 0, tz = 0;
        uint32_t timeMs = 0;
        uint8_t cut = 2;
        if (bs.readBit(isPos) && bs.read(fx) && bs.read(fy) && bs.read(fz) &&
            bs.read(tx) && bs.read(ty) && bs.read(tz) && bs.read(timeMs) && bs.read(cut)) {
            if (cb_.onInterpolateCamera) cb_.onInterpolateCamera(isPos, fx, fy, fz, tx, ty, tz, timeMs, cut);
        }
        return;
    }
    case RPC_SET_INTERIOR: {
        uint8_t interior = 0;
        if (bs.read(interior) && cb_.onSetInterior) cb_.onSetInterior(interior);
        return;
    }
    case RPC_REMOVE_BUILDING: {
        RemovedBuilding rb;
        if (bs.read(rb.modelId) && bs.read(rb.pos[0]) && bs.read(rb.pos[1]) && bs.read(rb.pos[2]) && bs.read(rb.radius)) {
            if (cb_.onRemoveBuilding) cb_.onRemoveBuilding(rb);
        }
        return;
    }
    case RPC_CREATE_OBJECT: {
        WorldObject obj;
        uint8_t noCamCol = 0;
        if (bs.read(obj.id) && bs.read(obj.modelId) &&
            bs.read(obj.pos[0]) && bs.read(obj.pos[1]) && bs.read(obj.pos[2]) &&
            bs.read(obj.rot[0]) && bs.read(obj.rot[1]) && bs.read(obj.rot[2]) &&
            bs.read(obj.drawDistance)) {
            if (bs.read(noCamCol) && bs.read(obj.attachVehicleId) && bs.read(obj.attachObjectId)) {
                if (obj.attachVehicleId != 0xFFFF || obj.attachObjectId != 0xFFFF) {
                    uint8_t syncRot = 0;
                    if (bs.read(obj.attachOffset[0]) && bs.read(obj.attachOffset[1]) && bs.read(obj.attachOffset[2]) &&
                        bs.read(obj.attachRot[0]) && bs.read(obj.attachRot[1]) && bs.read(obj.attachRot[2]) &&
                        bs.read(syncRot)) {
                        obj.attachSyncRot = (syncRot != 0);
                    }
                }
            }
            if (cb_.onObjectCreate) cb_.onObjectCreate(obj);
            uint8_t matCount = 0;
            if (bs.read(matCount)) {
                for (uint8_t i = 0; i < matCount && i < 16; ++i) {
                    ObjectMaterial m;
                    m.objectId = obj.id;
                    if (!bs.read(m.type) || !bs.read(m.slot)) break;
                    if (m.type == 1) {
                        if (bs.read(m.modelId) && bs.readDynStr8(m.txdName) &&
                            bs.readDynStr8(m.texName) && bs.read(m.colorAbgr)) {
                            if (cb_.onSetObjectMaterial) cb_.onSetObjectMaterial(m);
                        } else break;
                    } else if (m.type == 2) {
                        uint8_t matSz = 0, fontSz = 0, bold = 0, align = 0;
                        uint32_t fontCol = 0, bgCol = 0;
                        std::string fontName;
                        if (bs.read(matSz) && bs.readDynStr8(fontName) && bs.read(fontSz) &&
                            bs.read(bold) && bs.read(fontCol) && bs.read(bgCol) &&
                            bs.read(align) && bs.readCompressedStr(m.text)) {
                            m.colorAbgr = fontCol;
                            if (cb_.onSetObjectMaterial) cb_.onSetObjectMaterial(m);
                        } else break;
                    } else {
                        break;
                    }
                }
            }
        }
        return;
    }
    case RPC_SET_OBJECT_POS: {
        uint16_t id = 0;
        float x = 0, y = 0, z = 0;
        if (bs.read(id) && bs.read(x) && bs.read(y) && bs.read(z)) {
            if (cb_.onObjectSetPos) cb_.onObjectSetPos(id, x, y, z);
        }
        return;
    }
    case RPC_SET_OBJECT_ROT: {
        uint16_t id = 0;
        float rx = 0, ry = 0, rz = 0;
        if (bs.read(id) && bs.read(rx) && bs.read(ry) && bs.read(rz)) {
            if (cb_.onObjectSetRot) cb_.onObjectSetRot(id, rx, ry, rz);
        }
        return;
    }
    case RPC_DESTROY_OBJECT: {
        uint16_t id = 0;
        if (bs.read(id) && cb_.onObjectDestroy) cb_.onObjectDestroy(id);
        return;
    }
    case RPC_SHOW_TEXT_LABEL: {
        TextLabel3D lbl;
        uint8_t los = 0;
        if (bs.read(lbl.id) && bs.read(lbl.color) &&
            bs.read(lbl.pos[0]) && bs.read(lbl.pos[1]) && bs.read(lbl.pos[2]) &&
            bs.read(lbl.drawDistance) && bs.read(los) &&
            bs.read(lbl.attachPlayerId) && bs.read(lbl.attachVehicleId) &&
            bs.readCompressedStr(lbl.text)) {
            lbl.testLOS = (los != 0);
            if (cb_.onTextLabelShow) cb_.onTextLabelShow(lbl);
        }
        return;
    }
    case RPC_HIDE_TEXT_LABEL: {
        uint16_t id = 0;
        if (bs.read(id) && cb_.onTextLabelHide) cb_.onTextLabelHide(id);
        return;
    }
    case RPC_CREATE_PICKUP: {
        WorldPickup pk;
        if (bs.read(pk.id) && bs.read(pk.modelId) && bs.read(pk.type) &&
            bs.read(pk.pos[0]) && bs.read(pk.pos[1]) && bs.read(pk.pos[2])) {
            if (cb_.onPickupCreate) cb_.onPickupCreate(pk);
        }
        return;
    }
    case RPC_DESTROY_PICKUP: {
        int32_t id = 0;
        if (bs.read(id) && cb_.onPickupDestroy) cb_.onPickupDestroy(id);
        return;
    }
    case RPC_SET_CHECKPOINT: {
        float x = 0, y = 0, z = 0, sz = 3.0f;
        if (bs.read(x) && bs.read(y) && bs.read(z) && bs.read(sz) && cb_.onSetCheckpoint) {
            cb_.onSetCheckpoint(x, y, z, sz);
        }
        return;
    }
    case RPC_DISABLE_CHECKPOINT:
        if (cb_.onDisableCheckpoint) cb_.onDisableCheckpoint();
        return;
    case RPC_SET_RACE_CHECKPOINT: {
        uint8_t type = 0;
        float x = 0, y = 0, z = 0, nx = 0, ny = 0, nz = 0, sz = 3.0f;
        if (bs.read(type) && bs.read(x) && bs.read(y) && bs.read(z) &&
            bs.read(nx) && bs.read(ny) && bs.read(nz) && bs.read(sz) && cb_.onSetRaceCheckpoint) {
            cb_.onSetRaceCheckpoint(type, x, y, z, nx, ny, nz, sz);
        }
        return;
    }
    case RPC_DISABLE_RACE_CHECKPOINT:
        if (cb_.onDisableRaceCheckpoint) cb_.onDisableRaceCheckpoint();
        return;
    case RPC_TOGGLE_CONTROLLABLE: {
        uint8_t en = 1;
        if (bs.read(en) && cb_.onToggleControllable) cb_.onToggleControllable(en != 0);
        return;
    }
    case RPC_SET_PLAYER_HEALTH: {
        float hp = 100.0f;
        if (bs.read(hp) && cb_.onSetPlayerHealth) cb_.onSetPlayerHealth(hp);
        return;
    }
    case RPC_SET_PLAYER_ARMOUR: {
        float ar = 0.0f;
        if (bs.read(ar) && cb_.onSetPlayerArmour) cb_.onSetPlayerArmour(ar);
        return;
    }
    case RPC_SET_VEHICLE_HEALTH: {
        uint16_t vid = 0;
        float hp = 1000.0f;
        if (bs.read(vid) && bs.read(hp)) {
            auto it = vehicles_.find(vid);
            if (it != vehicles_.end()) it->second.health = hp;
            if (cb_.onSetVehicleHealth) cb_.onSetVehicleHealth(vid, hp);
        }
        return;
    }
    case RPC_REMOVE_FROM_VEHICLE:
        if (cb_.onRemoveFromVehicle) cb_.onRemoveFromVehicle();
        return;
    case RPC_SET_VEHICLE_PARAMS: {
        VehicleParams p;
        if (bs.read(p.vehicleId) && bs.read(p.engine) && bs.read(p.lights) && bs.read(p.alarm) &&
            bs.read(p.doors) && bs.read(p.bonnet) && bs.read(p.boot) && bs.read(p.objective)) {
            bs.read(p.siren);
            bs.read(p.doorDriver); bs.read(p.doorPassenger); bs.read(p.doorBackLeft); bs.read(p.doorBackRight);
            bs.read(p.windowDriver); bs.read(p.windowPassenger); bs.read(p.windowBackLeft); bs.read(p.windowBackRight);
            if (cb_.onSetVehicleParams) cb_.onSetVehicleParams(p);
        }
        return;
    }
    case RPC_GAME_TEXT: {
        uint32_t style = 0, timeMs = 3000;
        std::string txt;
        if (bs.read(style) && bs.read(timeMs) && bs.readDynStr32(txt) && cb_.onGameText) {
            cb_.onGameText(style, timeMs, txt);
        }
        return;
    }
    case RPC_APPLY_ANIMATION: {
        AnimRequest a;
        if (bs.read(a.entityId) && bs.readDynStr8(a.lib) && bs.readDynStr8(a.name) &&
            bs.read(a.delta) && bs.readBit(a.loop) && bs.readBit(a.lockX) &&
            bs.readBit(a.lockY) && bs.readBit(a.freeze) && bs.read(a.timeMs)) {
            if (cb_.onApplyAnimation) cb_.onApplyAnimation(a);
        }
        return;
    }
    case RPC_CLEAR_ANIMATIONS: {
        uint16_t pid = 0;
        if (bs.read(pid) && cb_.onClearAnimations) cb_.onClearAnimations(pid);
        return;
    }
    case RPC_SET_SPECIAL_ACTION: {
        uint8_t act = 0;
        if (bs.read(act) && cb_.onSetSpecialAction) cb_.onSetSpecialAction(act);
        return;
    }
    case RPC_MOVE_OBJECT: {
        ObjectMoveData mv;
        if (bs.read(mv.objectId) &&
            bs.read(mv.curPos[0]) && bs.read(mv.curPos[1]) && bs.read(mv.curPos[2]) &&
            bs.read(mv.targetPos[0]) && bs.read(mv.targetPos[1]) && bs.read(mv.targetPos[2]) &&
            bs.read(mv.speed)) {
            bs.read(mv.targetRot[0]); bs.read(mv.targetRot[1]); bs.read(mv.targetRot[2]);
            if (cb_.onMoveObject) cb_.onMoveObject(mv);
        }
        return;
    }
    case RPC_STOP_OBJECT: {
        uint16_t id = 0;
        if (bs.read(id) && cb_.onStopObject) cb_.onStopObject(id);
        return;
    }
    case RPC_SET_OBJECT_MATERIAL: {
        ObjectMaterial m;
        if (bs.read(m.objectId) && bs.read(m.type) && bs.read(m.slot)) {
            if (m.type == 1) {
                if (bs.read(m.modelId) && bs.readDynStr8(m.txdName) && bs.readDynStr8(m.texName) && bs.read(m.colorAbgr)) {
                    if (cb_.onSetObjectMaterial) cb_.onSetObjectMaterial(m);
                }
            } else if (m.type == 2) {
                uint8_t matSz = 0, fontSz = 0, bold = 0, align = 0;
                uint32_t fontCol = 0, bgCol = 0;
                std::string fontName;
                if (bs.read(matSz) && bs.readDynStr8(fontName) && bs.read(fontSz) && bs.read(bold) &&
                    bs.read(fontCol) && bs.read(bgCol) && bs.read(align) && bs.readCompressedStr(m.text)) {
                    m.colorAbgr = fontCol;
                    if (cb_.onSetObjectMaterial) cb_.onSetObjectMaterial(m);
                }
            }
        }
        return;
    }
    case RPC_ATTACH_OBJECT_TO_PLAYER: {
        uint16_t oid = 0, pid = 0;
        float ox = 0, oy = 0, oz = 0, rx = 0, ry = 0, rz = 0;
        if (bs.read(oid) && bs.read(pid) &&
            bs.read(ox) && bs.read(oy) && bs.read(oz) &&
            bs.read(rx) && bs.read(ry) && bs.read(rz) && cb_.onAttachObjectToPlayer) {
            cb_.onAttachObjectToPlayer(oid, pid, ox, oy, oz, rx, ry, rz);
        }
        return;
    }
    case RPC_SHOW_ACTOR: {
        WorldActor a;
        uint32_t customSkin = 0;
        uint8_t inv = 1;
        bool ok = bs.read(a.id) && bs.read(a.skin);
        if (ok && useDL_) ok = bs.read(customSkin);
        if (ok && bs.read(a.pos[0]) && bs.read(a.pos[1]) && bs.read(a.pos[2]) &&
            bs.read(a.angle) && bs.read(a.health)) {
            bs.read(inv);
            a.invulnerable = (inv != 0);
            if (useDL_ && customSkin != 0) a.skin = customSkin;
            if (cb_.onActorShow) cb_.onActorShow(a);
        }
        return;
    }
    case RPC_HIDE_ACTOR: {
        uint16_t id = 0;
        if (bs.read(id) && cb_.onActorHide) cb_.onActorHide(id);
        return;
    }
    case RPC_APPLY_ACTOR_ANIM: {
        AnimRequest a;
        if (bs.read(a.entityId) && bs.readDynStr8(a.lib) && bs.readDynStr8(a.name) &&
            bs.read(a.delta) && bs.readBit(a.loop) && bs.readBit(a.lockX) &&
            bs.readBit(a.lockY) && bs.readBit(a.freeze) && bs.read(a.timeMs)) {
            if (cb_.onActorApplyAnim) cb_.onActorApplyAnim(a);
        }
        return;
    }
    case RPC_CLEAR_ACTOR_ANIM: {
        uint16_t id = 0;
        if (bs.read(id) && cb_.onActorClearAnim) cb_.onActorClearAnim(id);
        return;
    }
    case RPC_SET_ATTACHED_OBJECT: {
        AttachedObjectInfo ao;
        if (bs.read(ao.playerId) && bs.read(ao.index) && bs.readBit(ao.create)) {
            if (ao.create) {
                if (!bs.read(ao.modelId) || !bs.read(ao.bone) ||
                    !bs.read(ao.offset[0]) || !bs.read(ao.offset[1]) || !bs.read(ao.offset[2]) ||
                    !bs.read(ao.rot[0]) || !bs.read(ao.rot[1]) || !bs.read(ao.rot[2]) ||
                    !bs.read(ao.scale[0]) || !bs.read(ao.scale[1]) || !bs.read(ao.scale[2])) {
                    return;
                }
                bs.read(ao.color1);
                bs.read(ao.color2);
            }
            if (cb_.onAttachedObject) cb_.onAttachedObject(ao);
        }
        return;
    }
    case RPC_CLIENT_CHECK: {
        uint8_t type = 0;
        uint32_t addr = 0;
        uint16_t offset = 0, count = 0;
        if (bs.read(type) && bs.read(addr) && bs.read(offset) && bs.read(count)) {
            if (cb_.onClientCheck) {
                cb_.onClientCheck(type, addr, offset, count);
            } else {
                // Default Nex-AC compatible clean response (type 0x48/0x05/0x46 -> 0 clean flags)
                sendClientCheckResponse(type, addr, 0);
            }
        }
        return;
    }
    case RPC_GIVE_WEAPON: {
        uint32_t wep = 0, ammo = 0;
        if (bs.read(wep) && bs.read(ammo) && cb_.onGiveWeapon) cb_.onGiveWeapon(wep, ammo);
        return;
    }
    case RPC_RESET_WEAPONS:
        if (cb_.onResetWeapons) cb_.onResetWeapons();
        return;
    case RPC_SET_ARMED_WEAPON: {
        uint32_t wep = 0;
        if (bs.read(wep) && cb_.onSetArmedWeapon) cb_.onSetArmedWeapon(wep);
        return;
    }
    case RPC_PLAY_AUDIO_STREAM: {
        std::string url;
        float x = 0, y = 0, z = 0, dist = 50.0f;
        uint8_t usePos = 0;
        if (bs.readDynStr8(url)) {
            bs.read(x); bs.read(y); bs.read(z); bs.read(dist); bs.read(usePos);
            if (cb_.onPlayAudioStream) cb_.onPlayAudioStream(url, x, y, z, dist, usePos != 0);
        }
        return;
    }
    case RPC_STOP_AUDIO_STREAM:
        if (cb_.onStopAudioStream) cb_.onStopAudioStream();
        return;
    case RPC_VEHICLE_DAMAGE_STATUS: {
        VehicleDamage dmg;
        if (bs.read(dmg.vehicleId) && bs.read(dmg.panels) && bs.read(dmg.doors) &&
            bs.read(dmg.lights) && bs.read(dmg.tyres) && cb_.onVehicleDamageStatus) {
            cb_.onVehicleDamageStatus(dmg);
        }
        return;
    }
    case RPC_SHOW_GANG_ZONE: {
        GangZoneInfo gz;
        if (bs.read(gz.id) && bs.read(gz.minX) && bs.read(gz.minY) &&
            bs.read(gz.maxX) && bs.read(gz.maxY) && bs.read(gz.colorAbgr) && cb_.onGangZoneShow) {
            cb_.onGangZoneShow(gz);
        }
        return;
    }
    case RPC_HIDE_GANG_ZONE: {
        int16_t id = 0;
        if (bs.read(id) && cb_.onGangZoneHide) cb_.onGangZoneHide(id);
        return;
    }
    case RPC_FLASH_GANG_ZONE: {
        int16_t id = 0;
        uint32_t col = 0;
        if (bs.read(id) && bs.read(col) && cb_.onGangZoneFlash) cb_.onGangZoneFlash(id, col);
        return;
    }
    case RPC_STOP_FLASH_GANG_ZONE: {
        int16_t id = 0;
        if (bs.read(id) && cb_.onGangZoneStopFlash) cb_.onGangZoneStopFlash(id);
        return;
    }
    case RPC_SET_MAP_ICON: {
        MapIconInfo ic;
        if (bs.read(ic.id) && bs.read(ic.pos[0]) && bs.read(ic.pos[1]) && bs.read(ic.pos[2]) &&
            bs.read(ic.type) && bs.read(ic.colorRgba)) {
            bs.read(ic.style);
            if (cb_.onMapIconSet) cb_.onMapIconSet(ic);
        }
        return;
    }
    case RPC_REMOVE_MAP_ICON: {
        uint8_t id = 0;
        if (bs.read(id) && cb_.onMapIconRemove) cb_.onMapIconRemove(id);
        return;
    }
    case RPC_SHOW_TEXTDRAW: {
        TextDrawInfo td;
        if (bs.read(td.id) && bs.read(td.flags) &&
            bs.read(td.letterX) && bs.read(td.letterY) && bs.read(td.letterColorAbgr) &&
            bs.read(td.textSizeX) && bs.read(td.textSizeY) && bs.read(td.boxColorAbgr) &&
            bs.read(td.shadow) && bs.read(td.outline) && bs.read(td.bgColorAbgr) &&
            bs.read(td.style) && bs.read(td.selectable) &&
            bs.read(td.posX) && bs.read(td.posY) && bs.read(td.model) &&
            bs.read(td.rot[0]) && bs.read(td.rot[1]) && bs.read(td.rot[2]) &&
            bs.read(td.zoom) && bs.read(td.color1) && bs.read(td.color2) &&
            bs.readDynStr16(td.text) && cb_.onTextDrawShow) {
            cb_.onTextDrawShow(td);
        }
        return;
    }
    case RPC_HIDE_TEXTDRAW: {
        uint16_t id = 0;
        if (bs.read(id) && cb_.onTextDrawHide) cb_.onTextDrawHide(id);
        return;
    }
    case RPC_TEXTDRAW_SET_STRING: {
        uint16_t id = 0;
        std::string txt;
        if (bs.read(id) && bs.readDynStr16(txt) && cb_.onTextDrawSetString) {
            cb_.onTextDrawSetString(id, txt);
        }
        return;
    }
    default:
        if (cb_.onUnhandledRpc) cb_.onUnhandledRpc(rpcId);
        return;
    }
}

void RakNetClient::handleFootSync(const uint8_t *data, size_t bitLen, uint32_t nowMs) {
    BitStream bs(data, (bitLen + 7) >> 3);
    bs.ignoreBytes(1);  // ID_PLAYER_SYNC
    uint16_t pid = 0;
    if (!bs.read(pid)) return;

    bool hasLR = false, hasUD = false;
    uint16_t lr = 0, ud = 0, keys = 0;
    if (!bs.readBit(hasLR)) return;
    if (hasLR && !bs.read(lr)) return;
    if (!bs.readBit(hasUD)) return;
    if (hasUD && !bs.read(ud)) return;
    if (!bs.read(keys)) return;

    float px = 0, py = 0, pz = 0;
    if (!bs.read(px) || !bs.read(py) || !bs.read(pz)) return;

    float qw = 1, qx = 0, qy = 0, qz = 0;
    if (!bs.readNormQuat(qw, qx, qy, qz)) return;

    uint8_t haByte = 0, weap = 0, spec = 0;
    if (!bs.read(haByte) || !bs.read(weap) || !bs.read(spec)) return;

    float vx = 0, vy = 0, vz = 0;
    if (!bs.readCompressedVec3(vx, vy, vz)) return;

    // Optional surfing + animation tail (open.mp PlayerFootSync::write)
    bool hasSurf = false;
    if (bs.readBit(hasSurf) && hasSurf) {
        uint16_t surfId = 0;
        float sx = 0, sy = 0, sz = 0;
        bs.read(surfId); bs.read(sx); bs.read(sy); bs.read(sz);
    }
    uint16_t animId = 0, animFlags = 0;
    bool hasAnim = false;
    if (bs.readBit(hasAnim) && hasAnim) {
        bs.read(animId);
        bs.read(animFlags);
    }

    auto &p = players_[pid];
    p.id = pid;
    p.vehicleId = 0;
    p.seatId = 0;
    p.pos[0] = px; p.pos[1] = py; p.pos[2] = pz;
    p.vel[0] = vx; p.vel[1] = vy; p.vel[2] = vz;
    p.specialAction = spec;
    p.animId = animId;
    p.animFlags = animFlags;
    p.keys = keys;
    // Extract Z heading from GTA quaternion (w, x, y, z)
    float siny = 2.0f * (qw * qz + qx * qy);
    float cosy = 1.0f - 2.0f * (qy * qy + qz * qz);
    p.angle = std::atan2(siny, cosy) * (180.0f / 3.14159265f);
    uint8_t hpNib = (haByte >> 4) & 0x0F;
    uint8_t arNib = haByte & 0x0F;
    p.health = hpNib == 0xF ? 100 : static_cast<uint8_t>(hpNib * 7);
    p.armour = arNib == 0xF ? 100 : static_cast<uint8_t>(arNib * 7);
    p.weapon = weap & 0x3F;
    p.lastSyncMs = nowMs;

    if (cb_.onPlayerSync) cb_.onPlayerSync(p);
}

void RakNetClient::handleVehicleSync(const uint8_t *data, size_t bitLen, uint32_t nowMs) {
    BitStream bs(data, (bitLen + 7) >> 3);
    bs.ignoreBytes(1);  // ID_VEHICLE_SYNC
    uint16_t pid = 0, vid = 0, lr = 0, ud = 0, keys = 0;
    if (!bs.read(pid) || !bs.read(vid) || !bs.read(lr) || !bs.read(ud) || !bs.read(keys)) return;

    float qw = 1, qx = 0, qy = 0, qz = 0;
    if (!bs.readNormQuat(qw, qx, qy, qz)) return;

    float px = 0, py = 0, pz = 0;
    if (!bs.read(px) || !bs.read(py) || !bs.read(pz)) return;

    float vx = 0, vy = 0, vz = 0;
    if (!bs.readCompressedVec3(vx, vy, vz)) return;

    uint16_t vhp = 1000;
    uint8_t haByte = 0, weap = 0;
    bool siren = false, gear = false;
    if (!bs.read(vhp) || !bs.read(haByte) || !bs.read(weap) || !bs.readBit(siren) || !bs.readBit(gear)) return;

    float siny = 2.0f * (qw * qz + qx * qy);
    float cosy = 1.0f - 2.0f * (qy * qy + qz * qz);
    float angleDeg = std::atan2(siny, cosy) * (180.0f / 3.14159265f);

    auto &p = players_[pid];
    p.id = pid;
    p.vehicleId = vid;
    p.seatId = 0;
    p.pos[0] = px; p.pos[1] = py; p.pos[2] = pz;
    p.vel[0] = vx; p.vel[1] = vy; p.vel[2] = vz;
    p.angle = angleDeg;
    uint8_t hpNib = (haByte >> 4) & 0x0F;
    uint8_t arNib = haByte & 0x0F;
    p.health = hpNib == 0xF ? 100 : static_cast<uint8_t>(hpNib * 7);
    p.armour = arNib == 0xF ? 100 : static_cast<uint8_t>(arNib * 7);
    p.weapon = weap & 0x3F;
    p.lastSyncMs = nowMs;

    auto &v = vehicles_[vid];
    v.id = vid;
    v.pos[0] = px; v.pos[1] = py; v.pos[2] = pz;
    v.quat[0] = qw; v.quat[1] = qx; v.quat[2] = qy; v.quat[3] = qz;
    v.hasQuat = true;
    v.angle = angleDeg;
    v.vel[0] = vx; v.vel[1] = vy; v.vel[2] = vz;
    v.health = static_cast<float>(vhp);
    v.driverId = pid;
    v.siren = siren ? 1 : 0;

    if (cb_.onVehicleSync) cb_.onVehicleSync(p, v);
}

void RakNetClient::handlePassengerSync(const uint8_t *data, size_t bitLen, uint32_t nowMs) {
    BitStream bs(data, (bitLen + 7) >> 3);
    bs.ignoreBytes(1);  // ID_PASSENGER_SYNC
    PassengerData ps;
    uint16_t packed = 0;
    if (!bs.read(ps.playerId) || !bs.read(ps.vehicleId) || !bs.read(packed) ||
        !bs.read(ps.health) || !bs.read(ps.armour) ||
        !bs.read(ps.lrKey) || !bs.read(ps.udKey) || !bs.read(ps.keys) ||
        !bs.read(ps.pos[0]) || !bs.read(ps.pos[1]) || !bs.read(ps.pos[2])) {
        return;
    }
    ps.seatId = static_cast<uint8_t>(packed & 0x3F);
    ps.driveBy = ((packed >> 6) & 1) != 0;
    ps.cuffed = ((packed >> 7) & 1) != 0;
    ps.weaponId = static_cast<uint8_t>((packed >> 8) & 0x3F);
    ps.additionalKey = static_cast<uint8_t>((packed >> 14) & 0x03);

    auto &p = players_[ps.playerId];
    p.id = ps.playerId;
    p.vehicleId = ps.vehicleId;
    p.seatId = ps.seatId;
    p.pos[0] = ps.pos[0]; p.pos[1] = ps.pos[1]; p.pos[2] = ps.pos[2];
    p.health = ps.health;
    p.armour = ps.armour;
    p.weapon = ps.weaponId;
    p.lastSyncMs = nowMs;

    if (cb_.onPassengerSync) cb_.onPassengerSync(ps);
}

void RakNetClient::handleAimSync(const uint8_t *data, size_t bitLen, uint32_t) {
    BitStream bs(data, (bitLen + 7) >> 3);
    bs.ignoreBytes(1);  // ID_AIM_SYNC
    AimData aim;
    if (!bs.read(aim.playerId) || !bs.read(aim.camMode) ||
        !bs.read(aim.front[0]) || !bs.read(aim.front[1]) || !bs.read(aim.front[2]) ||
        !bs.read(aim.camPos[0]) || !bs.read(aim.camPos[1]) || !bs.read(aim.camPos[2]) ||
        !bs.read(aim.aimZ) || !bs.read(aim.zoomWepState) || !bs.read(aim.aspectRatio)) {
        return;
    }
    if (cb_.onAimSync) cb_.onAimSync(aim);
}

void RakNetClient::handleBulletSync(const uint8_t *data, size_t bitLen, uint32_t) {
    BitStream bs(data, (bitLen + 7) >> 3);
    bs.ignoreBytes(1);  // ID_BULLET_SYNC
    BulletData b;
    if (!bs.read(b.shooterId) || !bs.read(b.hitType) || !bs.read(b.hitId) ||
        !bs.read(b.origin[0]) || !bs.read(b.origin[1]) || !bs.read(b.origin[2]) ||
        !bs.read(b.hitPos[0]) || !bs.read(b.hitPos[1]) || !bs.read(b.hitPos[2]) ||
        !bs.read(b.offset[0]) || !bs.read(b.offset[1]) || !bs.read(b.offset[2]) ||
        !bs.read(b.weaponId)) {
        return;
    }
    if (cb_.onBulletSync) cb_.onBulletSync(b);
}

void RakNetClient::sendPassengerSync(const PassengerData &s) {
    if (state_ < ConnState::Spawned || s.vehicleId == 0) return;
    uint16_t packed = static_cast<uint16_t>(
        (s.seatId & 0x3F) |
        ((s.driveBy ? 1u : 0u) << 6) |
        ((s.cuffed ? 1u : 0u) << 7) |
        ((s.weaponId & 0x3F) << 8) |
        ((s.additionalKey & 0x03) << 14));
    BitStream bs;
    bs.write(ID_PASSENGER_SYNC);
    bs.write(s.vehicleId);
    bs.write(packed);
    bs.write(s.health);
    bs.write(s.armour);
    bs.write(s.lrKey);
    bs.write(s.udKey);
    bs.write(s.keys);
    bs.write(s.pos[0]); bs.write(s.pos[1]); bs.write(s.pos[2]);
    sendPacket(bs.data(), bs.bitsUsed(), REL_UNRELIABLE, 0);
}

void RakNetClient::sendAimSync(const AimData &a) {
    if (state_ < ConnState::Spawned) return;
    BitStream bs;
    bs.write(ID_AIM_SYNC);
    bs.write(a.camMode);
    bs.write(a.front[0]); bs.write(a.front[1]); bs.write(a.front[2]);
    bs.write(a.camPos[0]); bs.write(a.camPos[1]); bs.write(a.camPos[2]);
    bs.write(a.aimZ);
    bs.write(a.zoomWepState);
    bs.write(a.aspectRatio);
    sendPacket(bs.data(), bs.bitsUsed(), REL_UNRELIABLE, 0);
}

void RakNetClient::sendBulletSync(const BulletData &b) {
    if (state_ < ConnState::Spawned) return;
    BitStream bs;
    bs.write(ID_BULLET_SYNC);
    bs.write(b.hitType);
    bs.write(b.hitId);
    bs.write(b.origin[0]); bs.write(b.origin[1]); bs.write(b.origin[2]);
    bs.write(b.hitPos[0]); bs.write(b.hitPos[1]); bs.write(b.hitPos[2]);
    bs.write(b.offset[0]); bs.write(b.offset[1]); bs.write(b.offset[2]);
    bs.write(b.weaponId);
    sendPacket(bs.data(), bs.bitsUsed(), REL_RELIABLE, 0);
}

void RakNetClient::sendGiveTakeDamage(bool taking, uint16_t playerId, float damage, uint32_t weaponId, uint32_t bodyPart) {
    if (state_ < ConnState::Spawned) return;
    BitStream bs;
    bs.writeBit(taking);
    bs.write(playerId);
    bs.write(damage);
    bs.write(weaponId);
    bs.write(bodyPart);
    sendRpc(RPC_GIVE_TAKE_DAMAGE, bs.data(), bs.bitsUsed());
}

void RakNetClient::sendClientCheckResponse(uint8_t type, uint32_t addr, uint8_t result) {
    if (state_ < ConnState::Connected) return;
    BitStream bs;
    bs.write(type);
    bs.write(addr);
    bs.write(result);
    sendRpc(RPC_CLIENT_CHECK, bs.data(), bs.bitsUsed());
}

void RakNetClient::sendVehicleDamageStatus(const VehicleDamage &dmg) {
    if (state_ < ConnState::Spawned || dmg.vehicleId == 0) return;
    BitStream bs;
    bs.write(dmg.vehicleId);
    bs.write(dmg.panels);
    bs.write(dmg.doors);
    bs.write(dmg.lights);
    bs.write(dmg.tyres);
    sendRpc(RPC_VEHICLE_DAMAGE_STATUS, bs.data(), bs.bitsUsed());
}

void RakNetClient::sendInCarSync(const InCarData &s) {
    if (state_ < ConnState::Spawned || s.vehicleId == 0) return;
    BitStream bs;
    bs.write(ID_VEHICLE_SYNC);
    bs.write(s.vehicleId);
    bs.write(s.lrKey);
    bs.write(s.udKey);
    bs.write(s.keys);
    bs.write(s.quat[0]); bs.write(s.quat[1]); bs.write(s.quat[2]); bs.write(s.quat[3]);
    bs.write(s.pos[0]); bs.write(s.pos[1]); bs.write(s.pos[2]);
    bs.write(s.vel[0]); bs.write(s.vel[1]); bs.write(s.vel[2]);
    bs.write(s.vehicleHealth);
    bs.write(s.playerHealth);
    bs.write(s.playerArmour);
    bs.write(s.weapon);
    bs.write(s.siren);
    bs.write(s.landingGear);
    bs.write(s.trailerId);
    bs.write(s.hydraThrust);
    sendPacket(bs.data(), bs.bitsUsed(), REL_UNRELIABLE, 0);
}

void RakNetClient::sendEnterVehicle(uint16_t vehicleId, uint8_t passenger) {
    if (state_ < ConnState::Spawned || vehicleId == 0) return;
    BitStream bs;
    bs.write(vehicleId);
    bs.write(passenger);
    sendRpc(RPC_ENTER_VEHICLE, bs.data(), bs.bitsUsed());
}

void RakNetClient::sendExitVehicle(uint16_t vehicleId) {
    if (state_ < ConnState::Spawned || vehicleId == 0) return;
    BitStream bs;
    bs.write(vehicleId);
    sendRpc(RPC_EXIT_VEHICLE, bs.data(), bs.bitsUsed());
}

void RakNetClient::sendDialogResponse(int16_t dialogId, uint8_t response, int16_t listItem, const std::string &inputText) {
    if (state_ < ConnState::Joined) return;
    BitStream bs;
    bs.write(dialogId);
    bs.write(response);
    bs.write(listItem);
    bs.writeDynStr8(inputText.substr(0, 128));
    sendRpc(RPC_DIALOG_RESPONSE, bs.data(), bs.bitsUsed());
}

void RakNetClient::sendPickedUpPickup(int32_t pickupId) {
    if (state_ < ConnState::Spawned) return;
    BitStream bs;
    bs.write(pickupId);
    sendRpc(RPC_PICKED_UP_PICKUP, bs.data(), bs.bitsUsed());
}

void RakNetClient::requestClass(uint16_t classId) {
    BitStream bs;
    bs.write(classId);
    sendRpc(RPC_REQUEST_CLASS, bs.data(), bs.bitsUsed());
}

void RakNetClient::requestSpawn() {
    sendRpc(RPC_REQUEST_SPAWN, nullptr, 0);
}

void RakNetClient::sendSpawn() {
    sendRpc(RPC_SPAWN, nullptr, 0);
}

void RakNetClient::sendChat(const std::string &text) {
    if (text.empty() || state_ < ConnState::Joined) return;
    if (text[0] == '/') {
        sendCommand(text);
        return;
    }
    BitStream bs;
    bs.writeDynStr8(text.substr(0, 144));
    sendRpc(RPC_CHAT, bs.data(), bs.bitsUsed());
}

void RakNetClient::sendCommand(const std::string &cmd) {
    if (cmd.size() < 2 || state_ < ConnState::Joined) return;
    BitStream bs;
    bs.writeDynStr32(cmd.substr(0, 144));
    sendRpc(RPC_COMMAND, bs.data(), bs.bitsUsed());
}

void RakNetClient::sendOnFootSync(const OnFootData &s) {
    if (state_ < ConnState::Spawned) return;
    BitStream bs;
    bs.write(ID_PLAYER_SYNC);
    bs.write(s.lrKey);
    bs.write(s.udKey);
    bs.write(s.keys);
    bs.write(s.pos[0]); bs.write(s.pos[1]); bs.write(s.pos[2]);
    bs.write(s.quat[0]); bs.write(s.quat[1]); bs.write(s.quat[2]); bs.write(s.quat[3]);
    bs.write(s.health);
    bs.write(s.armour);
    bs.write(s.weapon);
    bs.write(s.specialAction);
    bs.write(s.vel[0]); bs.write(s.vel[1]); bs.write(s.vel[2]);
    bs.write(s.surfOffset[0]); bs.write(s.surfOffset[1]); bs.write(s.surfOffset[2]);
    bs.write(s.surfId);
    bs.write(s.animId);
    bs.write(s.animFlags);
    sendPacket(bs.data(), bs.bitsUsed(), REL_UNRELIABLE, 0);
}

}  // namespace samp
