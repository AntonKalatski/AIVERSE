// Fake native plugin modules for studio_plugin_loader_test. Built twice:
// base (AIVERSE_FAKE_DEPENDENT=0): a legacy aiverse-medical-1 module with no dependency.
// dependent (AIVERSE_FAKE_DEPENDENT=1): aiverse-studio-1 and aiverse-studio-plugin-1 entry points plus aiverseBindV1.
#include <string>
#if defined(_WIN32)
#define FAKE_EXPORT extern "C" __declspec(dllexport)
#else
#define FAKE_EXPORT extern "C" __attribute__((visibility("default")))
#endif
using Reply = void (*)(void*, int, const char*);
using Request = void (*)(const char*, const char*, const char*, void*, Reply);
namespace {
void answer(const char* op, void* ctx, Reply reply, const char* list, const char* name) {
    if (!*op) { reply(ctx, 0, list); return; }
    std::string text = std::string("{\"op\":\"") + op + "\"}";
    reply(ctx, std::string(op) == name ? 0 : 1, text.c_str());
}
}
#if AIVERSE_FAKE_DEPENDENT
namespace { Request bound = nullptr; }
FAKE_EXPORT void aiverseBindV1(Request dependency) { bound = dependency; }
FAKE_EXPORT void aiverseStudioV1(const char* op, const char*, const char*, void* ctx, Reply reply) {
    answer(op, ctx, reply, "[{\"name\":\"hospital_kit_foundation\",\"schema\":{}}]", "hospital_kit_foundation");
}
FAKE_EXPORT void aiverseStudioPluginV1(const char* op, const char*, const char*, void* ctx, Reply reply) {
    // The plugin answers with its dependency's reply, proving the bound request works.
    if (*op && bound) { bound("medical_viewer_preview", "", "{}", ctx, reply); return; }
    answer(op, ctx, reply, "[{\"name\":\"outline_pro_count\",\"schema\":{}}]", "outline_pro_count");
}
#else
FAKE_EXPORT void aiverseMedicalV1(const char* op, const char*, const char*, void* ctx, Reply reply) {
    answer(op, ctx, reply, "[{\"name\":\"medical_viewer_preview\",\"schema\":{}}]", "medical_viewer_preview");
}
#endif
