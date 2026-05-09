#include "HistoryStore.h"

#include "../util/Time.h"
#include "../util/Utf.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <unordered_set>

namespace copyp {

namespace {

// v1 had a `starred` byte and no tag list; v2 drops `starred` and appends a
// `tag_count + tag_ids[]` tail. Magic bumps by one so old files load through
// the v1 decoder and get rewritten as v2 on the next compaction.
constexpr uint32_t kMagicV1 = 0x434F5050;  // "COPP"
constexpr uint32_t kMagicV2 = 0x434F5051;  // "COPQ"

template <class T>
void WritePOD(std::ofstream& f, const T& v) {
    f.write(reinterpret_cast<const char*>(&v), sizeof(T));
}

template <class T>
bool ReadBuf(const char* p, size_t avail, size_t& cur, T& v) {
    if (cur + sizeof(T) > avail) return false;
    std::memcpy(&v, p + cur, sizeof(T));
    cur += sizeof(T);
    return true;
}

void Serialize(std::ofstream& f, const ClipItem& it) {
    auto src_utf8 = utf::ToUtf8(it.source_app);
    if (src_utf8.size() > 255) src_utf8.resize(255);
    uint16_t prev_len = (uint16_t)std::min<size_t>(it.preview.size(), 0xFFFF);
    uint32_t pay_len  = (uint32_t)it.payload.size();
    uint8_t  src_len  = (uint8_t)src_utf8.size();
    uint8_t  tag_cnt  = (uint8_t)std::min<size_t>(it.tags.size(), 0xFF);

    uint32_t record_len = (uint32_t)(
        sizeof(uint64_t) +                                  // id
        1 + sizeof(uint64_t) +                              // kind, ts
        sizeof(uint16_t) + (size_t)prev_len * sizeof(wchar_t) +
        sizeof(uint32_t) + pay_len +
        sizeof(uint8_t)  + src_len +
        sizeof(uint8_t)  + (size_t)tag_cnt * sizeof(uint32_t));

    WritePOD(f, record_len);
    WritePOD(f, it.id);
    uint8_t k = (uint8_t)it.kind; WritePOD(f, k);
    WritePOD(f, it.timestamp);
    WritePOD(f, prev_len);
    if (prev_len) f.write(reinterpret_cast<const char*>(it.preview.data()),
                          (std::streamsize)prev_len * sizeof(wchar_t));
    WritePOD(f, pay_len);
    if (pay_len)  f.write(it.payload.data(), pay_len);
    WritePOD(f, src_len);
    if (src_len)  f.write(src_utf8.data(), src_len);
    WritePOD(f, tag_cnt);
    for (uint8_t i = 0; i < tag_cnt; ++i) {
        uint32_t tid = it.tags[i];
        WritePOD(f, tid);
    }
}

bool DecodeRecordV2(const char* p, size_t len, ClipItem& it) {
    size_t cur = 0;
    if (!ReadBuf(p, len, cur, it.id)) return false;
    uint8_t k; if (!ReadBuf(p, len, cur, k)) return false;
    it.kind = (ClipKind)k;
    if (!ReadBuf(p, len, cur, it.timestamp)) return false;
    uint16_t prev_len; if (!ReadBuf(p, len, cur, prev_len)) return false;
    if (cur + (size_t)prev_len * sizeof(wchar_t) > len) return false;
    it.preview.assign(reinterpret_cast<const wchar_t*>(p + cur), prev_len);
    cur += (size_t)prev_len * sizeof(wchar_t);
    uint32_t pay_len; if (!ReadBuf(p, len, cur, pay_len)) return false;
    if (cur + pay_len > len) return false;
    it.payload.assign(p + cur, pay_len);
    cur += pay_len;
    uint8_t src_len; if (!ReadBuf(p, len, cur, src_len)) return false;
    if (cur + src_len > len) return false;
    std::string src_utf8(p + cur, src_len);
    it.source_app = utf::ToUtf16(src_utf8);
    cur += src_len;
    uint8_t tag_cnt; if (!ReadBuf(p, len, cur, tag_cnt)) return false;
    it.tags.clear();
    it.tags.reserve(tag_cnt);
    for (uint8_t i = 0; i < tag_cnt; ++i) {
        uint32_t tid; if (!ReadBuf(p, len, cur, tid)) return false;
        it.tags.push_back(tid);
    }
    return true;
}

// Legacy v1: id, kind, ts, starred, prev_len + chars, pay_len + bytes,
// src_len + bytes. We discard the starred bit since the feature was removed.
bool DecodeRecordV1(const char* p, size_t len, ClipItem& it) {
    size_t cur = 0;
    if (!ReadBuf(p, len, cur, it.id)) return false;
    uint8_t k; if (!ReadBuf(p, len, cur, k)) return false;
    it.kind = (ClipKind)k;
    if (!ReadBuf(p, len, cur, it.timestamp)) return false;
    uint8_t st; if (!ReadBuf(p, len, cur, st)) return false;
    (void)st;
    uint16_t prev_len; if (!ReadBuf(p, len, cur, prev_len)) return false;
    if (cur + (size_t)prev_len * sizeof(wchar_t) > len) return false;
    it.preview.assign(reinterpret_cast<const wchar_t*>(p + cur), prev_len);
    cur += (size_t)prev_len * sizeof(wchar_t);
    uint32_t pay_len; if (!ReadBuf(p, len, cur, pay_len)) return false;
    if (cur + pay_len > len) return false;
    it.payload.assign(p + cur, pay_len);
    cur += pay_len;
    uint8_t src_len; if (!ReadBuf(p, len, cur, src_len)) return false;
    if (cur + src_len > len) return false;
    std::string src_utf8(p + cur, src_len);
    it.source_app = utf::ToUtf16(src_utf8);
    return true;
}

}  // namespace

HistoryStore::HistoryStore(Settings* settings) : settings_(settings) {
    writer_ = std::thread([this] { WriterLoop(); });
}

HistoryStore::~HistoryStore() {
    stop_.store(true);
    wcv_.notify_all();
    if (writer_.joinable()) writer_.join();
}

void HistoryStore::Load() {
    std::ifstream f(settings_->history_path, std::ios::binary);
    if (!f) return;
    std::vector<char> buf((std::istreambuf_iterator<char>(f)),
                           std::istreambuf_iterator<char>());
    if (buf.size() < sizeof(uint32_t)) return;
    uint32_t magic = 0;
    std::memcpy(&magic, buf.data(), sizeof(magic));
    bool legacy = false;
    if (magic == kMagicV1) legacy = true;
    else if (magic != kMagicV2) return;

    std::lock_guard lk(mu_);
    items_.clear();
    size_t off = sizeof(uint32_t);
    while (off + sizeof(uint32_t) <= buf.size()) {
        uint32_t rec_len = 0;
        std::memcpy(&rec_len, buf.data() + off, sizeof(rec_len));
        off += sizeof(rec_len);
        if (rec_len == 0 || off + rec_len > buf.size()) break;
        ClipItem it;
        bool ok = legacy ? DecodeRecordV1(buf.data() + off, rec_len, it)
                         : DecodeRecordV2(buf.data() + off, rec_len, it);
        if (ok) {
            if (it.id >= next_id_) next_id_ = it.id + 1;
            items_.push_front(std::move(it));
        }
        off += rec_len;
    }
    // Dedupe by id, keeping the FIRST occurrence in items_ (which corresponds
    // to the LAST record on disk). Tag updates append a new full record with
    // the same id rather than rewriting the file, so an item id can legitimately
    // appear multiple times — only the latest matters.
    {
        std::unordered_set<uint64_t> seen;
        for (auto it = items_.begin(); it != items_.end(); ) {
            if (seen.insert(it->id).second) ++it;
            else it = items_.erase(it);
        }
    }
    // Intentionally NOT calling EnforceLimit() here. Loading is full-fidelity
    // from disk; trimming only happens when new items are added in this
    // session. Otherwise a small max_history would silently truncate the disk
    // log on the next tag-driven RewriteAll.
    if (legacy) {
        // Rewrite under v2 magic so the next launch reads the modern decoder.
        want_compact_.store(true);
        wcv_.notify_one();
    }
}

uint64_t HistoryStore::Add(ClipKind kind,
                           std::string payload,
                           std::wstring preview,
                           std::wstring source_app) {
    {
        std::lock_guard lk(mu_);
        if (!items_.empty()
            && items_.front().kind == kind
            && items_.front().payload == payload) {
            items_.front().timestamp = tm::NowMs();
            return 0;
        }
        ClipItem it;
        it.id         = next_id_++;
        it.kind       = kind;
        it.timestamp  = tm::NowMs();
        it.preview    = std::move(preview);
        it.payload    = std::move(payload);
        it.source_app = std::move(source_app);
        items_.push_front(it);
        EnforceLimit();
        EnqueueAppend(it);
        NotifyChanged();
        return it.id;
    }
}

std::vector<ClipItem> HistoryStore::Snapshot(uint32_t tag_filter,
                                             std::wstring_view query) const {
    std::lock_guard lk(mu_);
    std::vector<ClipItem> out;
    out.reserve(items_.size());
    for (const auto& it : items_) {
        if (tag_filter != 0) {
            bool has = false;
            for (uint32_t t : it.tags) if (t == tag_filter) { has = true; break; }
            if (!has) continue;
        }
        if (!query.empty() && !utf::ContainsICase(it.preview, query)) continue;
        out.push_back(it);
    }
    return out;
}

void HistoryStore::Remove(uint64_t id) {
    {
        std::lock_guard lk(mu_);
        for (auto it = items_.begin(); it != items_.end(); ++it) {
            if (it->id == id) { items_.erase(it); break; }
        }
    }
    want_compact_.store(true);
    wcv_.notify_one();
    NotifyChanged();
}

void HistoryStore::Clear() {
    {
        std::lock_guard lk(mu_);
        items_.clear();
    }
    want_compact_.store(true);
    wcv_.notify_one();
    NotifyChanged();
}

void HistoryStore::AssignTag(uint64_t item_id, uint32_t tag_id) {
    if (tag_id == 0) return;
    bool changed = false;
    ClipItem updated;
    {
        std::lock_guard lk(mu_);
        for (auto& it : items_) {
            if (it.id != item_id) continue;
            bool has = false;
            for (uint32_t t : it.tags) if (t == tag_id) { has = true; break; }
            if (!has) {
                it.tags.push_back(tag_id);
                changed = true;
                updated = it;
            }
            break;
        }
    }
    if (changed) {
        // Append the updated record rather than triggering RewriteAll. Load
        // dedupes by id keeping the latest on-disk record. This avoids ever
        // truncating the disk log to a smaller in-memory snapshot.
        EnqueueAppend(updated);
        NotifyChanged();
    }
}

void HistoryStore::UnassignTag(uint64_t item_id, uint32_t tag_id) {
    bool changed = false;
    ClipItem updated;
    {
        std::lock_guard lk(mu_);
        for (auto& it : items_) {
            if (it.id != item_id) continue;
            auto before = it.tags.size();
            it.tags.erase(std::remove(it.tags.begin(), it.tags.end(), tag_id),
                          it.tags.end());
            if (it.tags.size() != before) {
                changed = true;
                updated = it;
            }
            break;
        }
    }
    if (changed) {
        EnqueueAppend(updated);
        NotifyChanged();
    }
}

void HistoryStore::RemoveTagFromAll(uint32_t tag_id) {
    std::vector<ClipItem> updates;
    {
        std::lock_guard lk(mu_);
        for (auto& it : items_) {
            auto before = it.tags.size();
            it.tags.erase(std::remove(it.tags.begin(), it.tags.end(), tag_id),
                          it.tags.end());
            if (it.tags.size() != before) updates.push_back(it);
        }
    }
    if (!updates.empty()) {
        for (auto& u : updates) EnqueueAppend(u);
        NotifyChanged();
    }
}

void HistoryStore::PruneByAge() {
    if (settings_->retention_days == 0) return;
    const uint64_t now    = tm::NowMs();
    const uint64_t cutoff = (uint64_t)settings_->retention_days * 24ull * 3600ull * 1000ull;
    bool removed = false;
    {
        std::lock_guard lk(mu_);
        for (auto it = items_.begin(); it != items_.end(); ) {
            // Keep items carrying at least one user tag, regardless of age.
            if (!it->tags.empty()) { ++it; continue; }
            if (now > it->timestamp && (now - it->timestamp) > cutoff) {
                it = items_.erase(it);
                removed = true;
            } else {
                ++it;
            }
        }
    }
    if (removed) {
        want_compact_.store(true);
        wcv_.notify_one();
        NotifyChanged();
    }
}

void HistoryStore::EnforceLimit() {
    if (settings_->max_history == 0) return;
    while (items_.size() > settings_->max_history) {
        // Drop the oldest untagged item; if all carry tags, drop oldest outright.
        auto it = std::find_if(items_.rbegin(), items_.rend(),
                               [](const ClipItem& c) { return c.tags.empty(); });
        if (it != items_.rend()) {
            items_.erase(std::next(it).base());
        } else {
            items_.pop_back();
        }
    }
}

void HistoryStore::NotifyChanged() {
    if (on_change_) on_change_();
}

void HistoryStore::EnqueueAppend(const ClipItem& item) {
    {
        std::lock_guard lk(wmu_);
        write_q_.push(item);
    }
    wcv_.notify_one();
}

void HistoryStore::WriterLoop() {
    while (!stop_.load()) {
        std::queue<ClipItem> local;
        bool do_compact = false;
        {
            std::unique_lock lk(wmu_);
            wcv_.wait(lk, [&] {
                return stop_.load() || !write_q_.empty() || want_compact_.load();
            });
            local.swap(write_q_);
            do_compact = want_compact_.exchange(false);
        }

        if (!local.empty() && !do_compact) {
            // Decide BEFORE opening whether the file is new/empty. Relying on
            // ofstream::tellp() right after opening with ios::app is unreliable
            // on MSVC for freshly-created files (returns -1 until a write
            // happens), which would skip the magic header and make the file
            // unreadable on next launch.
            std::error_code ec;
            const bool needs_magic =
                !std::filesystem::exists(settings_->history_path, ec) ||
                std::filesystem::file_size(settings_->history_path, ec) < sizeof(uint32_t);
            std::ofstream f(settings_->history_path,
                            std::ios::binary | std::ios::app);
            if (f) {
                if (needs_magic) WritePOD(f, kMagicV2);
                while (!local.empty()) {
                    Serialize(f, local.front());
                    local.pop();
                }
            }
        }
        if (do_compact) RewriteAll();
    }
}

void HistoryStore::RewriteAll() {
    auto tmp = settings_->history_path;
    tmp += L".tmp";
    std::vector<ClipItem> snap;
    {
        std::lock_guard lk(mu_);
        snap.assign(items_.rbegin(), items_.rend());  // write oldest-first
    }
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return;
        WritePOD(f, kMagicV2);
        for (const auto& it : snap) Serialize(f, it);
    }
    std::error_code ec;
    std::filesystem::rename(tmp, settings_->history_path, ec);
}

}  // namespace copyp
