#pragma once

#include <chrono>
#include <mutex>
#include <string>
#include <unordered_map>

namespace DynamicBossMusic::Audio {

    // Thread-safe in-memory cooldown for tracks that recently failed to load.
    // Keys are normalized track refs (see AudioEngine::NormalizeTrackRef).
    class TrackFailureCooldown {
    public:
        using Clock = std::chrono::steady_clock;

        explicit TrackFailureCooldown(std::chrono::milliseconds duration = std::chrono::seconds(30))
            : _duration(duration) {}

        bool IsActive(const std::string& ref) const {
            if (ref.empty()) return false;
            std::lock_guard<std::mutex> lock(_mutex);
            const auto now = Clock::now();
            auto it = _failedAt.find(ref);
            if (it == _failedAt.end()) {
                PruneExpiredLocked(now);
                return false;
            }
            if (now - it->second >= _duration) {
                _failedAt.erase(it);
                PruneExpiredLocked(now);
                return false;
            }
            return true;
        }

        // Returns true only when this failure starts a new cooldown window.
        // Retries during an active cooldown do not extend the original window.
        bool RecordFailure(const std::string& ref) {
            if (ref.empty()) return false;
            std::lock_guard<std::mutex> lock(_mutex);
            const auto now = Clock::now();
            auto it = _failedAt.find(ref);
            if (it != _failedAt.end()) {
                if (now - it->second < _duration) return false;
                _failedAt.erase(it);
            }
            PruneExpiredLocked(now);
            _failedAt.emplace(ref, now);
            return true;
        }

        void Clear(const std::string& ref) {
            if (ref.empty()) return;
            std::lock_guard<std::mutex> lock(_mutex);
            _failedAt.erase(ref);
        }

        void ClearAll() {
            std::lock_guard<std::mutex> lock(_mutex);
            _failedAt.clear();
        }

    private:
        void PruneExpiredLocked(Clock::time_point now) const {
            for (auto it = _failedAt.begin(); it != _failedAt.end();) {
                if (now - it->second >= _duration) it = _failedAt.erase(it);
                else ++it;
            }
        }

        std::chrono::milliseconds _duration;
        mutable std::mutex _mutex;
        mutable std::unordered_map<std::string, Clock::time_point> _failedAt;
    };
}
