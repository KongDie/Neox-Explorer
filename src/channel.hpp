#pragma once
#include <windows.h>
#include <xmoonb/mod.hpp>
#include <atomic>
#include <deque>
#include <mutex>
#include <thread>

struct Record {
    std::string owner,verb,a,b,c,d;
};

// No game handles or pointers cross the UI boundary. Messages own their text.
class Channel {
    std::mutex mutex;
    std::deque<Record> records;
    std::deque<std::string> commands;
public:
    std::atomic<bool> quit{false};
    std::atomic<bool> running{false};
    void post(Record r) {
        std::lock_guard<std::mutex> guard(mutex);
        if(records.size()>=8192) records.pop_front();
        records.push_back(std::move(r));
    }
    void send(std::string cmd) {
        std::lock_guard<std::mutex> guard(mutex);
        if(commands.size()<128 && !cmd.empty() && cmd.size()<4096) commands.push_back(std::move(cmd));
    }
    std::deque<Record> drain() {
        std::deque<Record> copy;
        std::lock_guard<std::mutex> guard(mutex);
        copy.swap(records);
        return copy;
    }
    std::string next() {
        std::lock_guard<std::mutex> guard(mutex);
        if(commands.empty()) return {};
        auto result=std::move(commands.front());
        commands.pop_front();
        return result;
    }
};

struct Panel {
    Channel& channel;
    std::string owner;
    explicit Panel(Channel& ch):channel(ch){}
    void mount(xmoonb::Context&, const char* id,const char*,const char*,const char* = "") {owner=id;}
    void unmount() {owner.clear();}
    explicit operator bool() const {return channel.running && !owner.empty();}
    void post(const char* verb,const std::string& a={},const std::string& b={},
              const std::string& c={},const std::string& d={}) {
        if(!owner.empty()) channel.post({owner,verb,a,b,c,d});
    }
    bool toggle(const std::string& id,bool disable);
};

void runWindow(Channel& channel) noexcept;
