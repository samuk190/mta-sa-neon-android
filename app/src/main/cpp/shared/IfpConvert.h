#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

// Custom IFP files (engineLoadIFP) rewritten into the one layout libGTASA's
// CAnimManager::LoadAnimFile is known to read: ANP3, every key frame compressed.
//
// Desktop MTA never hands an IFP to GTA's loader. CClientIFP (CClientIFP.cpp:42-1152) reads ANPK (IFP v1, GTA III/VC),
// ANP2 and ANP3 itself, resolves bone ids from bone names, compresses every key frame and fills the 32 ped bones a
// file leaves out with a one-frame rest pose. This port does the same work on the bytes and writes the result as an
// ANP3 block, so ANPK and ANP2 files that the desktop accepts load on the phone too and play the same way.
namespace IfpConvert {

struct Result {
    std::vector<std::uint8_t> anp3;        // ANP3 file for CAnimManager::LoadAnimFile
    std::vector<std::string> animNames;    // animation names, in file order
};

// Mirrors CClientIFP::Load / ReadIFPByVersion. False when the bytes are not an IFP the desktop reads
// (unknown version, unknown frame type, or data that ends early). `blockName` is written into the ANP3 header.
bool ToEngineAnp3(std::span<const std::uint8_t> ifp, const std::string& blockName, Result& out);

}  // namespace IfpConvert
