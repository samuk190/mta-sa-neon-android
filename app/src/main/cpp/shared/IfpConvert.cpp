#include "IfpConvert.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <map>

namespace IfpConvert {
namespace {

// CClientIFP::eFrameType (CClientIFP.h:132-140). ANP2/ANP3 sequence headers store this value directly
// (CClientIFP::ReadSequencesVersion2 casts SSequenceHeaderV2::FrameType), so it is used for every version.
enum FrameType : std::int32_t {
    kUnknownFrame = -1,
    kKr00 = 0,
    kKrt0 = 1,
    kKrts = 2,
    kKr00Compressed = 3,
    kKrt0Compressed = 4,
};

constexpr std::int32_t kUnknownBone = -1;  // eBoneType::UNKNOWN
constexpr std::int32_t kRootBone = 0;      // eBoneType::NORMAL
constexpr std::size_t kCompressedKr00 = 10;  // SCompressed_KR00
constexpr std::size_t kCompressedKrt0 = 16;  // SCompressed_KRT0
// CAnimManager::ms_aAnimations holds 2500 hierarchies (libGTASA 2.10, see NativeLoadIFP).
constexpr std::int32_t kMaxAnimations = 2500;
// CAnimBlendHierarchy::m_nSeqCount is 16 bits and the 32 ped bones are always added.
constexpr std::int32_t kMaxSequences = 0xFFFF - 32;

// CClientIFP::m_karruBoneIds / m_karrstrBoneNames (CClientIFP.h:294-299). Also GetCorrectBoneNameFromID (948-1021).
constexpr std::array<std::int32_t, 32> kBoneIds{0,  1,  2,  3,  4,  5,  8,  6,  7,   31,  32,  33, 34, 35, 36, 21,
                                                22, 23, 24, 25, 26, 302, 301, 201, 41, 42, 43, 44, 51, 52, 53, 54};
constexpr std::array<const char*, 32> kBoneNames{
    "Normal",     "Pelvis",           "Spine",      "Spine1",    "Neck",       "Head",     "Jaw",        "L Brow",
    "R Brow",     "Bip01 L Clavicle", "L UpperArm", "L ForeArm", "L Hand",     "L Finger", "L Finger01", "Bip01 R Clavicle",
    "R UpperArm", "R ForeArm",        "R Hand",     "R Finger",  "R Finger01", "L breast", "R breast",   "Belly",
    "L Thigh",    "L Calf",           "L Foot",     "L Toe0",    "R Thigh",    "R Calf",   "R Foot",     "R Toe0"};

// CClientIFP::GetBoneIDFromName (826-946) and GetCorrectBoneNameFromName (1023-1140), keyed by ConvertStringToKey.
struct BoneAlias {
    const char* key;
    std::int32_t id;
    const char* name;
};
constexpr BoneAlias kBoneAliases[] = {
    {"root", 0, "Normal"},
    {"normal", 0, "Normal"},
    {"pelvis", 1, "Pelvis"},
    {"spine", 2, "Spine"},
    {"spine1", 3, "Spine1"},
    {"neck", 4, "Neck"},
    {"head", 5, "Head"},
    {"jaw", 8, "Jaw"},
    {"lbrow", 6, "L Brow"},
    {"rbrow", 7, "R Brow"},
    {"bip01lclavicle", 31, "Bip01 L Clavicle"},
    {"lupperarm", 32, "L UpperArm"},
    {"lforearm", 33, "L ForeArm"},
    {"lhand", 34, "L Hand"},
    {"lfingers", 35, "L Finger"},
    {"lfinger", 35, "L Finger"},
    {"lfinger01", 36, "L Finger01"},
    {"bip01rclavicle", 21, "Bip01 R Clavicle"},
    {"rupperarm", 22, "R UpperArm"},
    {"rforearm", 23, "R ForeArm"},
    {"rhand", 24, "R Hand"},
    {"rfingers", 25, "R Finger"},
    {"rfinger", 25, "R Finger"},
    {"rfinger01", 26, "R Finger01"},
    {"lbreast", 302, "L Breast"},
    {"rbreast", 301, "R Breast"},
    {"belly", 201, "Belly"},
    {"lthigh", 41, "L Thigh"},
    {"lcalf", 42, "L Calf"},
    {"lfoot", 43, "L Foot"},
    {"ltoe0", 44, "L Toe0"},
    {"rthigh", 51, "R Thigh"},
    {"rcalf", 52, "R Calf"},
    {"rfoot", 53, "R Foot"},
    {"rtoe0", 54, "R Toe0"},
    // GTA III names.
    {"player", 0, "Normal"},
    {"swaist", 1, "Pelvis"},
    {"smid", 2, "Spine"},
    {"storso", 3, "Spine1"},
    {"shead", 5, "Head"},
    {"supperarml", 32, "L UpperArm"},
    {"slowerarml", 33, "L ForeArm"},
    {"supperarmr", 22, "R UpperArm"},
    {"slowerarmr", 23, "R ForeArm"},
    {"srhand", 24, "R Hand"},
    {"slhand", 34, "L Hand"},
    {"supperlegr", 51, "R Thigh"},
    {"slowerlegr", 52, "R Calf"},
    {"sfootr", 53, "R Foot"},
    {"supperlegl", 41, "L Thigh"},
    {"slowerlegl", 42, "L Calf"},
    {"sfootl", 43, "L Foot"},
};

// CClientIFP::CopyDummyKeyFrameByBoneID (591-792): one compressed rest-pose frame per ped bone.
struct DummyFrame {
    std::int32_t id;
    std::array<std::uint8_t, 16> bytes;
};
constexpr DummyFrame kDummyFrames[] = {
    {0, {0x1F, 0x00, 0x00, 0x00, 0x53, 0x0B, 0x4D, 0x0B, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x00}},
    {1, {0xB0, 0xF7, 0xB0, 0xF7, 0x55, 0xF8, 0xAB, 0x07, 0x00, 0x00}},
    {2, {0x0E, 0x00, 0x15, 0x00, 0xBE, 0xFF, 0xFF, 0x0F, 0x00, 0x00}},
    {3, {0x29, 0x00, 0xD9, 0x00, 0xB5, 0x00, 0xF5, 0x0F, 0x00, 0x00}},
    {4, {0x86, 0xFF, 0xB6, 0xFF, 0x12, 0x02, 0xDA, 0x0F, 0x00, 0x00}},
    {5, {0xFA, 0x00, 0x0C, 0x01, 0x96, 0xFE, 0xDF, 0x0F, 0x00, 0x00}},
    {8, {0x00, 0x00, 0x00, 0x00, 0x2B, 0x0D, 0x16, 0x09, 0x00, 0x00}},
    {6, {0xC4, 0x00, 0xFF, 0xFE, 0x47, 0x09, 0xF8, 0x0C, 0x00, 0x00}},
    {7, {0xA2, 0xFF, 0xF8, 0x00, 0x4F, 0x09, 0xF8, 0x0C, 0x00, 0x00}},
    {31, {0x7E, 0xF5, 0x82, 0x02, 0x37, 0xF4, 0x6A, 0xFF, 0x00, 0x00}},
    {32, {0xA8, 0x02, 0x6D, 0x09, 0x1F, 0xFD, 0x51, 0x0C, 0x00, 0x00}},
    {33, {0x00, 0x00, 0x00, 0x00, 0x3A, 0xFE, 0xE6, 0x0F, 0x00, 0x00}},
    {34, {0x9D, 0xF5, 0xBA, 0xFF, 0xEA, 0xFF, 0x29, 0x0C, 0x00, 0x00}},
    {35, {0xFF, 0xFF, 0x00, 0x00, 0xD8, 0x04, 0x3F, 0x0F, 0x00, 0x00}},
    {36, {0x00, 0x00, 0x00, 0x00, 0x54, 0x06, 0xB1, 0x0E, 0x00, 0x00}},
    {21, {0x0B, 0x0A, 0x3D, 0xFE, 0xBB, 0xF3, 0xCF, 0xFE, 0x00, 0x00}},
    {22, {0xF7, 0xFD, 0xED, 0xF6, 0xEB, 0xFD, 0xD9, 0x0C, 0x00, 0x00}},
    {23, {0x00, 0x00, 0x00, 0x00, 0x42, 0xFF, 0xFB, 0x0F, 0x00, 0x00}},
    {24, {0xE9, 0x0B, 0x94, 0x00, 0x25, 0x02, 0x72, 0x0A, 0x00, 0x00}},
    {25, {0x37, 0x00, 0xCB, 0xFF, 0x10, 0x09, 0x2E, 0x0D, 0x00, 0x00}},
    {26, {0x00, 0x00, 0x00, 0x00, 0x60, 0x06, 0xAC, 0x0E, 0x00, 0x00}},
    {302, {0xC5, 0x01, 0x2B, 0x01, 0x53, 0x0A, 0x09, 0x0C, 0x00, 0x00}},
    {301, {0x2F, 0xFF, 0xA5, 0xFF, 0xBA, 0x0A, 0xD6, 0x0B, 0x00, 0x00}},
    {201, {0x00, 0x00, 0x00, 0x00, 0x20, 0x0B, 0x7F, 0x0B, 0x00, 0x00}},
    {41, {0x23, 0xFE, 0x44, 0xF0, 0x19, 0xFE, 0x25, 0x01, 0x00, 0x00}},
    {42, {0x00, 0x00, 0x00, 0x00, 0x1E, 0xFC, 0x85, 0x0F, 0x00, 0x00}},
    {43, {0xBB, 0xFE, 0x3E, 0xFF, 0xD2, 0x01, 0xD3, 0x0F, 0x00, 0x00}},
    {44, {0x00, 0x00, 0x01, 0x00, 0x8D, 0x0B, 0x12, 0x0B, 0x00, 0x00}},
    {51, {0x0F, 0xFF, 0x19, 0xF0, 0x44, 0x01, 0xBB, 0x00, 0x00, 0x00}},
    {52, {0x00, 0x00, 0x00, 0x00, 0x64, 0xFD, 0xC9, 0x0F, 0x00, 0x00}},
    {53, {0x11, 0x01, 0x9F, 0xFF, 0x9E, 0x01, 0xE0, 0x0F, 0x00, 0x00}},
    {54, {0x00, 0x00, 0x00, 0x00, 0x50, 0x0B, 0x4F, 0x0B, 0x00, 0x00}},
};

struct Sequence {
    std::string name;
    std::int32_t bone = kUnknownBone;
    bool root = false;               // compressed KRT0 (with translation) instead of KR00
    std::uint32_t frames = 0;
    std::vector<std::uint8_t> data;  // compressed key frames
};

struct Animation {
    std::string name;
    std::map<std::int32_t, Sequence> known;  // SequenceMapType: the last sequence of a bone wins
    std::vector<Sequence> unknown;           // sequences 32.. (bone id UNKNOWN)
};

// CFileReader with bounds checks: every read past the end clears `ok`.
struct Reader {
    std::span<const std::uint8_t> data;
    std::size_t pos = 0;
    bool ok = true;

    bool Has(std::size_t n) const { return ok && n <= data.size() - pos; }
    bool Skip(std::size_t n) {
        if (!Has(n)) return ok = false;
        pos += n;
        return true;
    }
    const std::uint8_t* Take(std::size_t n) {
        if (!Has(n)) {
            ok = false;
            return nullptr;
        }
        const std::uint8_t* p = data.data() + pos;
        pos += n;
        return p;
    }
    std::uint32_t U32() {
        const std::uint8_t* p = Take(4);
        if (!p) return 0;
        return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
               (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
    }
    std::int32_t I32() { return static_cast<std::int32_t>(U32()); }
    float F32() {
        const std::uint32_t bits = U32();
        float value = 0.f;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }
    // ReadStringNullTerminated: `size` bytes are consumed, the text stops at the first NUL.
    std::string Text(std::size_t size, std::size_t maxLength) {
        const std::uint8_t* p = Take(size);
        if (!p) return {};
        std::size_t length = 0;
        while (length < size && length < maxLength && p[length] != 0) ++length;
        return std::string(reinterpret_cast<const char*>(p), length);
    }
};

// CClientIFP::RoundSize (802-808).
std::uint32_t RoundSize(std::uint32_t size) {
    return (size & 3u) ? size + 4u - (size & 3u) : size;
}

// CClientIFP::ConvertStringToKey (794-800).
std::string ToKey(const std::string& name) {
    std::string key;
    key.reserve(name.size());
    for (char ch : name) {
        if (ch == ' ') continue;
        key.push_back((ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch - 'A' + 'a') : ch);
    }
    return key;
}

std::int32_t BoneIdFromName(const std::string& key) {
    for (const BoneAlias& alias : kBoneAliases)
        if (key == alias.key) return alias.id;
    return kUnknownBone;
}

std::string CorrectNameFromName(const std::string& key) {
    for (const BoneAlias& alias : kBoneAliases)
        if (key == alias.key) return alias.name;
    return key;
}

std::string CorrectNameFromId(std::int32_t id) {
    for (std::size_t i = 0; i < kBoneIds.size(); ++i)
        if (kBoneIds[i] == id) return kBoneNames[i];
    return {};
}

FrameType FrameTypeFromFourCC(const std::uint8_t* fourcc) {
    if (std::memcmp(fourcc, "KRTS", 4) == 0) return kKrts;
    if (std::memcmp(fourcc, "KRT0", 4) == 0) return kKrt0;
    if (std::memcmp(fourcc, "KR00", 4) == 0) return kKr00;
    return kUnknownFrame;
}

// static_cast<int16_t>(float) of the desktop, without the undefined behaviour for values out of range.
std::int16_t ToI16(float value) {
    if (!(value == value)) return 0;
    value = std::clamp(value, -32768.f, 32767.f);
    return static_cast<std::int16_t>(value);
}

void PutI16(std::vector<std::uint8_t>& out, std::int16_t value) {
    const auto bits = static_cast<std::uint16_t>(value);
    out.push_back(static_cast<std::uint8_t>(bits & 0xFFu));
    out.push_back(static_cast<std::uint8_t>(bits >> 8));
}

void PutU32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) out.push_back(static_cast<std::uint8_t>(value >> shift));
}

void PutName(std::vector<std::uint8_t>& out, const std::string& name) {
    std::array<std::uint8_t, 24> field{};
    std::memcpy(field.data(), name.data(), std::min<std::size_t>(name.size(), field.size() - 1));
    out.insert(out.end(), field.begin(), field.end());
}

// CClientIFP::ReadSequenceKeyFrames / ReadKeyFramesAsCompressed (276-431). Uncompressed frames are conjugated and
// compressed (rotation * 4096, time * 60 + 0.5, translation * 1024); compressed frames are copied.
bool ReadKeyFrames(Reader& in, FrameType type, std::int32_t frames, Sequence& seq) {
    std::size_t sourceSize = 0;
    switch (type) {
        case kKr00: sourceSize = 20; break;
        case kKrt0: sourceSize = 32; break;
        case kKrts: sourceSize = 44; break;
        case kKr00Compressed: sourceSize = kCompressedKr00; break;
        case kKrt0Compressed: sourceSize = kCompressedKrt0; break;
        default: return false;  // the desktop cannot step over an unknown frame type either
    }
    if (frames <= 0) return false;
    const auto count = static_cast<std::size_t>(frames);
    if (count > (in.data.size() - in.pos) / sourceSize) return in.ok = false;

    seq.root = type != kKr00 && type != kKr00Compressed;  // IsKeyFramesTypeRoot (810-824)
    seq.frames = static_cast<std::uint32_t>(count);
    seq.data.clear();
    seq.data.reserve(count * (seq.root ? kCompressedKrt0 : kCompressedKr00));
    if (type == kKr00Compressed || type == kKrt0Compressed) {
        const std::uint8_t* p = in.Take(count * sourceSize);
        if (!p) return false;
        seq.data.assign(p, p + count * sourceSize);
        return true;
    }
    for (std::size_t i = 0; i < count; ++i) {
        const float rx = in.F32();
        const float ry = in.F32();
        const float rz = in.F32();
        const float rw = in.F32();
        float tx = 0.f, ty = 0.f, tz = 0.f;
        if (type != kKr00) {
            tx = in.F32();
            ty = in.F32();
            tz = in.F32();
        }
        if (type == kKrts) in.Skip(12);  // scale is not used
        const float time = in.F32();
        PutI16(seq.data, ToI16(-rx * 4096.0f));
        PutI16(seq.data, ToI16(-ry * 4096.0f));
        PutI16(seq.data, ToI16(-rz * 4096.0f));
        PutI16(seq.data, ToI16(rw * 4096.0f));
        PutI16(seq.data, ToI16(time * 60.0f + 0.5f));
        if (seq.root) {
            PutI16(seq.data, ToI16(tx * 1024.0f));
            PutI16(seq.data, ToI16(ty * 1024.0f));
            PutI16(seq.data, ToI16(tz * 1024.0f));
        }
    }
    return in.ok;
}

void Keep(Animation& anim, Sequence&& seq) {
    if (seq.bone == kUnknownBone) {
        anim.unknown.push_back(std::move(seq));
    } else {
        anim.known[seq.bone] = std::move(seq);
    }
}

// CClientIFP::ReadIFPVersion1 (99-120), ReadHeaderVersion1 (299-307), ReadAnimationNameVersion1 (309-319),
// ReadDgan (321-327), ReadSequencesVersion1 (168-202), ReadSequenceVersion1 (237-252).
bool ReadVersion1(Reader& in, std::vector<Animation>& anims) {
    in.U32();  // OffsetEOF
    in.Skip(4);  // INFO
    const std::uint32_t infoSize = RoundSize(in.U32());
    if (!in.ok || infoSize < 4 || !in.Has(infoSize)) return false;
    Reader info{in.data.subspan(in.pos, infoSize)};
    const std::int32_t entries = info.I32();
    in.Skip(infoSize);
    if (entries < 0 || entries > kMaxAnimations) return false;

    anims.resize(static_cast<std::size_t>(entries));
    for (Animation& anim : anims) {
        in.Skip(4);  // NAME
        const std::uint32_t nameSize = RoundSize(in.U32());
        anim.name = in.Text(nameSize, 23);

        in.Skip(4);  // DGAN
        in.U32();
        in.Skip(4);  // INFO
        const std::uint32_t dganInfoSize = RoundSize(in.U32());
        if (!in.ok || dganInfoSize < 4 || !in.Has(dganInfoSize)) return false;
        Reader dganInfo{in.data.subspan(in.pos, dganInfoSize)};
        const std::int32_t sequences = dganInfo.I32();
        in.Skip(dganInfoSize);
        if (sequences < 0 || sequences > kMaxSequences) return false;

        for (std::int32_t s = 0; s < sequences; ++s) {
            in.Skip(8);  // CPAN
            in.Skip(4);  // ANIM
            const std::uint32_t animSize = RoundSize(in.U32());
            if (!in.ok || animSize < 32 || !in.Has(animSize)) return false;
            Reader animChunk{in.data.subspan(in.pos, animSize)};
            const std::string boneName = animChunk.Text(28, 27);
            const std::int32_t frames = animChunk.I32();
            in.Skip(animSize);
            if (frames == 0) continue;

            const std::string key = ToKey(boneName);
            Sequence seq;
            seq.bone = BoneIdFromName(key);
            seq.name = CorrectNameFromName(key);
            const std::uint8_t* kfrm = in.Take(8);
            if (!kfrm) return false;
            if (!ReadKeyFrames(in, FrameTypeFromFourCC(kfrm), frames, seq)) return false;
            Keep(anim, std::move(seq));
        }
        if (!in.ok) return false;
    }
    return in.ok;
}

// CClientIFP::ReadIFPVersion2 (122-144), ReadAnimationHeaderVersion2 (336-345), ReadSequencesVersion2 (204-235),
// ReadSequenceVersion2 (254-274).
bool ReadVersion2(Reader& in, bool anp3, std::vector<Animation>& anims) {
    in.U32();  // OffsetEOF
    in.Skip(24);  // InternalFileName
    const std::int32_t total = in.I32();
    if (!in.ok || total < 0 || total > kMaxAnimations) return false;

    anims.resize(static_cast<std::size_t>(total));
    for (Animation& anim : anims) {
        anim.name = in.Text(24, 23);
        const std::int32_t objects = in.I32();
        if (anp3) in.Skip(8);  // FrameSize, isCompressed
        if (!in.ok || objects < 0 || objects > kMaxSequences) return false;

        for (std::int32_t s = 0; s < objects; ++s) {
            const std::string boneName = in.Text(24, 23);
            const std::int32_t frameType = in.I32();
            const std::int32_t frames = in.I32();
            std::int32_t bone = in.I32();
            if (!in.ok) return false;

            const std::string key = ToKey(boneName);
            std::string name;
            if (bone == kUnknownBone) {
                bone = BoneIdFromName(key);
                name = CorrectNameFromName(key);
            } else {
                name = CorrectNameFromId(bone);
                if (name.empty()) name = CorrectNameFromName(key);
            }
            // The desktop keeps a sequence without frames as an empty slot, which has nothing to play. It is
            // left out here: GTA's frame lookup assumes at least one key frame.
            if (frames <= 0) continue;
            Sequence seq;
            seq.bone = bone;
            seq.name = std::move(name);
            if (!ReadKeyFrames(in, static_cast<FrameType>(frameType), frames, seq)) return false;
            Keep(anim, std::move(seq));
        }
    }
    return in.ok;
}

void WriteSequence(std::vector<std::uint8_t>& out, const Sequence& seq) {
    PutName(out, seq.name);
    PutU32(out, seq.root ? kKrt0Compressed : kKr00Compressed);
    PutU32(out, seq.frames);
    PutU32(out, static_cast<std::uint32_t>(seq.bone));
    out.insert(out.end(), seq.data.begin(), seq.data.end());
}

Sequence DummySequence(std::size_t index) {
    // CClientIFP::InsertAnimationDummySequence (563-589).
    Sequence seq;
    seq.name = kBoneNames[index];
    seq.bone = kBoneIds[index];
    seq.root = seq.bone == kRootBone;
    seq.frames = 1;
    const std::size_t size = seq.root ? kCompressedKrt0 : kCompressedKr00;
    for (const DummyFrame& dummy : kDummyFrames) {
        if (dummy.id == seq.bone) {
            seq.data.assign(dummy.bytes.begin(), dummy.bytes.begin() + size);
            break;
        }
    }
    return seq;
}

}  // namespace

bool ToEngineAnp3(std::span<const std::uint8_t> ifp, const std::string& blockName, Result& out) {
    out = {};
    Reader in{ifp};
    const std::uint8_t* version = in.Take(4);
    if (!version) return false;
    std::vector<Animation> anims;
    bool read = false;
    if (std::memcmp(version, "ANP3", 4) == 0) {
        read = ReadVersion2(in, true, anims);
    } else if (std::memcmp(version, "ANP2", 4) == 0) {
        read = ReadVersion2(in, false, anims);
    } else if (std::memcmp(version, "ANPK", 4) == 0) {
        read = ReadVersion1(in, anims);
    }
    if (!read) return false;

    // ANP3 (CAnimManager::LoadAnimFile_ANP23): header, then per animation its name, sequence count, frame bytes and
    // the compressed flag, then per sequence its name, frame type, frame count, bone tag and frames.
    std::vector<std::uint8_t>& o = out.anp3;
    o.insert(o.end(), {'A', 'N', 'P', '3'});
    PutU32(o, 0);  // size, written below
    PutName(o, blockName);
    PutU32(o, static_cast<std::uint32_t>(anims.size()));
    out.animNames.reserve(anims.size());
    for (Animation& anim : anims) {
        // CClientIFP::MoveSequencesWithDummies (515-537): the 32 ped bones first, in m_karruBoneIds order, then
        // the sequences of bones the desktop does not know.
        std::vector<Sequence> sequences;
        sequences.reserve(kBoneIds.size() + anim.unknown.size());
        for (std::size_t i = 0; i < kBoneIds.size(); ++i) {
            auto found = anim.known.find(kBoneIds[i]);
            sequences.push_back(found != anim.known.end() ? std::move(found->second) : DummySequence(i));
        }
        for (Sequence& seq : anim.unknown) sequences.push_back(std::move(seq));

        std::size_t frameBytes = 0;
        for (const Sequence& seq : sequences) frameBytes += seq.data.size();
        if (frameBytes > 0x7FFFFFFFu) return false;

        PutName(o, anim.name);
        PutU32(o, static_cast<std::uint32_t>(sequences.size()));
        PutU32(o, static_cast<std::uint32_t>(frameBytes));
        PutU32(o, 1);  // m_kbAllKeyFramesCompressed
        for (const Sequence& seq : sequences) WriteSequence(o, seq);
        out.animNames.push_back(anim.name);
    }
    const auto size = static_cast<std::uint32_t>(o.size() - 8);
    std::memcpy(o.data() + 4, &size, sizeof(size));  // little-endian on every target
    return true;
}

}  // namespace IfpConvert
