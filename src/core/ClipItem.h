#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace copyp {

enum class ClipKind : uint8_t {
    Text  = 0,
    Image = 1,
    Files = 2,
};

struct ClipItem {
    uint64_t      id        = 0;
    ClipKind      kind      = ClipKind::Text;
    uint64_t      timestamp = 0;   // Unix milliseconds
    std::wstring  preview;         // first ~200 wchars for the list
    std::string   payload;         // full content (UTF-8 for text, raw bytes otherwise)
    std::wstring  source_app;      // exe filename of the originating process
    std::vector<uint32_t> tags;    // user-assigned TagStore ids
};

}  // namespace copyp
