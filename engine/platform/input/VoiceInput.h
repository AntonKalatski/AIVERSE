// AIVerse InputFlow · voice. Spoken commands become ordinary InputFlow controls.
//
// A platform speech recognizer (OS service, browser, phone) delivers text; this header never records audio. A
// VoiceGrammar matches the final transcript against registered commands with slots ("use {qty:number} {item:text}")
// and VoiceInput injects a one-frame pulse on Control{Device::Voice, commandId, localUser}. Actions, contexts,
// triggers, consumption and rebinding then work exactly as for keys or buttons, and the matched slots stay available
// to presentation code through VoiceInput::last(). Partial results, low confidence, an unavailable microphone and a
// canceled utterance inject nothing. Presentation-only: ECS receives validated Commands built from Actions.
#pragma once

#include "EnhancedInputCore.h"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aiverse::lib::gameplay::enhanced {

// Lower-case ASCII and Cyrillic (UTF-8), ё → е, every non-letter/digit becomes a single space.
inline std::string normalizeSpeech(std::string_view in) {
    std::string out;
    bool space = true;
    auto put = [&](std::string_view s) { out += s; space = false; };
    for (std::size_t i = 0; i < in.size(); ++i) {
        const auto c = static_cast<unsigned char>(in[i]);
        if (c < 0x80) {
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) { out += char(c); space = false; }
            else if (c >= 'A' && c <= 'Z') { out += char(c - 'A' + 'a'); space = false; }
            else if (!space) { out += ' '; space = true; }
            continue;
        }
        if ((c == 0xD0 || c == 0xD1) && i + 1 < in.size()) {
            const auto d = static_cast<unsigned char>(in[i + 1]);
            ++i;
            if (c == 0xD0 && d >= 0x90 && d <= 0x9F) { const char s[2] = {char(0xD0), char(d + 0x20)}; put({s, 2}); }
            else if (c == 0xD0 && d >= 0xA0 && d <= 0xAF) { const char s[2] = {char(0xD1), char(d - 0x20)}; put({s, 2}); }
            else if ((c == 0xD0 && d == 0x81) || (c == 0xD1 && d == 0x91)) put("\xD0\xB5"); // Ё/ё → е
            else if ((c == 0xD0 && d >= 0xB0 && d <= 0xBF) || (c == 0xD1 && d >= 0x80 && d <= 0x8F)) { const char s[2] = {char(c), char(d)}; put({s, 2}); }
            else if (!space) { out += ' '; space = true; }
            continue;
        }
        // Other scripts pass through unchanged (a recognizer for another language keeps its letters).
        std::size_t len = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
        put(in.substr(i, std::min(len, in.size() - i)));
        i += len - 1;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

// "12", "twelve", "двенадцать", "twenty one", "двадцать пять" → value; consumes 1 or 2 words.
inline std::optional<int> speechNumber(const std::vector<std::string>& w, std::size_t at, std::size_t& used) {
    if (at >= w.size()) return std::nullopt;
    const auto& t = w[at];
    if (!t.empty() && t.size() <= 6 && t.find_first_not_of("0123456789") == std::string::npos) { used = 1; return std::stoi(t); }
    static const std::map<std::string, int> small = {
        {"zero",0},{"one",1},{"two",2},{"three",3},{"four",4},{"five",5},{"six",6},{"seven",7},{"eight",8},{"nine",9},{"ten",10},
        {"eleven",11},{"twelve",12},{"thirteen",13},{"fourteen",14},{"fifteen",15},{"sixteen",16},{"seventeen",17},{"eighteen",18},{"nineteen",19},
        {"ноль",0},{"один",1},{"одна",1},{"одно",1},{"два",2},{"две",2},{"три",3},{"четыре",4},{"пять",5},{"шесть",6},{"семь",7},
        {"восемь",8},{"девять",9},{"десять",10},{"одиннадцать",11},{"двенадцать",12},{"тринадцать",13},{"четырнадцать",14},
        {"пятнадцать",15},{"шестнадцать",16},{"семнадцать",17},{"восемнадцать",18},{"девятнадцать",19}};
    static const std::map<std::string, int> tens = {
        {"twenty",20},{"thirty",30},{"forty",40},{"fifty",50},{"sixty",60},{"seventy",70},{"eighty",80},{"ninety",90},
        {"двадцать",20},{"тридцать",30},{"сорок",40},{"пятьдесят",50},{"шестьдесят",60},{"семьдесят",70},{"восемьдесят",80},{"девяносто",90}};
    if (auto s = small.find(t); s != small.end()) { used = 1; return s->second; }
    if (auto d = tens.find(t); d != tens.end()) {
        if (at + 1 < w.size())
            if (auto u = small.find(w[at + 1]); u != small.end() && u->second >= 1 && u->second <= 9) { used = 2; return d->second + u->second; }
        used = 1;
        return d->second;
    }
    return std::nullopt;
}

struct VoiceCommand {
    int id = 0;              // Control code; stable for rebinding, 0..4095
    std::string name;        // e.g. "stock_use"
    std::vector<std::string> patterns; // "use {qty:number} {item:text}", "списать {qty:number} {item:text}"
};
struct VoiceMatch {
    int id = 0;
    std::string name;
    std::map<std::string, std::string> slots; // slot name → normalized text (numbers as decimal digits)
    float value = 1;                          // first number slot, else 1; becomes the control value
};
enum class VoiceStatus : std::uint8_t { Matched, NoMatch, Partial, LowConfidence, Unavailable, Canceled };

class VoiceGrammar {
public:
    // Patterns: literal words and slots {name:number|word|text}; a text slot must be last. Returns false with a
    // message for duplicates, bad IDs or malformed patterns; the grammar is unchanged on failure.
    bool add(VoiceCommand command, std::string* error = nullptr) {
        auto fail = [&](const std::string& why) { if (error) *error = why; return false; };
        if (command.id < 0 || command.id > 4095) return fail("voice command id must be 0..4095");
        if (command.name.empty() || command.patterns.empty()) return fail("voice command needs a name and patterns");
        for (auto& c : commands_)
            if (c.command.id == command.id || c.command.name == command.name) return fail("duplicate voice command " + command.name);
        Compiled compiled{command, {}};
        for (auto& p : command.patterns) {
            std::vector<Token> tokens;
            std::string word;
            for (std::size_t i = 0; i <= p.size(); ++i) {
                if (i == p.size() || p[i] == ' ') {
                    if (!word.empty()) {
                        if (word.front() == '{') {
                            const auto colon = word.find(':');
                            if (word.back() != '}' || colon == std::string::npos) return fail("bad slot " + word);
                            const auto kind = word.substr(colon + 1, word.size() - colon - 2);
                            Token t{Token::Number, word.substr(1, colon - 1)};
                            if (kind == "word") t.kind = Token::Word;
                            else if (kind == "text") t.kind = Token::Text;
                            else if (kind != "number") return fail("slot kind must be number, word or text");
                            if (t.text.empty()) return fail("slot needs a name");
                            tokens.push_back(t);
                        } else {
                            const auto n = normalizeSpeech(word);
                            if (n.empty() || n.find(' ') != std::string::npos) return fail("bad literal " + word);
                            tokens.push_back({Token::Literal, n});
                        }
                    }
                    word.clear();
                } else {
                    word += p[i];
                }
            }
            if (tokens.empty()) return fail("empty pattern");
            for (std::size_t i = 0; i + 1 < tokens.size(); ++i)
                if (tokens[i].kind == Token::Text) return fail("a text slot must be last");
            compiled.patterns.push_back(std::move(tokens));
        }
        commands_.push_back(std::move(compiled));
        return true;
    }
    // First command (registration order) whose pattern matches the whole utterance.
    std::optional<VoiceMatch> match(std::string_view text) const {
        std::vector<std::string> words;
        {
            const auto n = normalizeSpeech(text);
            std::string w;
            for (char c : n + " ") {
                if (c == ' ') { if (!w.empty()) words.push_back(w); w.clear(); }
                else w += c;
            }
        }
        if (words.empty()) return std::nullopt;
        for (auto& c : commands_)
            for (auto& p : c.patterns) {
                VoiceMatch m{c.command.id, c.command.name, {}, 1};
                bool numbered = false;
                std::size_t at = 0;
                bool ok = true;
                for (std::size_t k = 0; k < p.size() && ok; ++k) {
                    const auto& t = p[k];
                    if (t.kind == Token::Literal) ok = at < words.size() && words[at++] == t.text;
                    else if (t.kind == Token::Word) { ok = at < words.size(); if (ok) m.slots[t.text] = words[at++]; }
                    else if (t.kind == Token::Number) {
                        std::size_t used = 0;
                        auto v = speechNumber(words, at, used);
                        ok = v.has_value();
                        if (ok) {
                            m.slots[t.text] = std::to_string(*v);
                            if (!numbered) { m.value = float(*v); numbered = true; }
                            at += used;
                        }
                    } else { // text: the rest, at least one word
                        ok = at < words.size();
                        std::string rest;
                        for (; ok && at < words.size(); ++at) rest += (rest.empty() ? "" : " ") + words[at];
                        if (ok) m.slots[t.text] = rest;
                    }
                }
                if (ok && at == words.size()) return m;
            }
        return std::nullopt;
    }
    const VoiceCommand* command(int id) const {
        for (auto& c : commands_) if (c.command.id == id) return &c.command;
        return nullptr;
    }
    std::vector<VoiceCommand> commands() const {
        std::vector<VoiceCommand> out;
        for (auto& c : commands_) out.push_back(c.command);
        return out;
    }

private:
    struct Token { enum Kind : std::uint8_t { Literal, Number, Word, Text } kind; std::string text; };
    struct Compiled { VoiceCommand command; std::vector<std::vector<Token>> patterns; };
    std::vector<Compiled> commands_;
};

// Bridges recognizer results into one InputFlow. One instance per local user (deviceIndex).
class VoiceInput {
public:
    VoiceInput(InputFlow& input, const VoiceGrammar& grammar, float minConfidence = 0.5f, int localUser = 0)
        : input_(input), grammar_(grammar), minConfidence_(minConfidence), user_(localUser) {}

    // Recognizer callback. Only a final transcript with enough confidence that matches a command reaches InputFlow.
    VoiceStatus heard(std::string_view text, float confidence, bool final) {
        if (!final) return VoiceStatus::Partial;
        if (!(confidence >= minConfidence_)) return VoiceStatus::LowConfidence;
        auto m = grammar_.match(text);
        if (!m) return VoiceStatus::NoMatch;
        input_.addDelta({Device::Voice, m->id, user_}, m->value);
        last_[m->id] = *m;
        return VoiceStatus::Matched;
    }
    // The microphone could not be opened or the user aborted the utterance: nothing reaches InputFlow, and a voice
    // pulse still pending from this user is dropped so no Action fires afterwards.
    VoiceStatus unavailable() { input_.cancelDevices({Device::Voice}, user_); return VoiceStatus::Unavailable; }
    VoiceStatus canceled() { input_.cancelDevices({Device::Voice}, user_); return VoiceStatus::Canceled; }
    // Slots of the latest match of a command, for presentation code handling the Action.
    const VoiceMatch* last(int id) const {
        auto it = last_.find(id);
        return it == last_.end() ? nullptr : &it->second;
    }

private:
    InputFlow& input_;
    const VoiceGrammar& grammar_;
    float minConfidence_;
    int user_;
    std::map<int, VoiceMatch> last_;
};

} // namespace aiverse::lib::gameplay::enhanced
