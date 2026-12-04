// Remaining-time estimate for a progress counter, shared by the Windows GUI and the web GUI.
// Rate is measured over a sliding window of recent samples (not since job start) so that jumps
// - a resumed download starting at its partial size, an already-verified file - wash out within
// the window and speed changes (GPU warm-up, network) are followed.
#pragma once
#include <chrono>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>

class Eta {
public:
    void reset() {
        std::lock_guard<std::mutex> lk(mu_);
        samples_.clear();
    }
    // Seconds left, or -1 while unknown (no progress yet / too few seconds observed).
    int update(uint64_t done, uint64_t total) {
        using namespace std::chrono;
        std::lock_guard<std::mutex> lk(mu_);  // web: state_json runs on one thread per request
        auto now = steady_clock::now();
        if (total == 0 || done == 0 || done > total) return -1;
        if (!samples_.empty() && done < samples_.back().second) samples_.clear();  // counter restarted
        samples_.emplace_back(now, done);
        while (samples_.size() > 2 && now - samples_[1].first > seconds(30)) samples_.pop_front();
        double dt = duration<double>(now - samples_.front().first).count();
        uint64_t moved = done - samples_.front().second;
        if (dt < 3 || moved == 0) return -1;
        return (int)((double)(total - done) * dt / (double)moved + 0.5);
    }

private:
    std::mutex mu_;
    std::deque<std::pair<std::chrono::steady_clock::time_point, uint64_t>> samples_;
};

// "còn ~1 giờ 5 phút" / "còn ~3 phút 20 giây" / "còn ~45 giây"; empty when unknown.
inline std::string eta_text(int s) {
    if (s < 0) return "";
    std::string t = "còn ~";
    if (s >= 3600) return t + std::to_string(s / 3600) + " giờ " + std::to_string(s % 3600 / 60) + " phút";
    if (s >= 60) return t + std::to_string(s / 60) + " phút " + std::to_string(s % 60) + " giây";
    return t + std::to_string(s) + " giây";
}
