#pragma once

#include <cstdint>
#include <string>

namespace copyp::tm {

uint64_t NowMs();

// Render a relative time like "now", "17m", "1h", "昨天", "3天前".
std::wstring Relative(uint64_t past_ms, uint64_t now_ms);

// Render a date-bucket label used to group list rows: "今天", "昨天",
// "MM-DD" within the current year, or "YYYY-MM-DD" for older items.
std::wstring DayBucket(uint64_t past_ms, uint64_t now_ms);

}  // namespace copyp::tm
