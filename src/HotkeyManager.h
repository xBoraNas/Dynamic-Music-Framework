#pragma once

#include <RE/Skyrim.h>
#include <atomic>
#include <cstdint>

namespace DynamicBossMusic::Hotkey {
    void Register();
    void RequestBind();
    void CancelBind();
    bool IsBinding();
    const char* GetKeyName(std::uint32_t dxScanCode);
}