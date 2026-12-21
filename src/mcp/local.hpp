#pragma once
#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <functional>

namespace explorer_mcp {
constexpr int defaultPort = 17891;
struct Entry {
    std::string input, output;
    bool error;
};
enum class Level { Off, Review, Limited, Unrestricted };
enum class Decision { Waiting, Approve, Reject };
struct Review {
    uint64_t ticket=0, expires=0;
    std::string code, ref;
    Decision decision=Decision::Waiting;
};
// Only small owned messages cross the update/render thread boundary.
struct Control {
    std::atomic<int> target{0}, port{0}, preferred{defaultPort};
    std::atomic<bool> resetKey{false};
    // A new generation invalidates queued requests even after a rapid off/on.
    std::atomic<uint64_t> generation{1}, permit{0};
    std::mutex lock;
    Level level=Level::Off;
    Review review;
    std::string key, notice, draft;
    std::deque<Entry> echoes, history;
    void setLevel(Level next) {
        std::lock_guard<std::mutex> guard(lock);
        if (next!=Level::Off && (!port || !target)) return;
        if (level==next) return;
        permit=0;
        ++generation;
        level=next;
        review={};
        if (next==Level::Off) draft.clear();
        echoes.clear();
        history.clear();
    }
    void record(Entry entry, bool echo, uint64_t expected) {
        std::lock_guard<std::mutex> guard(lock);
        if (level==Level::Off || generation!=expected) return;
        if (echo) {
            echoes.push_back(entry);
            if (echoes.size()>16) echoes.pop_front();
        }
        history.push_front(std::move(entry));
        if (history.size()>16) history.pop_back();
    }
};
inline Control ui;
inline std::string address(int port) { return "http://127.0.0.1:"+std::to_string(port)+"/mcp"; }
inline int parsePort(const std::string& text) {
    if (text.empty() || text.size()>5 || text.find_first_not_of("0123456789")!=std::string::npos) return 0;
    int n=std::stoi(text);
    return n<=65535?n:0;
}
using Exchange = std::function<std::string(const char*)>;
void startHttp(int port);
void tickHttp(const Exchange& invoke);
void stopHttp();
std::string randomKey();
std::string protectKey(const std::string& key, bool restore);
} // namespace explorer_mcp
