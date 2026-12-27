#pragma once

#include <string>
#include <cstdint>
#include <memory>
#include <vector>
#include <mutex>
#include <unordered_map>
#include <list>
#include <thread>
#include <condition_variable>
#include <queue>
#include <atomic>
#include <functional>

namespace ytm {

struct ArtworkEntry {
    uint32_t dominant_argb = 0xFF1F1F28;
    uint32_t accent_argb = 0xFFFF2E55;
    uint64_t image_id = 0;
    int img_w = 0;
    int img_h = 0;
    std::shared_ptr<std::vector<uint8_t>> bgra;
    bool loaded = false;
    uint64_t fail_tick = 0;
};

class ArtworkCache {
public:
    ArtworkCache() = default;
    ~ArtworkCache();

    void start(std::function<void()> on_updated);
    void stop();

    // Non-blocking lookup; triggers async fetch if not cached
    ArtworkEntry get_or_fetch(const std::string& url);

private:
    static constexpr size_t kMaxEntries = 192;
    static constexpr int kWorkerThreads = 4;

    struct FetchJob {
        std::string key;
        std::string upgraded_url;
        std::string raw_url;
    };

    std::mutex mtx_;
    std::condition_variable cv_;
    std::atomic<bool> running_{false};
    std::vector<std::thread> workers_;
    std::function<void()> on_updated_;

    std::list<std::string> lru_;
    std::unordered_map<std::string, std::pair<ArtworkEntry, std::list<std::string>::iterator>> cache_;
    std::queue<FetchJob> pending_;

    void worker_loop();
    static bool fetch_and_analyze(const std::string& url, ArtworkEntry& out);
};

} // namespace ytm
