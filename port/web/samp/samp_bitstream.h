// Minimal MSB-first RakNet 3.62 BitStream for SA-MP / open.mp protocol.
// Wire-compatible with openmultiplayer/RakNet BitStream (RAKNET_LEGACY).
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace samp {

class BitStream {
public:
    BitStream() = default;

    BitStream(const uint8_t *src, size_t byteLen)
        : buf_(src, src + byteLen), writeBits_(byteLen * 8), readBits_(0) {}

    const uint8_t *data() const { return buf_.empty() ? nullptr : buf_.data(); }
    size_t bitsUsed() const { return writeBits_; }
    size_t bytesUsed() const { return (writeBits_ + 7) >> 3; }
    size_t readOffset() const { return readBits_; }
    size_t unreadBits() const { return readBits_ <= writeBits_ ? (writeBits_ - readBits_) : 0; }
    void ignoreBits(size_t n) { readBits_ += n; }
    void ignoreBytes(size_t n) { readBits_ += n * 8; }

    void alignWrite() { writeBits_ = (writeBits_ + 7) & ~size_t(7); }
    void alignRead() { readBits_ = (readBits_ + 7) & ~size_t(7); }

    void writeBit(bool v) {
        ensureBits(1);
        size_t byteIdx = writeBits_ >> 3;
        size_t bitIdx = writeBits_ & 7;
        if (bitIdx == 0) buf_[byteIdx] = 0;
        if (v) buf_[byteIdx] |= static_cast<uint8_t>(0x80u >> bitIdx);
        writeBits_++;
    }

    bool readBit(bool &out) {
        if (unreadBits() < 1) return false;
        size_t byteIdx = readBits_ >> 3;
        size_t bitIdx = readBits_ & 7;
        out = ((buf_[byteIdx] & (0x80u >> bitIdx)) != 0);
        readBits_++;
        return true;
    }

    void writeBits(const uint8_t *input, size_t numBits, bool rightAligned = true) {
        if (numBits == 0) return;
        ensureBits(numBits);
        size_t offset = 0;
        size_t rem = numBits;
        while (rem > 0) {
            uint8_t b = input[offset++];
            size_t take = rem >= 8 ? 8 : rem;
            if (take < 8 && rightAligned) {
                b = static_cast<uint8_t>(b << (8 - take));
            }
            size_t byteIdx = writeBits_ >> 3;
            size_t mod = writeBits_ & 7;
            if (mod == 0) {
                buf_[byteIdx] = b;
            } else {
                buf_[byteIdx] |= static_cast<uint8_t>(b >> mod);
                if (8 - mod < take) {
                    buf_[byteIdx + 1] = static_cast<uint8_t>(b << (8 - mod));
                }
            }
            writeBits_ += take;
            rem -= take;
        }
    }

    bool readBits(uint8_t *output, size_t numBits, bool alignRight = true) {
        if (numBits == 0) return true;
        if (unreadBits() < numBits) return false;
        size_t offset = 0;
        size_t rem = numBits;
        while (rem > 0) {
            size_t take = rem >= 8 ? 8 : rem;
            size_t byteIdx = readBits_ >> 3;
            size_t mod = readBits_ & 7;
            uint8_t b = static_cast<uint8_t>(buf_[byteIdx] << mod);
            if (mod != 0 && 8 - mod < take) {
                b |= static_cast<uint8_t>(buf_[byteIdx + 1] >> (8 - mod));
            }
            if (take < 8) {
                b &= static_cast<uint8_t>(0xFFu << (8 - take));
                if (alignRight) b >>= (8 - take);
            }
            output[offset++] = b;
            readBits_ += take;
            rem -= take;
        }
        return true;
    }

    void writeAlignedBytes(const uint8_t *src, size_t len) {
        alignWrite();
        writeBits(src, len * 8, true);
    }

    bool readAlignedBytes(uint8_t *dst, size_t len) {
        alignRead();
        return readBits(dst, len * 8, true);
    }

    template <typename T>
    void write(const T &val) {
        writeBits(reinterpret_cast<const uint8_t *>(&val), sizeof(T) * 8, true);
    }

    void write(bool val) { writeBit(val); }

    template <typename T>
    bool read(T &val) {
        return readBits(reinterpret_cast<uint8_t *>(&val), sizeof(T) * 8, true);
    }

    bool read(bool &val) { return readBit(val); }

    void writeCompressedRaw(const uint8_t *input, size_t byteSize, bool unsignedData) {
        uint8_t match = unsignedData ? 0x00 : 0xFF;
        size_t cur = byteSize - 1;
        while (cur > 0) {
            if (input[cur] == match) {
                writeBit(true);
            } else {
                writeBit(false);
                writeBits(input, (cur + 1) * 8, true);
                return;
            }
            cur--;
        }
        if ((unsignedData && (input[0] & 0xF0) == 0x00) ||
            (!unsignedData && (input[0] & 0xF0) == 0xF0)) {
            writeBit(true);
            writeBits(&input[0], 4, true);
        } else {
            writeBit(false);
            writeBits(&input[0], 8, true);
        }
    }

    bool readCompressedRaw(uint8_t *output, size_t byteSize, bool unsignedData) {
        uint8_t match = unsignedData ? 0x00 : 0xFF;
        size_t cur = byteSize - 1;
        bool half = false;
        while (cur > 0) {
            if (!readBit(half)) return false;
            if (half) {
                output[cur] = match;
            } else {
                return readBits(output, (cur + 1) * 8, true);
            }
            cur--;
        }
        if (!readBit(half)) return false;
        if (half) {
            uint8_t low = 0;
            if (!readBits(&low, 4, true)) return false;
            output[0] = static_cast<uint8_t>((match & 0xF0) | (low & 0x0F));
            return true;
        }
        return readBits(&output[0], 8, true);
    }

    void writeCompressedU16(uint16_t v) { writeCompressedRaw(reinterpret_cast<const uint8_t *>(&v), 2, true); }
    void writeCompressedU32(uint32_t v) { writeCompressedRaw(reinterpret_cast<const uint8_t *>(&v), 4, true); }
    bool readCompressedU16(uint16_t &v) { return readCompressedRaw(reinterpret_cast<uint8_t *>(&v), 2, true); }
    bool readCompressedU32(uint32_t &v) { return readCompressedRaw(reinterpret_cast<uint8_t *>(&v), 4, true); }

    bool readCompressedFloat(float &out) {
        uint16_t raw = 0;
        if (!read(raw)) return false;
        out = (static_cast<float>(raw) / 32767.5f) - 1.0f;
        return true;
    }

    bool readNormQuat(float &w, float &x, float &y, float &z) {
        bool wNeg = false, xNeg = false, yNeg = false, zNeg = false;
        uint16_t cx = 0, cy = 0, cz = 0;
        if (!readBit(wNeg) || !readBit(xNeg) || !readBit(yNeg) || !readBit(zNeg)) return false;
        if (!read(cx) || !read(cy) || !read(cz)) return false;
        x = static_cast<float>(cx) / 65535.0f;
        y = static_cast<float>(cy) / 65535.0f;
        z = static_cast<float>(cz) / 65535.0f;
        if (xNeg) x = -x;
        if (yNeg) y = -y;
        if (zNeg) z = -z;
        float diff = 1.0f - x * x - y * y - z * z;
        w = diff > 0.0f ? std::sqrt(diff) : 0.0f;
        if (wNeg) w = -w;
        return true;
    }

    bool readCompressedVec3(float &x, float &y, float &z) {
        float mag = 0.0f;
        if (!read(mag)) return false;
        if (mag == 0.0f) {
            x = y = z = 0.0f;
            return true;
        }
        float cx = 0.0f, cy = 0.0f, cz = 0.0f;
        if (!readCompressedFloat(cx) || !readCompressedFloat(cy) || !readCompressedFloat(cz)) return false;
        x = cx * mag;
        y = cy * mag;
        z = cz * mag;
        return true;
    }

    bool readDynStr8(std::string &out) {
        uint8_t len = 0;
        if (!read(len)) return false;
        out.resize(len);
        if (len == 0) return true;
        return readBits(reinterpret_cast<uint8_t *>(&out[0]), size_t(len) * 8, true);
    }

    bool readDynStr16(std::string &out) {
        uint16_t len = 0;
        if (!read(len) || len > 4096) return false;
        out.resize(len);
        if (len == 0) return true;
        return readBits(reinterpret_cast<uint8_t *>(&out[0]), size_t(len) * 8, true);
    }

    bool readDynStr32(std::string &out) {
        uint32_t len = 0;
        if (!read(len) || len > 4096) return false;
        out.resize(len);
        if (len == 0) return true;
        return readBits(reinterpret_cast<uint8_t *>(&out[0]), size_t(len) * 8, true);
    }

    void writeDynStr8(const std::string &s) {
        uint8_t len = s.size() > 255 ? 255 : static_cast<uint8_t>(s.size());
        write(len);
        if (len > 0) writeBits(reinterpret_cast<const uint8_t *>(s.data()), size_t(len) * 8, true);
    }

    void writeDynStr32(const std::string &s) {
        uint32_t len = static_cast<uint32_t>(s.size());
        write(len);
        if (len > 0) writeBits(reinterpret_cast<const uint8_t *>(s.data()), size_t(len) * 8, true);
    }

    // RakNet 3.62 StringCompressor::DecodeString (exact English Huffman frequency table).
    bool readCompressedStr(std::string &out, size_t maxChars = 4096) {
        struct Node {
            uint8_t value = 0;
            uint32_t weight = 0;
            Node *left = nullptr;
            Node *right = nullptr;
        };
        struct Tree {
            std::vector<Node> pool;
            Node *root = nullptr;
            Tree() {
                static const uint32_t freq[256] = {
                    0,0,0,0,0,0,0,0,0,0,722,0,0,2,0,0, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
                    11084,58,63,1,0,31,0,317,64,64,44,0,695,62,980,266,
                    69,67,56,7,73,3,14,2,69,1,167,9,1,2,25,94,
                    0,195,139,34,96,48,103,56,125,653,21,5,23,64,85,44,
                    34,7,92,76,147,12,14,57,15,39,15,1,1,1,2,3,
                    0,3611,845,1077,1884,5870,841,1057,2501,3212,164,531,2019,1330,3056,4037,
                    848,47,2586,2919,4771,1707,535,1106,152,1243,100,0,2,0,10,0,
                    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
                    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
                    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
                    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
                };
                pool.reserve(512);
                std::vector<Node *> list;
                list.reserve(256);
                auto insertSorted = [&](Node *n) {
                    auto it = list.begin();
                    while (it != list.end() && (*it)->weight < n->weight) ++it;
                    list.insert(it, n);
                };
                for (int i = 0; i < 256; ++i) {
                    pool.push_back(Node{static_cast<uint8_t>(i), freq[i] ? freq[i] : 1u, nullptr, nullptr});
                    insertSorted(&pool.back());
                }
                while (list.size() > 1) {
                    Node *lesser = list[0];
                    Node *greater = list[1];
                    list.erase(list.begin(), list.begin() + 2);
                    pool.push_back(Node{0, lesser->weight + greater->weight, lesser, greater});
                    insertSorted(&pool.back());
                }
                root = list[0];
            }
        };
        static const Tree kTree;

        out.clear();
        uint16_t bitLen = 0;
        if (!readCompressedU16(bitLen)) return false;
        if (bitLen == 0) return true;
        if (unreadBits() < bitLen) return false;

        const Node *cur = kTree.root;
        for (uint16_t i = 0; i < bitLen; ++i) {
            bool bit = false;
            if (!readBit(bit)) return false;
            cur = bit ? cur->right : cur->left;
            if (!cur) return false;
            if (!cur->left && !cur->right) {
                if (cur->value == 0) {
                    // Stop at NUL terminator, skipping any padding bits in this string
                    if (i + 1 < bitLen) ignoreBits(bitLen - (i + 1));
                    return true;
                }
                if (out.size() < maxChars) out.push_back(static_cast<char>(cur->value));
                cur = kTree.root;
            }
        }
        return true;
    }

private:
    void ensureBits(size_t extra) {
        size_t neededBytes = (writeBits_ + extra + 7) >> 3;
        if (neededBytes > buf_.size()) buf_.resize(neededBytes, 0);
    }

    std::vector<uint8_t> buf_;
    size_t writeBits_ = 0;
    size_t readBits_ = 0;
};

}  // namespace samp
