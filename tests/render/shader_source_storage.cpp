// Compiler-only smoke and exact shader dump for old/new source comparisons.
// No driver or runtime dependency.
#include <cstring>
#include <fstream>
#include <iostream>
#include <string_view>
#include "engine/render/WebShaderSource.h"
#ifndef AIVERSE_SHADER_SOURCE_HEADER
#define AIVERSE_SHADER_SOURCE_HEADER "engine/render/Shaders.h"
#endif
#include AIVERSE_SHADER_SOURCE_HEADER

// Exercise the exact-size compiler transform even on a native test runner.
constexpr char kCompactionInput[] =
    "#define VALUE 1 // explanation\r\n"
    "float/* separator */value=VALUE;\n"
    "\"// quoted\"; /*multi\nline*/\n";
constexpr auto kCompactionOutput =
    aiverse::render::web_shader::compact<
        aiverse::render::web_shader::compactSize(kCompactionInput)>(kCompactionInput);
static_assert(std::string_view(kCompactionOutput.data())==
    "#define VALUE 1 \r\nfloat value=VALUE;\n\"// quoted\"; /*multi\nline*/\n");
static_assert(kCompactionOutput.size()<sizeof(kCompactionInput));
constexpr char kSplicedInput[]="x // comment\\\ncontinued\n";
constexpr auto kSplicedOutput =
    aiverse::render::web_shader::compact<
        aiverse::render::web_shader::compactSize(kSplicedInput)>(kSplicedInput);
static_assert(std::string_view(kSplicedOutput.data())==kSplicedInput);
static_assert(kSplicedOutput.size()==sizeof(kSplicedInput));
constexpr char kMalformedInput[]="a /* unterminated";
constexpr auto kMalformedOutput =
    aiverse::render::web_shader::compact<
        aiverse::render::web_shader::compactSize(kMalformedInput)>(kMalformedInput);
static_assert(std::string_view(kMalformedOutput.data())==kMalformedInput);

// Check preservation of macro token boundaries and unterminated line endings.
constexpr char kMacroInput[]="#define F/**/(x) x\nfloat a=1/* comment */+2; // eof";
constexpr auto kMacroOutput =
    aiverse::render::web_shader::compact<
        aiverse::render::web_shader::compactSize(kMacroInput)>(kMacroInput);
static_assert(std::string_view(kMacroOutput.data())=="#define F (x) x\nfloat a=1 +2; ");
AIVERSE_WEB_CONSTEXPR_SHADER_SOURCE(kMacroContract,
    "float a=1;\n" "// description\n" "float b=2;\n");
static_assert(std::string_view(kMacroContract).find("float b=2;")!=std::string_view::npos);

// PRISMA's authored graph injection finds this exact code marker before
// adding the runtime-only SG_CODE comment; compaction must not alter it.
constexpr char kPrismaMarkerInput[]=
    "// finish\n    RETURN(vec4(clamp(col, vec3(0.0), vec3(1.0)), 1.0));\n";
constexpr auto kPrismaMarkerOutput =
    aiverse::render::web_shader::compact<
        aiverse::render::web_shader::compactSize(kPrismaMarkerInput)>(kPrismaMarkerInput);
static_assert(std::string_view(kPrismaMarkerOutput.data()).find(
    "    RETURN(vec4(clamp(col, vec3(0.0), vec3(1.0)), 1.0));")!=std::string_view::npos);

// Model GLSL vertex injection uses an exact comment, not an identifier.
// Keep only the opted-in line, including CRLF and original indentation.
constexpr char kVertexAnchorInput[] =
    "// SG_VERTEX documentation\n"
    "    // SG_VERTEX\r\n"
    "    v_opos = p.xyz; // ordinary comment\n"
    "\"// SG_VERTEX\"; // other comment";
constexpr auto kVertexAnchorOutput =
    aiverse::render::web_shader::compact<
        aiverse::render::web_shader::compactSize(kVertexAnchorInput,"// SG_VERTEX")>(
            kVertexAnchorInput,"// SG_VERTEX");
static_assert(std::string_view(kVertexAnchorOutput.data())==
    "\n    // SG_VERTEX\r\n    v_opos = p.xyz; \n\"// SG_VERTEX\"; ");
static_assert(kVertexAnchorOutput.size()<sizeof(kVertexAnchorInput));

constexpr std::array<std::string_view,2> kFragmentTestAnchors{
    "// SG_COLOR","// lit material"};
constexpr char kFragmentAnchorInput[]=
    "// SG_COLOR\r\n"
    "// SG_COLOR suffix\n"
    "    } // lit material\n"
    "float a=1; // removable\n";
constexpr auto kFragmentAnchorOutput =
    aiverse::render::web_shader::compact<
        aiverse::render::web_shader::compactSize(kFragmentAnchorInput,kFragmentTestAnchors)>(
            kFragmentAnchorInput,kFragmentTestAnchors);
static_assert(std::string_view(kFragmentAnchorOutput.data())==
    "// SG_COLOR\r\n\n    } // lit material\nfloat a=1; \n");

int main(int argc,char** argv){
    using namespace aiverse::render::shaders;
    const std::string_view glsl(kLitFS),msl(kLitMSL);
    if(glsl.size()<24000||msl.size()<15000||
       glsl.find("void main()")==std::string_view::npos||
       msl.find("fs_main")==std::string_view::npos||
       glsl.find("nereidRapidField")==std::string_view::npos||
       msl.find("nereidRapidField")==std::string_view::npos||
       kLitFS[glsl.size()]!='\0'||kLitMSL[msl.size()]!='\0'){
        std::cerr<<"FAIL shader source storage: incomplete shader\n";return 1;
    }
    if(argc==3){
        std::ofstream a(argv[1],std::ios::binary),b(argv[2],std::ios::binary);
        a.write(glsl.data(),static_cast<std::streamsize>(glsl.size()));
        b.write(msl.data(),static_cast<std::streamsize>(msl.size()));
        if(!a||!b)return 2;
    }else if(argc!=1)return 2;
    std::cout<<"PASS shader source storage GLSL="<<glsl.size()<<" MSL="<<msl.size()<<"\n";
    return 0;
}
