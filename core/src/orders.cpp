#include "neoai/orders.h"

#include "neoai/names.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <set>

namespace neoai::orders {
namespace {

struct Named {
    const char* name;
    int code;
};

constexpr int kF1 = 0x70, kF24 = 0x87, kNumPad0 = 0x60;
constexpr Named kKeys[] = {{"Insert", 0x2D}, {"Delete", 0x2E},   {"Home", 0x24},  {"End", 0x23},
                           {"PageUp", 0x21}, {"PageDown", 0x22}, {"Pause", 0x13}, {"ScrollLock", 0x91}};

// The game's key names that are not a letter or F1..F12.
constexpr Named kGameKeys[] = {
    {"Zero", '0'},          {"One", '1'},           {"Two", '2'},          {"Three", '3'},
    {"Four", '4'},          {"Five", '5'},          {"Six", '6'},          {"Seven", '7'},
    {"Eight", '8'},         {"Nine", '9'},          {"NumPadZero", 0x60},  {"NumPadOne", 0x61},
    {"NumPadTwo", 0x62},    {"NumPadThree", 0x63},  {"NumPadFour", 0x64},  {"NumPadFive", 0x65},
    {"NumPadSix", 0x66},    {"NumPadSeven", 0x67},  {"NumPadEight", 0x68}, {"NumPadNine", 0x69},
    {"Multiply", 0x6A},     {"Add", 0x6B},          {"Subtract", 0x6D},    {"Decimal", 0x6E},
    {"Divide", 0x6F},       {"BackSpace", 0x08},    {"Tab", 0x09},         {"Enter", 0x0D},
    {"Pause", 0x13},        {"CapsLock", 0x14},     {"SpaceBar", 0x20},    {"PageUp", 0x21},
    {"PageDown", 0x22},     {"End", 0x23},          {"Home", 0x24},        {"Left", 0x25},
    {"Up", 0x26},           {"Right", 0x27},        {"Down", 0x28},        {"Insert", 0x2D},
    {"Delete", 0x2E},       {"NumLock", 0x90},      {"ScrollLock", 0x91},  {"LeftShift", 0xA0},
    {"RightShift", 0xA1},   {"LeftControl", 0xA2},  {"RightControl", 0xA3}, {"LeftAlt", 0xA4},
    {"RightAlt", 0xA5},     {"Semicolon", 0xBA},    {"Equals", 0xBB},      {"Comma", 0xBC},
    {"Hyphen", 0xBD},       {"Period", 0xBE},       {"Slash", 0xBF},       {"Tilde", 0xC0},
    {"LeftBracket", 0xDB},  {"Backslash", 0xDC},    {"RightBracket", 0xDD}, {"Apostrophe", 0xDE},
    {"LeftMouseButton", 0x01},   {"RightMouseButton", 0x02},   {"MiddleMouseButton", 0x04},
    {"ThumbMouseButton", 0x05},  {"ThumbMouseButton2", 0x06}};

std::string Lower(const std::string& text) {
    std::string out = text;
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool Digits(const std::string& text) {
    return !text.empty() && std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isdigit(c); });
}

void Types(const std::vector<Entry>& page, std::set<int>& out) {
    for (const Entry& entry : page) {
        if (entry.Menu()) Types(entry.subs, out);
        else if (entry.type != command::kNone) out.insert(entry.type);
    }
}

bool Holds(const Entry& entry, int type) {
    if (!entry.Menu()) return entry.type == type;
    return std::any_of(entry.subs.begin(), entry.subs.end(), [type](const Entry& sub) { return Holds(sub, type); });
}

// Whether the team page already says this.
bool Said(const Entry& leaf, const std::set<int>& team) {
    if (leaf.type == command::kNone) return false;
    if (team.count(leaf.type)) return true;
    return leaf.type == command::kSearchIndividual &&
           (team.count(command::kSearchRoom) || team.count(command::kSearchAndSecure));
}

// `entry` without what the team page already says; false when nothing is left of it.
bool Reduce(const Entry& entry, const std::set<int>& team, Entry& out) {
    out = entry;
    if (!entry.Menu()) return !Said(entry, team);
    out.subs.clear();
    for (const Entry& sub : entry.subs) {
        Entry reduced;
        if (Reduce(sub, team, reduced)) out.subs.push_back(std::move(reduced));
    }
    return out.Menu();
}

Entry* SameMenu(std::vector<Entry>& page, const std::string& label) {
    for (Entry& entry : page) {
        if (entry.Menu() && entry.label == label) return &entry;
    }
    return nullptr;
}

}  // namespace

int KeyCode(const std::string& name) {
    const std::string lower = Lower(name);
    if (Digits(lower) || lower.rfind("0x", 0) == 0) {
        const long code = std::strtol(lower.c_str(), nullptr, 0);
        return code > 0 && code < 256 ? static_cast<int>(code) : 0;
    }
    if (lower.size() >= 2 && lower[0] == 'f' && Digits(lower.substr(1))) {
        const int number = std::atoi(lower.c_str() + 1);
        return number >= 1 && number <= 24 ? kF1 + number - 1 : 0;
    }
    if (lower.size() == 7 && lower.rfind("numpad", 0) == 0 && std::isdigit(static_cast<unsigned char>(lower[6]))) {
        return kNumPad0 + (lower[6] - '0');
    }
    for (const Named& key : kKeys) {
        if (lower == Lower(key.name)) return key.code;
    }
    return 0;
}

std::string KeyName(int code) {
    if (code >= kF1 && code <= kF24) return "F" + std::to_string(code - kF1 + 1);
    if (code >= kNumPad0 && code <= kNumPad0 + 9) return "NumPad" + std::to_string(code - kNumPad0);
    for (const Named& key : kKeys) {
        if (key.code == code) return key.name;
    }
    return "key " + std::to_string(code);
}

int GameKeyCode(const std::string& name) {
    if (name.size() == 1) {
        const int letter = std::toupper(static_cast<unsigned char>(name[0]));
        if (letter >= 'A' && letter <= 'Z') return letter;
    }
    if (name.size() >= 2 && (name[0] == 'F' || name[0] == 'f') && Digits(name.substr(1))) {
        const int number = std::atoi(name.c_str() + 1);
        return number >= 1 && number <= 12 ? kF1 + number - 1 : 0;
    }
    for (const Named& key : kGameKeys) {
        if (names::Is(name, key.name)) return key.code;
    }
    return 0;
}

std::string GameKeyName(int code) {
    if (code >= 'A' && code <= 'Z') return std::string(1, static_cast<char>(code));
    if (code >= kF1 && code < kF1 + 12) return "F" + std::to_string(code - kF1 + 1);
    for (const Named& key : kGameKeys) {
        if (key.code == code) return key.name;
    }
    return "";
}

int CodenameIndex(int squadPosition, bool red) {
    if (squadPosition < 0 || squadPosition > 3) return -1;
    return (red ? 0 : 2) + squadPosition % 2;
}

const char* MemberName(int member) {
    static const char* const names[] = {"Alpha", "Bravo", "Charlie", "Delta"};
    return member >= 0 && member < 4 ? names[member] : nullptr;
}

void Codenames::Look(const std::vector<Living>& squad) {
    // Whole: nobody seen before is missing, so the game's places still say who is who.
    bool whole = true;
    for (const auto& [officer, member] : known_) {
        whole = whole && std::any_of(squad.begin(), squad.end(),
                                     [&, who = officer](const Living& one) { return one.officer == who; });
    }
    bool more = false;
    for (const Living& one : squad) {
        const int member = CodenameIndex(one.position, one.red);
        if (member < 0 || Of(one.officer) >= 0) continue;
        known_.emplace_back(one.officer, member);
        more = true;
    }
    // The squad is still coming in: the places of those already in it may have moved.
    if (!whole || !more) return;
    for (auto& [officer, member] : known_) {
        for (const Living& one : squad) {
            const int now = CodenameIndex(one.position, one.red);
            if (one.officer == officer && now >= 0) member = now;
        }
    }
}

int Codenames::Of(const void* officer) const {
    for (const auto& [who, member] : known_) {
        if (who == officer) return member;
    }
    return -1;
}

void Codenames::Forget(const void* officer) {
    known_.erase(std::remove_if(known_.begin(), known_.end(), [&](const auto& one) { return one.first == officer; }),
                 known_.end());
}

std::string WithCodename(const std::string& text, int member) {
    // The list keeps what it is given in capitals, so the codename is written that way and
    // known again in any: taken for part of the name, it would be added to on every look.
    const auto head = [](int at) {
        std::string word = MemberName(at);
        for (char& c : word) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        return word + ": ";
    };
    std::string name = text;
    for (bool found = true; found;) {
        found = false;
        for (int at = 0; at < 4; ++at) {
            const std::string there = head(at);
            if (name.size() < there.size() || Lower(name.substr(0, there.size())) != Lower(there)) continue;
            name.erase(0, there.size());
            found = true;
        }
    }
    return MemberName(member) && !name.empty() ? head(member) + name : name;
}

bool PlaceOfCommand(int type, Place& place) {
    // ESwatCommand: SwapWithAlpha.. 0x4F, the same on the other side 0x53, MoveToAlpha.. 0x57.
    if (type < 0x4F || type > 0x5A) return false;
    place.position = (type - 0x4F) % 4;
    place.mirrored = type >= 0x53;
    return true;
}

std::string NameThePlace(const std::string& text, int position, int occupant) {
    const char* word = MemberName(position);
    if (!word) return text;
    const char* holder = MemberName(occupant);
    const std::string named = std::to_string(position + 1) + ". " + (holder ? holder : "Open");
    const std::string lower = Lower(text);
    std::size_t at = std::string::npos, length = 0;
    // The game's parentheses go with what they hold.
    for (const std::string& part : {"(" + Lower(word) + ")", std::string("(open)"), Lower(word)}) {
        at = lower.find(part);
        length = part.size();
        if (at != std::string::npos) break;
    }
    // A translation that does not spell the codename keeps its words.
    if (at == std::string::npos) return text + " " + named;
    // A number the game put before it is ours to write.
    std::size_t start = at;
    if (start >= 3 && text.compare(start - 2, 2, ". ") == 0) {
        std::size_t digit = start - 2;
        while (digit > 0 && std::isdigit(static_cast<unsigned char>(text[digit - 1]))) --digit;
        if (digit < start - 2) start = digit;
    }
    return text.substr(0, start) + named + text.substr(at + length);
}

std::string MemberTitle(int member, const std::string& name) {
    const char* codename = MemberName(member);
    if (!codename) return name;
    return name.empty() ? std::string(codename) : codename + (": " + name);
}

std::string CodenameLine(int member) {
    const char* codename = MemberName(member);
    return codename ? std::string("[CALL]SwapPosition") + codename : std::string();
}

bool NamesTeam(const std::string& key) {
    return key.rfind("[CALL]Prefix", 0) == 0;
}

int CodenameStart(const std::string& path, int member) {
    // Where the last word starts in each take, read off spectrograms and checked with a
    // speech recogniser, which hears only the codename in what is left. Takes 0..2, then
    // the "S" takes 0..2.
    constexpr int kStarts[4][6] = {{450, 400, 895, 490, 370, 845},
                                   {470, 440, 910, 460, 460, 910},
                                   {470, 430, 920, 470, 440, 840},
                                   {490, 440, 900, 440, 470, 930}};
    const char* codename = MemberName(member);
    if (!codename) return -1;
    const std::string lower = Lower(path);
    if (lower.find("swatjudge") == std::string::npos) return -1;
    const std::string stem = "swapposition" + Lower(codename);
    std::size_t at = lower.find(stem);
    if (at == std::string::npos) return -1;
    at += stem.size();
    const bool other = at < lower.size() && lower[at] == 's';
    if (other) ++at;
    if (at + 2 >= lower.size() || lower[at] != '_' || lower[at + 1] < '0' || lower[at + 1] > '2' ||
        lower[at + 2] != '.') {
        return -1;
    }
    return kStarts[member][(other ? 3 : 0) + (lower[at + 1] - '0')];
}

std::vector<std::uint8_t> WavFrom(const std::uint8_t* pcm, std::size_t size, int rate, int channels, int startMs,
                                  int fadeMs) {
    std::vector<std::uint8_t> out;
    if (!pcm || rate <= 0 || channels <= 0 || channels > 8 || startMs < 0 || fadeMs < 0) return out;
    const std::size_t frame = 2 * static_cast<std::size_t>(channels);
    const std::size_t skip = static_cast<std::size_t>(static_cast<long long>(rate) * startMs / 1000) * frame;
    if (skip >= size) return out;
    const std::size_t data = (size - skip) / frame * frame;
    if (!data) return out;
    const auto text = [&](const char* four) { out.insert(out.end(), four, four + 4); };
    const auto number = [&](std::size_t value, int bytes) {
        for (int i = 0; i < bytes; ++i) out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
    };
    out.reserve(44 + data);
    text("RIFF");
    number(36 + data, 4);
    text("WAVE");
    text("fmt ");
    number(16, 4);
    number(1, 2);  // PCM
    number(static_cast<std::size_t>(channels), 2);
    number(static_cast<std::size_t>(rate), 4);
    number(static_cast<std::size_t>(rate) * frame, 4);
    number(frame, 2);
    number(16, 2);
    text("data");
    number(data, 4);
    out.insert(out.end(), pcm + skip, pcm + skip + data);
    const std::size_t fade =
        std::min(static_cast<std::size_t>(static_cast<long long>(rate) * fadeMs / 1000), data / frame);
    for (std::size_t i = 0; i < fade * channels; ++i) {
        std::uint8_t* at = &out[44 + 2 * i];
        const auto sample = static_cast<std::int16_t>(at[0] | at[1] << 8);
        const auto faded = static_cast<std::int16_t>(static_cast<long long>(sample) *
                                                     static_cast<long long>(i / channels) /
                                                     static_cast<long long>(fade));
        at[0] = static_cast<std::uint8_t>(faded);
        at[1] = static_cast<std::uint8_t>(faded >> 8);
    }
    return out;
}

bool ParseColour(const std::string& hex, std::array<float, 3>& linear) {
    const std::size_t from = !hex.empty() && hex[0] == '#' ? 1 : 0;
    if (hex.size() - from != 6 || hex.find_first_not_of("0123456789abcdefABCDEF", from) != std::string::npos) {
        return false;
    }
    for (std::size_t i = 0; i < 3; ++i) {
        const float shown = static_cast<float>(std::stoi(hex.substr(from + 2 * i, 2), nullptr, 16)) / 255.0f;
        linear[i] = shown <= 0.04045f ? shown / 12.92f : std::pow((shown + 0.055f) / 1.055f, 2.4f);
    }
    return true;
}

std::vector<Entry> MemberMenu(const std::vector<Entry>& team, const std::vector<Entry>& own, const Entry* equip) {
    std::vector<Entry> page = team;
    std::set<int> said;
    Types(page, said);

    const Entry* taken = nullptr;
    for (const Entry& entry : own) {
        if (!entry.Menu() || !Holds(entry, command::kMoveHereIndividual)) continue;
        for (Entry& line : page) {
            if (line.Menu() || line.type != command::kMoveTo) continue;
            Entry reduced;
            if (Reduce(entry, said, reduced)) {
                line = std::move(reduced);
                taken = &entry;
            }
            break;
        }
        break;
    }

    for (const Entry& entry : own) {
        Entry reduced;
        if (&entry == taken || !Reduce(entry, said, reduced)) continue;
        if (Entry* menu = reduced.Menu() ? SameMenu(page, reduced.label) : nullptr) {
            for (Entry& sub : reduced.subs) menu->subs.push_back(std::move(sub));
        } else {
            page.push_back(std::move(reduced));
        }
    }
    if (equip && equip->Menu()) page.push_back(*equip);
    return page;
}

std::vector<Entry> Paginate(std::vector<Entry> page, const Entry& more, int limit) {
    if (limit < 2) return page;
    for (Entry& entry : page) {
        if (entry.Menu()) entry.subs = Paginate(std::move(entry.subs), more, limit);
    }
    if (static_cast<int>(page.size()) <= limit) return page;
    Entry rest = more;
    rest.subs.assign(page.begin() + (limit - 1), page.end());
    rest.subs = Paginate(std::move(rest.subs), more, limit);
    page.resize(limit - 1);
    page.push_back(std::move(rest));
    return page;
}

}  // namespace neoai::orders
