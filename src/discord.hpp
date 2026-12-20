#pragma once
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

inline constexpr const char* kDiscordClientId = "1584261497406627952";

struct DiscordActivity {
    std::string details;
    std::string state;
    std::string largeImage;
    std::string largeText;
    std::string smallImage;
    std::string smallText;
    std::string buttonLabel;
    std::string buttonUrl;
    int64_t startTime = 0;
};

class DiscordPresence {
public:
    static DiscordPresence& instance();
    ~DiscordPresence();

    void setEnabled(bool on);
    void setActivity(const DiscordActivity& a);
    void clear();

private:
    DiscordPresence();
    void run();
    bool connectPipe();
    void closePipe();
    bool writeFrame(uint32_t op, const std::string& payload);
    bool readFrame(uint32_t& op, std::string& payload, int timeoutMs);
    void drain();
    bool sendActivity();

    std::mutex m_;
    std::condition_variable cv_;
    std::thread thread_;
    bool quit_ = false;
    bool enabled_ = true;
    bool dirty_ = false;
    bool signal_ = false;
    int64_t lastSend_ = 0;
    bool hasActivity_ = false;
    DiscordActivity activity_;

    void* pipe_ = nullptr;
    int64_t nextAttempt_ = 0;
    uint64_t nonce_ = 0;
};
