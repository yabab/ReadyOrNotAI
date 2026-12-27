// Matching the game's names. The engine ignores their case and keeps whichever spelling of a
// name reached it first, which differs from one session to the next ("Door" in one, "door" in
// another), so nothing read from a name is matched by its exact spelling. Engine-free.
#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <string_view>

namespace neoai::names {

inline char Lower(char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }
inline bool SameLetter(char a, char b) { return Lower(a) == Lower(b); }

inline bool Is(std::string_view name, std::string_view spelt) {
    return std::equal(name.begin(), name.end(), spelt.begin(), spelt.end(), SameLetter);
}

inline bool Starts(std::string_view name, std::string_view prefix) {
    return name.size() >= prefix.size() && Is(name.substr(0, prefix.size()), prefix);
}

// Where `part` last or first stands in `name`; npos when it does not.
inline std::size_t Find(std::string_view name, std::string_view part) {
    const auto found = std::search(name.begin(), name.end(), part.begin(), part.end(), SameLetter);
    if (found == name.end() && !part.empty()) return std::string_view::npos;
    return static_cast<std::size_t>(found - name.begin());
}

inline std::size_t FindLast(std::string_view name, std::string_view part) {
    const auto found = std::find_end(name.begin(), name.end(), part.begin(), part.end(), SameLetter);
    if (found == name.end()) return std::string_view::npos;
    return static_cast<std::size_t>(found - name.begin());
}

inline bool Has(std::string_view name, std::string_view part) { return Find(name, part) != std::string_view::npos; }

// For a table keyed by names.
struct Less {
    using is_transparent = void;
    bool operator()(std::string_view a, std::string_view b) const {
        return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(),
                                            [](char x, char y) { return Lower(x) < Lower(y); });
    }
};

}  // namespace neoai::names
