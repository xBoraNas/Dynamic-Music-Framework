#pragma once

#include <atomic>
#include <chrono>

namespace DynamicBossMusic::LoadGate {
    void MarkLoading();
    void MarkPostLoad();
    bool IsGameLoadingOrSettling();
    bool ConsumePostLoadResync();
}
