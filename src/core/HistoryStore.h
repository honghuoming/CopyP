#pragma once

#include "ClipItem.h"
#include "Settings.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <queue>
#include <string_view>
#include <thread>
#include <vector>

namespace copyp {

// In-memory deque of recent clipboard items, persisted via append-only log.
// Thread-safe: mutates happen under a mutex; disk writes run on a background
// thread fed by a queue.
class HistoryStore {
public:
    using ChangeCallback = std::function<void()>;

    explicit HistoryStore(Settings* settings);
    ~HistoryStore();

    HistoryStore(const HistoryStore&)            = delete;
    HistoryStore& operator=(const HistoryStore&) = delete;

    // Replay disk log into memory. Call once at startup.
    void Load();

    // Add a new entry. Returns the assigned id, or 0 if it duplicates the
    // most recent item (and was therefore ignored).
    uint64_t Add(ClipKind kind,
                 std::string payload,
                 std::wstring preview,
                 std::wstring source_app);

    // Snapshot the current items, optionally filtered by tag id and substring.
    // tag_filter == 0 means "no filter"; otherwise only items containing that
    // tag id are returned.
    std::vector<ClipItem> Snapshot(uint32_t tag_filter, std::wstring_view query) const;

    void Remove(uint64_t id);
    void Clear();

    // Tag membership.
    void AssignTag(uint64_t item_id, uint32_t tag_id);
    void UnassignTag(uint64_t item_id, uint32_t tag_id);
    void RemoveTagFromAll(uint32_t tag_id);  // call after deleting a tag

    // Drop entries older than retention_days (0 = no-op). Triggers compaction.
    void PruneByAge();

    void SetOnChange(ChangeCallback cb) { on_change_ = std::move(cb); }

private:
    void EnforceLimit();
    void NotifyChanged();

    void WriterLoop();
    void EnqueueAppend(const ClipItem& item);
    void RewriteAll();  // compaction

    Settings* settings_;

    mutable std::mutex     mu_;
    std::deque<ClipItem>   items_;     // newest at front
    uint64_t               next_id_ = 1;

    // Background writer.
    std::thread             writer_;
    std::mutex              wmu_;
    std::condition_variable wcv_;
    std::queue<ClipItem>    write_q_;
    std::atomic<bool>       want_compact_{false};
    std::atomic<bool>       stop_{false};

    ChangeCallback on_change_;
};

}  // namespace copyp
