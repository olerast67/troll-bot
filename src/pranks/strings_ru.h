#pragma once
// Troll Bot — user-facing Russian strings used by the pranks: the short captions drawn
// over the face. UTF-8. Keep captions short: the face overlay buffer holds 47 bytes, and
// Cyrillic takes two bytes per letter.

namespace troll {
namespace strings {

// ---------------------------------------------------------------- face captions
inline constexpr const char* CAP_SERIOUSLY = "ты серьёзно?";
inline constexpr const char* CAP_OOPS      = "упс";
inline constexpr const char* CAP_NOT_ME    = "не я";
inline constexpr const char* CAP_OI        = "ой";
inline constexpr const char* CAP_NOPE      = "неа";
// New Year pack (gift prank). The countdown caption is "до Нового года N дн." / "N ч.",
// composed with CAP_NY_PREFIX + CAP_NY_DAYS / CAP_NY_HOURS (snprintf in gift.cpp).
inline constexpr const char* CAP_NY_PREFIX = "до Нового года ";
inline constexpr const char* CAP_NY_DAYS   = "%ld дн.";
inline constexpr const char* CAP_NY_HOURS  = "%ld ч.";
inline constexpr const char* CAP_NY_TODAY  = "сегодня!";
inline constexpr const char* CAP_NO_GIFTS  = "подарков не будет";

}  // namespace strings
}  // namespace troll
