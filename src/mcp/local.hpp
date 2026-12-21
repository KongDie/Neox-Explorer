#pragma once
#include <atomic>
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
// Only small owned messages cross the update/render thread boundary.
struct Control {
    std::atomic<int> target{0}, port{0}, preferred{defaultPort};
    std::atomic<bool> console{false}, resetKey{false};
    std::mutex lock;
    std::string key, notice, draft;
    std::deque<Entry> echoes, history;
    void clearConsole() {
        std::lock_guard<std::mutex> guard(lock);
        draft.clear();
        echoes.clear();
        history.clear();
    }
    void record(Entry entry, bool echo) {
        std::lock_guard<std::mutex> guard(lock);
        if (!console) return;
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
