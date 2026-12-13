// Windows: SAPI 5 (ISpVoice, the voices from Settings > Time & language > Speech), asynchronous; Narrator state
// from SPI_GETSCREENREADER. COM is initialised on first use on the calling (owner) thread.
#include "engine/platform/SystemSpeech.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <sapi.h>

#include <string>

namespace aiverse::platform {
namespace {
ISpVoice* voice() {
    static ISpVoice* v = [] {
        ISpVoice* out = nullptr;
        const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (FAILED(co) && co != RPC_E_CHANGED_MODE) return out;
        if (FAILED(CoCreateInstance(__uuidof(SpVoice), nullptr, CLSCTX_ALL, __uuidof(ISpVoice), reinterpret_cast<void**>(&out)))) out = nullptr;
        return out;
    }();
    return v;
}
std::wstring wide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}
} // namespace

bool systemSpeechAvailable() { return voice() != nullptr; }
bool systemSpeak(const std::string& text, const std::string&, bool interrupt) {
    ISpVoice* v = voice();
    if (!v || text.empty()) return false;
    const std::wstring w = wide(text);
    return SUCCEEDED(v->Speak(w.c_str(), SPF_ASYNC | SPF_IS_NOT_XML | (interrupt ? SPF_PURGEBEFORESPEAK : 0), nullptr));
}
void systemSpeechStop() { if (ISpVoice* v = voice()) v->Speak(nullptr, SPF_ASYNC | SPF_PURGEBEFORESPEAK, nullptr); }
bool systemScreenReaderActive() {
    BOOL on = FALSE;
    return SystemParametersInfoW(SPI_GETSCREENREADER, 0, &on, 0) && on;
}
} // namespace aiverse::platform
