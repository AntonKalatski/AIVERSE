// Compiler-only reproducer for the portable compactor, independent of
// the large production shader macros and all graphics headers.
#include "engine/render/WebShaderSource.h"
using namespace aiverse::render::web_shader;
constexpr char kPlain[]="x/*separator*/y // remove\r\nz";
constexpr auto kPlainOut=compact<compactSize(kPlain)>(kPlain);
static_assert(std::string_view(kPlainOut.data())=="x y \r\nz");
constexpr char kAnchored[]="// keep\n// remove\n// keep2\n";
constexpr std::array<std::string_view,2> kAnchors{"// keep","// keep2"};
constexpr auto kAnchoredOut=compact<compactSize(kAnchored,kAnchors)>(kAnchored,kAnchors);
static_assert(std::string_view(kAnchoredOut.data())=="// keep\n\n// keep2\n");
constexpr auto kOneOut=compact<compactSize(kAnchored,"// keep")>(kAnchored,"// keep");
static_assert(std::string_view(kOneOut.data())=="// keep\n\n\n");
constexpr char kEmbedded[]={'a','\0','b','\0'};
constexpr auto kEmbeddedOut=compact<compactSize(kEmbedded)>(kEmbedded);
static_assert(kEmbeddedOut.size()==sizeof(kEmbedded));
static_assert(kEmbeddedOut[0]=='a' && kEmbeddedOut[1]=='\0' && kEmbeddedOut[2]=='b' && kEmbeddedOut[3]=='\0');
int main(){}
