#pragma once

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace copyp {

struct Tag {
    uint32_t     id    = 0;
    std::wstring name;
    // 0 = no custom color (use theme default). Otherwise 0xRRGGBB. The high
    // byte is reserved as a "set" sentinel so we can distinguish "user picked
    // black" from "no color" — set bit 0x01000000 when a color is assigned.
    uint32_t     color = 0;
};

// User-defined labels assignable to clip items. Persisted as a flat
// key=value file (`tags.ini`); IDs are monotonically allocated and never
// reused, so deleted tags can be removed from items by id without aliasing.
class TagStore {
public:
    void Load(const std::filesystem::path& path);

    std::vector<Tag> All() const;
    bool             Get(uint32_t id, Tag& out) const;

    uint32_t Add(std::wstring name);
    bool     Rename(uint32_t id, std::wstring name);
    bool     Remove(uint32_t id);
    // color uses the same encoding as Tag::color (0 to clear, otherwise
    // 0x01000000 | 0xRRGGBB).
    bool     SetColor(uint32_t id, uint32_t color);

private:
    void SaveLocked() const;

    mutable std::mutex    mu_;
    std::filesystem::path path_;
    std::vector<Tag>      tags_;
    uint32_t              next_id_ = 1;
};

}  // namespace copyp
