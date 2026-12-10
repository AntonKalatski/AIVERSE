// Compile-time comment compaction for audited shader literals only.
// Anchor-bearing shaders require explicit audited comment exceptions.
// Keep arbitrary authored source on the original path.
#pragma once
#include <array>
#include <cstddef>
#include <string_view>

namespace aiverse::render::web_shader {

constexpr bool keepComment(std::string_view comment, std::string_view anchor) {
    return comment==anchor;
}

template<std::size_t AnchorCount>
constexpr bool keepComment(std::string_view comment,
                           const std::array<std::string_view,AnchorCount>& anchors) {
    for (const auto anchor:anchors)
        if (comment==anchor) return true;
    return false;
}

// Pass the extent explicitly to avoid dependent array declarators and
// braced default arguments in the visitor's template signature.
template<class EmitCharacter, class Anchors>
constexpr void visit(const char* source, std::size_t sourceLength,
                     EmitCharacter emitCharacter, const Anchors& keepLineComments) {
    // Translation-phase line splicing can extend a // comment across a
    // newline. Conservatively keep any source containing a backslash.
    for (std::size_t i=0;i+1<sourceLength;++i) {
        if (source[i]=='\\') {
            for (std::size_t k=0;k<sourceLength;++k) emitCharacter(source[k]);
            return;
        }
    }
    for (std::size_t i=0;i+1<sourceLength;) {
        const char c=source[i];
        // Preserve quoted preprocessor strings and their delimiters.
        if (c=='"' || c=='\'') {
            emitCharacter(source[i++]);
            while (i+1<sourceLength) {
                const char q=source[i++];
                emitCharacter(q);
                if (q==c) break;
            }
        } else if (c=='/' && i+2<sourceLength && source[i+1]=='/') {
            const std::size_t start=i;
            i+=2;
            while (i+1<sourceLength && source[i]!='\n' && source[i]!='\r') ++i;
            // Only the exact opted-in comment is an executable injection anchor.
            if (keepComment(std::string_view(source+start,i-start),keepLineComments))
                for (std::size_t k=start;k<i;++k) emitCharacter(source[k]);
            // Keep the original line ending; don't join preprocessor lines.
        } else if (c=='/' && i+2<sourceLength && source[i+1]=='*') {
            std::size_t end=i+2;
            bool multiline=false;
            while (end+2<sourceLength && !(source[end]=='*' && source[end+1]=='/')) {
                if (source[end]=='\n'||source[end]=='\r') multiline=true;
                ++end;
            }
            if (end+2>=sourceLength) {
                // Invalid input is not repaired by compaction.
                while (i+1<sourceLength) emitCharacter(source[i++]);
            } else {
                end+=2;
                // Keep multiline block comments unchanged: preprocessor
                // implementations may differ in their newline treatment.
                if (multiline) while (i<end) emitCharacter(source[i++]);
                else { emitCharacter(' ');i=end; } // never concatenate two tokens
            }
        } else {
            emitCharacter(source[i++]);
        }
    }
    emitCharacter('\0');
}

template<std::size_t SourceLength, class Anchors>
consteval std::size_t compactSize(const char (&shaderText)[SourceLength],
                                 const Anchors& keepLineComments) {
    std::size_t count=0;
    visit(shaderText,SourceLength,[&](char){++count;},keepLineComments);
    return count;
}

template<std::size_t SourceLength>
consteval std::size_t compactSize(const char (&shaderText)[SourceLength]) {
    return compactSize(shaderText,std::string_view());
}

template<std::size_t StorageLength,std::size_t SourceLength, class Anchors>
consteval auto compact(const char (&shaderText)[SourceLength],
                       const Anchors& keepLineComments) {
    std::array<char,StorageLength> result{};
    // Resolve std::array::data() once. Calling operator[] for every byte
    // consumes Clang's constexpr step budget on expanded ~90 KiB shaders.
    char* out=result.data();
    visit(shaderText,SourceLength,[&](char c){*out++=c;},keepLineComments);
    return result;
}

template<std::size_t StorageLength,std::size_t SourceLength>
consteval auto compact(const char (&shaderText)[SourceLength]) {
    return compact<StorageLength>(shaderText,std::string_view());
}
} // namespace aiverse::render::web_shader

// Exact-size storage: the original literal is only a constant-evaluation
// input, not a second runtime copy. Native builds retain the original text.
// Opt out for byte-identical shader diagnostics or A/B size measurements.
#if defined(__EMSCRIPTEN__) && !defined(AIVERSE_WEB_KEEP_SHADER_COMMENTS)
#define AIVERSE_WEB_SHADER_SOURCE(name, ...) \
    inline constexpr auto name##WebStorage = ::aiverse::render::web_shader::compact< \
        ::aiverse::render::web_shader::compactSize(__VA_ARGS__)>(__VA_ARGS__); \
    inline constexpr const char* name = name##WebStorage.data()
#define AIVERSE_WEB_CONSTEXPR_SHADER_SOURCE(name, ...) AIVERSE_WEB_SHADER_SOURCE(name, __VA_ARGS__)
// Only use after auditing every source-injection consumer of the literal.
#define AIVERSE_WEB_ANCHORED_SHADER_SOURCE(name, marker, ...) \
    inline constexpr auto name##WebStorage = ::aiverse::render::web_shader::compact< \
        ::aiverse::render::web_shader::compactSize(__VA_ARGS__, marker)>(__VA_ARGS__, marker); \
    inline constexpr const char* name = name##WebStorage.data()
#define AIVERSE_WEB_CONSTEXPR_ANCHORED_SHADER_SOURCE(name, marker, ...) \
    AIVERSE_WEB_ANCHORED_SHADER_SOURCE(name, marker, __VA_ARGS__)
#else
#define AIVERSE_WEB_SHADER_SOURCE(name, ...) inline const char* name = __VA_ARGS__
#define AIVERSE_WEB_CONSTEXPR_SHADER_SOURCE(name, ...) inline constexpr const char* name = __VA_ARGS__
#define AIVERSE_WEB_ANCHORED_SHADER_SOURCE(name, marker, ...) inline const char* name = __VA_ARGS__
#define AIVERSE_WEB_CONSTEXPR_ANCHORED_SHADER_SOURCE(name, marker, ...) inline constexpr const char* name = __VA_ARGS__
#endif
