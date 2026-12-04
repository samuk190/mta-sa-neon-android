// Host checks for IfpConvert (custom IFP -> ANP3 for CAnimManager::LoadAnimFile).
//   cmake --build <build-dir> --target neon_ifp_convert_tests && <build-dir>/neon_ifp_convert_tests
#include "../../app/src/main/cpp/shared/IfpConvert.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                    \
        }                                                                    \
    } while (0)

using Bytes = std::vector<std::uint8_t>;

void Put(Bytes& b, const char* fourcc) { b.insert(b.end(), fourcc, fourcc + 4); }
void U32(Bytes& b, std::uint32_t v) {
    for (int s = 0; s < 32; s += 8) b.push_back(static_cast<std::uint8_t>(v >> s));
}
void F32(Bytes& b, float f) {
    std::uint32_t v;
    std::memcpy(&v, &f, 4);
    U32(b, v);
}
void I16(Bytes& b, std::int16_t v) {
    b.push_back(static_cast<std::uint8_t>(v & 0xFF));
    b.push_back(static_cast<std::uint8_t>((static_cast<std::uint16_t>(v) >> 8) & 0xFF));
}
void Name(Bytes& b, const std::string& s, std::size_t field) {
    std::string f = s;
    f.resize(field, '\0');
    b.insert(b.end(), f.begin(), f.end());
}
// IFP v1 chunk: fourcc, size, data padded to 4.
void Chunk(Bytes& b, const char* fourcc, const Bytes& data) {
    Put(b, fourcc);
    U32(b, static_cast<std::uint32_t>(data.size()));
    b.insert(b.end(), data.begin(), data.end());
    while (b.size() % 4) b.push_back(0);
}

struct Seq {
    std::string name;
    std::uint32_t type = 0;
    std::uint32_t frames = 0;
    std::int32_t bone = 0;
    Bytes data;
};
struct Anim {
    std::string name;
    std::uint32_t frameBytes = 0;
    std::uint32_t flags = 0;
    std::vector<Seq> seqs;
};

std::uint32_t R32(const Bytes& b, std::size_t& p) {
    std::uint32_t v = b[p] | (b[p + 1] << 8) | (b[p + 2] << 16) | (static_cast<std::uint32_t>(b[p + 3]) << 24);
    p += 4;
    return v;
}
std::string RName(const Bytes& b, std::size_t& p) {
    std::string s(reinterpret_cast<const char*>(b.data() + p), 24);
    s.resize(std::strlen(s.c_str()));
    p += 24;
    return s;
}
std::int16_t R16(const Bytes& b, std::size_t off) {
    return static_cast<std::int16_t>(b[off] | (b[off + 1] << 8));
}

// Reads the ANP3 the way LoadAnimFile_ANP23 does; false when it would read past the end.
bool ParseAnp3(const Bytes& b, std::string& block, std::vector<Anim>& anims) {
    if (b.size() < 36 || std::memcmp(b.data(), "ANP3", 4) != 0) return false;
    std::size_t p = 4;
    if (R32(b, p) != b.size() - 8) return false;
    block = RName(b, p);
    const std::uint32_t n = R32(b, p);
    for (std::uint32_t a = 0; a < n; ++a) {
        Anim anim;
        if (p + 36 > b.size()) return false;
        anim.name = RName(b, p);
        const std::uint32_t seqs = R32(b, p);
        anim.frameBytes = R32(b, p);
        anim.flags = R32(b, p);
        std::uint32_t used = 0;
        for (std::uint32_t s = 0; s < seqs; ++s) {
            Seq seq;
            if (p + 36 > b.size()) return false;
            seq.name = RName(b, p);
            seq.type = R32(b, p);
            seq.frames = R32(b, p);
            seq.bone = static_cast<std::int32_t>(R32(b, p));
            const std::size_t size = seq.type == 3 ? 10 : (seq.type == 4 ? 16 : 0);
            if (!size || p + size * seq.frames > b.size()) return false;
            seq.data.assign(b.begin() + p, b.begin() + p + size * seq.frames);
            p += size * seq.frames;
            used += static_cast<std::uint32_t>(size * seq.frames);
            anim.seqs.push_back(std::move(seq));
        }
        if (used != anim.frameBytes) return false;  // LoadAnimFile mallocs exactly this much
        anims.push_back(std::move(anim));
    }
    return p == b.size();
}

const Seq* FindBone(const Anim& a, std::int32_t bone) {
    for (const Seq& s : a.seqs)
        if (s.bone == bone) return &s;
    return nullptr;
}

void TestAnpk() {
    // GTA III style: one animation "Dance", a root ("Swaist" -> Pelvis) with translation and one unknown bone.
    Bytes info;
    U32(info, 1);
    Name(info, "mydance", 8);
    Bytes body;
    Chunk(body, "INFO", info);
    Chunk(body, "NAME", Bytes{'D', 'a', 'n', 'c', 'e', 0});

    Bytes dgan;
    {
        Bytes dinfo;
        U32(dinfo, 2);
        U32(dinfo, 0);
        Chunk(dgan, "INFO", dinfo);

        // CPAN { ANIM { name[28], frames, unk, next, prev, unk2 } } KRT0 frames
        for (int s = 0; s < 2; ++s) {
            Bytes anim;
            Name(anim, s == 0 ? "Swaist" : "Tail Bone", 28);
            U32(anim, s == 0 ? 2 : 1);
            U32(anim, 0);
            U32(anim, 0);
            U32(anim, 0);
            U32(anim, 0);
            Bytes cpan;
            Chunk(cpan, "ANIM", anim);
            Put(dgan, "CPAN");
            U32(dgan, static_cast<std::uint32_t>(cpan.size()));
            dgan.insert(dgan.end(), cpan.begin(), cpan.end());
            if (s == 0) {
                Put(dgan, "KRT0");
                U32(dgan, 2 * 32);
                for (int f = 0; f < 2; ++f) {
                    F32(dgan, 0.5f), F32(dgan, 0.f), F32(dgan, 0.f), F32(dgan, 1.f);  // rotation
                    F32(dgan, 1.f), F32(dgan, -2.f), F32(dgan, 0.25f);                // translation
                    F32(dgan, f * 0.5f);                                              // time
                }
            } else {
                Put(dgan, "KR00");
                U32(dgan, 20);
                F32(dgan, 0.f), F32(dgan, 0.f), F32(dgan, 0.f), F32(dgan, 1.f), F32(dgan, 0.f);
            }
        }
    }
    Put(body, "DGAN");
    U32(body, static_cast<std::uint32_t>(dgan.size()));
    body.insert(body.end(), dgan.begin(), dgan.end());

    Bytes file;
    Put(file, "ANPK");
    U32(file, static_cast<std::uint32_t>(body.size()));
    file.insert(file.end(), body.begin(), body.end());

    IfpConvert::Result r;
    CHECK(IfpConvert::ToEngineAnp3(file, "custom", r));
    CHECK(r.animNames == std::vector<std::string>{"Dance"});
    std::string block;
    std::vector<Anim> anims;
    CHECK(ParseAnp3(r.anp3, block, anims));
    CHECK(block == "custom");
    if (anims.size() != 1) {
        CHECK(anims.size() == 1);
        return;
    }
    const Anim& a = anims[0];
    CHECK(a.name == "Dance");
    CHECK(a.flags == 1);
    CHECK(a.seqs.size() == 33);  // 32 ped bones + the unknown one
    const Seq* pelvis = FindBone(a, 1);
    CHECK(pelvis && pelvis->name == "Pelvis" && pelvis->type == 4 && pelvis->frames == 2);
    if (pelvis && pelvis->data.size() == 32) {
        CHECK(R16(pelvis->data, 0) == -2048);  // conjugated x * 4096
        CHECK(R16(pelvis->data, 6) == 4096);   // w * 4096
        CHECK(R16(pelvis->data, 8) == 0);      // time 0
        CHECK(R16(pelvis->data, 10) == 1024);  // translation * 1024
        CHECK(R16(pelvis->data, 12) == -2048);
        CHECK(R16(pelvis->data, 14) == 256);
        CHECK(R16(pelvis->data, 16 + 8) == 30);  // 0.5 s * 60 + 0.5
    }
    CHECK(a.seqs[1].bone == 1);  // m_karruBoneIds order: Normal, Pelvis, ...
    const Seq& root = a.seqs[0];
    CHECK(root.bone == 0 && root.name == "Normal" && root.type == 4 && root.frames == 1 && root.data[0] == 0x1F);
    const Seq& extra = a.seqs[32];
    CHECK(extra.bone == -1 && extra.name == "tailbone" && extra.type == 3 && extra.frames == 1);
    const Seq* jaw = FindBone(a, 8);
    CHECK(jaw && jaw->name == "Jaw" && jaw->type == 3 && jaw->frames == 1 && jaw->data[4] == 0x2B);
}

Bytes MakeAnp(const char* version, std::int32_t frameType, std::int32_t boneId, const std::string& boneName) {
    const bool anp3 = std::strcmp(version, "ANP3") == 0;
    Bytes b;
    Put(b, version);
    U32(b, 0);
    Name(b, "internal", 24);
    U32(b, 1);
    Name(b, "wave", 24);
    U32(b, 2);
    if (anp3) {
        U32(b, 0);
        U32(b, 1);
    }
    // A compressed head (bone id given) and a name-only right hand.
    Name(b, "Head", 24);
    U32(b, 3);
    U32(b, 1);
    U32(b, 5);
    for (std::int16_t v : {1, 2, 3, 4, 5}) I16(b, v);
    Name(b, boneName, 24);
    U32(b, static_cast<std::uint32_t>(frameType));
    U32(b, 1);
    U32(b, static_cast<std::uint32_t>(boneId));
    if (frameType == 0) {
        F32(b, 0.f), F32(b, 0.f), F32(b, 0.25f), F32(b, 1.f), F32(b, 1.f);
    } else {
        for (int i = 0; i < 8; ++i) I16(b, static_cast<std::int16_t>(i));
    }
    return b;
}

void TestAnp23() {
    for (const char* version : {"ANP2", "ANP3"}) {
        IfpConvert::Result r;
        CHECK(IfpConvert::ToEngineAnp3(MakeAnp(version, 0, -1, "R Hand"), "blk", r));
        std::string block;
        std::vector<Anim> anims;
        CHECK(ParseAnp3(r.anp3, block, anims));
        if (anims.size() != 1) {
            CHECK(anims.size() == 1);
            continue;
        }
        CHECK(r.animNames == std::vector<std::string>{"wave"});
        const Anim& a = anims[0];
        CHECK(a.seqs.size() == 32);
        const Seq* head = FindBone(a, 5);
        CHECK(head && head->type == 3 && head->frames == 1 && R16(head->data, 0) == 1 && R16(head->data, 8) == 5);
        const Seq* hand = FindBone(a, 24);  // bone id resolved from "R Hand"
        CHECK(hand && hand->name == "R Hand" && hand->type == 3 && R16(hand->data, 4) == -1024 &&
              R16(hand->data, 8) == 60);
    }
    // A compressed root frame copied as is.
    IfpConvert::Result r;
    CHECK(IfpConvert::ToEngineAnp3(MakeAnp("ANP3", 4, 0, "Root"), "blk", r));
    std::string block;
    std::vector<Anim> anims;
    CHECK(ParseAnp3(r.anp3, block, anims) && anims.size() == 1);
    if (!anims.empty()) {
        const Seq* root = FindBone(anims[0], 0);
        CHECK(root && root->type == 4 && root->name == "Normal" && R16(root->data, 14) == 7);
    }
}

void TestEmptyAnimations() {
    // The shape of the resource_tests fixture: two animations without sequences.
    Bytes b;
    Put(b, "ANP3");
    U32(b, 100);
    Name(b, "customblk", 24);
    U32(b, 2);
    for (const char* n : {"wave", "dance"}) {
        Name(b, n, 24);
        U32(b, 0);
        U32(b, 0);
        U32(b, 0);
    }
    IfpConvert::Result r;
    CHECK(IfpConvert::ToEngineAnp3(b, "x", r));
    CHECK((r.animNames == std::vector<std::string>{"wave", "dance"}));
    std::string block;
    std::vector<Anim> anims;
    CHECK(ParseAnp3(r.anp3, block, anims) && anims.size() == 2 && anims[1].seqs.size() == 32);
}

void TestRejects() {
    IfpConvert::Result r;
    Bytes good = MakeAnp("ANP3", 0, -1, "R Hand");
    for (std::size_t cut = 0; cut < good.size(); ++cut) {
        Bytes part(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(cut));
        CHECK(!IfpConvert::ToEngineAnp3(part, "x", r));
    }
    Bytes bad = good;
    std::memcpy(bad.data(), "ANPX", 4);
    CHECK(!IfpConvert::ToEngineAnp3(bad, "x", r));
    CHECK(!IfpConvert::ToEngineAnp3(MakeAnp("ANP3", 9, -1, "R Hand"), "x", r));  // unknown frame type
    Bytes huge = good;
    huge[32] = 0xFF, huge[33] = 0xFF, huge[34] = 0xFF, huge[35] = 0x7F;  // 2^31-1 animations
    CHECK(!IfpConvert::ToEngineAnp3(huge, "x", r));
}

}  // namespace

int main() {
    TestAnpk();
    TestAnp23();
    TestEmptyAnimations();
    TestRejects();
    if (g_failures) {
        std::fprintf(stderr, "%d failure(s)\n", g_failures);
        return 1;
    }
    std::puts("ifp_convert_tests: all passed");
    return 0;
}
