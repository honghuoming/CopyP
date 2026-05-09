#include "TagStore.h"

#include "../util/Utf.h"

#include <fstream>

namespace copyp {

namespace {

std::string TrimRight(std::string s) {
    while (!s.empty()) {
        char c = s.back();
        if (c == '\r' || c == '\n' || c == ' ' || c == '\t') s.pop_back();
        else break;
    }
    return s;
}

}  // namespace

void TagStore::Load(const std::filesystem::path& path) {
    std::lock_guard lk(mu_);
    path_ = path;
    tags_.clear();
    next_id_ = 1;
    std::ifstream f(path, std::ios::binary);
    if (!f) return;
    std::string line;
    while (std::getline(f, line)) {
        line = TrimRight(std::move(line));
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        auto key = line.substr(0, eq);
        auto val = line.substr(eq + 1);
        if (key == "next_id") {
            try { next_id_ = (uint32_t)std::stoul(val); } catch (...) {}
        } else if (key.compare(0, 4, "tag.") == 0) {
            try {
                uint32_t id = (uint32_t)std::stoul(key.substr(4));
                if (!val.empty()) {
                    tags_.push_back({ id, utf::ToUtf16(val), 0 });
                    if (id >= next_id_) next_id_ = id + 1;
                }
            } catch (...) {}
        } else if (key.compare(0, 6, "color.") == 0) {
            try {
                uint32_t id = (uint32_t)std::stoul(key.substr(6));
                uint32_t c  = (uint32_t)std::stoul(val, nullptr, 0);
                for (auto& t : tags_) if (t.id == id) { t.color = c; break; }
            } catch (...) {}
        }
    }
}

void TagStore::SaveLocked() const {
    if (path_.empty()) return;
    std::ofstream f(path_, std::ios::binary | std::ios::trunc);
    if (!f) return;
    f << "next_id=" << next_id_ << "\n";
    for (const auto& t : tags_) {
        f << "tag." << t.id << "=" << utf::ToUtf8(t.name) << "\n";
        if (t.color) f << "color." << t.id << "=" << t.color << "\n";
    }
}

std::vector<Tag> TagStore::All() const {
    std::lock_guard lk(mu_);
    return tags_;
}

bool TagStore::Get(uint32_t id, Tag& out) const {
    std::lock_guard lk(mu_);
    for (const auto& t : tags_) if (t.id == id) { out = t; return true; }
    return false;
}

uint32_t TagStore::Add(std::wstring name) {
    std::lock_guard lk(mu_);
    uint32_t id = next_id_++;
    tags_.push_back({ id, std::move(name), 0 });
    SaveLocked();
    return id;
}

bool TagStore::Rename(uint32_t id, std::wstring name) {
    std::lock_guard lk(mu_);
    for (auto& t : tags_) if (t.id == id) {
        t.name = std::move(name);
        SaveLocked();
        return true;
    }
    return false;
}

bool TagStore::Remove(uint32_t id) {
    std::lock_guard lk(mu_);
    for (auto it = tags_.begin(); it != tags_.end(); ++it) {
        if (it->id == id) {
            tags_.erase(it);
            SaveLocked();
            return true;
        }
    }
    return false;
}

bool TagStore::SetColor(uint32_t id, uint32_t color) {
    std::lock_guard lk(mu_);
    for (auto& t : tags_) if (t.id == id) {
        t.color = color;
        SaveLocked();
        return true;
    }
    return false;
}

}  // namespace copyp
