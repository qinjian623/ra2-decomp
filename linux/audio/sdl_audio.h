// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <SDL3/SDL.h>
#include <cstring>

#ifdef RA2_BUNDLED_AUDIO
#include <cstdlib>
#include <dlfcn.h>
#include <string>
#include <unistd.h>
#endif

namespace ra2::audio {
#ifdef RA2_BUNDLED_AUDIO
inline void pipewire_paths()
{
    if (std::getenv("PIPEWIRE_MODULE_DIR") && std::getenv("SPA_PLUGIN_DIR")) return;
    // Find the loaded 32-bit SDL, not the current game folder or the
    // library directory of the build machine.
    Dl_info info{};
    auto* symbol = dlsym(RTLD_DEFAULT,"SDL_InitSubSystem");
    if (!symbol || !dladdr(symbol,&info) || !info.dli_fname || info.dli_fname[0] != '/') return;
    std::string root(info.dli_fname);
    root.resize(root.rfind('/'));
    if (!access((root+"/spa-0.2/support/libspa-support.so").c_str(),R_OK))
        setenv("SPA_PLUGIN_DIR",(root+"/spa-0.2").c_str(),0);
    if (!access((root+"/pipewire-0.3").c_str(),X_OK))
        setenv("PIPEWIRE_MODULE_DIR",(root+"/pipewire-0.3").c_str(),0);
}
#endif
inline bool init_output()
{
#ifdef RA2_BUNDLED_AUDIO
    if (SDL_WasInit(SDL_INIT_AUDIO)) return SDL_InitSubSystem(SDL_INIT_AUDIO);
    const auto* drivers = SDL_GetHint(SDL_HINT_AUDIO_DRIVER);
    if (!drivers || std::strstr(drivers,"pipewire")) pipewire_paths();
#ifdef RA2_PULSE_COMMON
    // When an ELF runs directly, libpulse's own RUNPATH takes precedence
    // over the executable's RPATH for its private common library. Open the
    // bundled SONAME first. If SDL chooses PulseAudio, libpulse keeps a
    // reference. Other drivers need no extra library after initialization.
    if (!drivers || std::strstr(drivers,"pulseaudio")) {
        if (auto* common = SDL_LoadObject(RA2_PULSE_COMMON)) {
            const bool ok = SDL_InitSubSystem(SDL_INIT_AUDIO);
            SDL_UnloadObject(common);
            return ok;
        }
    }
#endif
#endif
    return SDL_InitSubSystem(SDL_INIT_AUDIO);
}
} // namespace ra2::audio
