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

}  // namespace strings
}  // namespace troll
