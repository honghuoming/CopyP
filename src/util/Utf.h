#pragma once

#include <string>
#include <string_view>

namespace copyp::utf {

// UTF-16 (Windows wide) <-> UTF-8 conversion using the Win32 API.
std::string  ToUtf8(std::wstring_view ws);
std::wstring ToUtf16(std::string_view s);

// Case-insensitive substring match (works on full UTF-16; OK for CJK).
bool ContainsICase(std::wstring_view haystack, std::wstring_view needle);

}  // namespace copyp::utf
