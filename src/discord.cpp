#include "discord.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstring>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

using json = nlohmann::json;

namespace {
int64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

std::string clip(const std::string& s) {
    if (s.size() <= 128) return s;
    size_t n = 125;
    while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) n--;
    return s.substr(0, n) + "...";
}
}  // namespace

DiscordPresence& DiscordPresence::instance() {
    static DiscordPresence p;
    return p;
}

DiscordPresence::DiscordPresence() { thread_ = std::thread([this] { run(); }); }

DiscordPresence::~DiscordPresence() {
    {
        std::lock_guard<std::mutex> lk(m_);
        quit_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
    closePipe();
}

void DiscordPresence::setEnabled(bool on) {
    {
        std::lock_guard<std::mutex> lk(m_);
        if (enabled_ == on) return;
        enabled_ = on;
        dirty_ = true;
        nextAttempt_ = 0;
        signal_ = true;
    }
    cv_.notify_all();
}

void DiscordPresence::setActivity(const DiscordActivity& a) {
    {
        std::lock_guard<std::mutex> lk(m_);
        activity_ = a;
        hasActivity_ = true;
        dirty_ = true;
        signal_ = true;
    }
    cv_.notify_all();
}

void DiscordPresence::clear() {
    {
        std::lock_guard<std::mutex> lk(m_);
        hasActivity_ = false;
        dirty_ = true;
        signal_ = true;
    }
    cv_.notify_all();
}

void DiscordPresence::run() {
    constexpr int64_t kMinInterval = 15000;
    std::unique_lock<std::mutex> lk(m_);
    while (!quit_) {
        const bool want = enabled_ && *kDiscordClientId;
        if (!want) {
            if (pipe_) {
                lk.unlock();
                closePipe();
                lk.lock();
            }
            cv_.wait(lk, [this] { return quit_ || signal_; });
            signal_ = false;
            continue;
        }
        if (!pipe_ && nowMs() >= nextAttempt_) {
            lk.unlock();
            const bool ok = connectPipe();
            lk.lock();
            if (ok) {
                dirty_ = true;
                lastSend_ = 0;
            } else {
                nextAttempt_ = nowMs() + 15000;
            }
        }
        if (pipe_ && dirty_ && nowMs() >= lastSend_ + kMinInterval) {
            dirty_ = false;
            lk.unlock();
            const bool ok = sendActivity();
            lk.lock();
            lastSend_ = nowMs();
            if (!ok) {
                lk.unlock();
                closePipe();
                lk.lock();
                dirty_ = true;
                nextAttempt_ = nowMs() + 5000;
            }
        }
        if (pipe_) {
            lk.unlock();
            drain();
            lk.lock();
        }
        const int64_t now = nowMs();
        int64_t wake = now + 5000;
        if (!pipe_) wake = nextAttempt_;
        else if (dirty_) wake = std::min(wake, lastSend_ + kMinInterval);
        wake = std::max(wake, now + 50);
        cv_.wait_for(lk, std::chrono::milliseconds(wake - now), [this] { return quit_ || signal_; });
        signal_ = false;
    }
}

bool DiscordPresence::sendActivity() {
    DiscordActivity a;
    bool has;
    {
        std::lock_guard<std::mutex> lk(m_);
        a = activity_;
        has = hasActivity_;
    }
    json args;
#ifdef _WIN32
    args["pid"] = static_cast<int>(GetCurrentProcessId());
#endif
    if (!has) {
        args["activity"] = nullptr;
    } else {
        json act = json::object();
        if (a.details.size() >= 2) act["details"] = clip(a.details);
        if (a.state.size() >= 2) act["state"] = clip(a.state);
        if (a.startTime > 0) act["timestamps"] = {{"start", a.startTime}};
        json assets = json::object();
        if (!a.largeImage.empty()) assets["large_image"] = a.largeImage;
        if (a.largeText.size() >= 2) assets["large_text"] = clip(a.largeText);
        if (!a.smallImage.empty()) assets["small_image"] = a.smallImage;
        if (a.smallText.size() >= 2) assets["small_text"] = clip(a.smallText);
        if (!assets.empty()) act["assets"] = assets;
        if (!a.buttonLabel.empty() && !a.buttonUrl.empty())
            act["buttons"] = json::array({{{"label", a.buttonLabel.substr(0, 32)}, {"url", a.buttonUrl}}});
        args["activity"] = act;
    }
    const json msg = {{"cmd", "SET_ACTIVITY"}, {"args", args}, {"nonce", std::to_string(++nonce_)}};
    return writeFrame(1, msg.dump());
}

#ifdef _WIN32
bool DiscordPresence::connectPipe() {
    for (int i = 0; i < 10; i++) {
        const std::wstring name = L"\\\\.\\pipe\\discord-ipc-" + std::to_wstring(i);
        HANDLE h = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;
        pipe_ = h;
        const json hello = {{"v", 1}, {"client_id", kDiscordClientId}};
        uint32_t op = 0;
        std::string payload;
        if (writeFrame(0, hello.dump()) && readFrame(op, payload, 3000) && op == 1) return true;
        closePipe();
        if (op == 2) return false;
    }
    return false;
}

void DiscordPresence::closePipe() {
    if (pipe_) {
        CloseHandle(static_cast<HANDLE>(pipe_));
        pipe_ = nullptr;
    }
}

bool DiscordPresence::writeFrame(uint32_t op, const std::string& payload) {
    if (!pipe_) return false;
    std::string buf(8 + payload.size(), '\0');
    const uint32_t len = static_cast<uint32_t>(payload.size());
    std::memcpy(buf.data(), &op, 4);
    std::memcpy(buf.data() + 4, &len, 4);
    std::memcpy(buf.data() + 8, payload.data(), payload.size());
    DWORD written = 0;
    return WriteFile(static_cast<HANDLE>(pipe_), buf.data(), static_cast<DWORD>(buf.size()), &written, nullptr) &&
           written == buf.size();
}

bool DiscordPresence::readFrame(uint32_t& op, std::string& payload, int timeoutMs) {
    if (!pipe_) return false;
    const HANDLE h = static_cast<HANDLE>(pipe_);
    const int64_t deadline = nowMs() + timeoutMs;
    DWORD avail = 0;
    while (true) {
        if (!PeekNamedPipe(h, nullptr, 0, nullptr, &avail, nullptr)) return false;
        if (avail >= 8) break;
        if (nowMs() >= deadline) return false;
        Sleep(20);
    }
    uint32_t header[2] = {0, 0};
    DWORD got = 0;
    if (!ReadFile(h, header, 8, &got, nullptr) || got != 8) return false;
    op = header[0];
    payload.assign(header[1], '\0');
    size_t off = 0;
    while (off < payload.size()) {
        if (!ReadFile(h, payload.data() + off, static_cast<DWORD>(payload.size() - off), &got, nullptr) || got == 0)
            return false;
        off += got;
    }
    return true;
}

void DiscordPresence::drain() {
    uint32_t op = 0;
    std::string payload;
    while (pipe_) {
        DWORD avail = 0;
        if (!PeekNamedPipe(static_cast<HANDLE>(pipe_), nullptr, 0, nullptr, &avail, nullptr)) {
            closePipe();
            return;
        }
        if (avail < 8) return;
        if (!readFrame(op, payload, 0)) {
            closePipe();
            return;
        }
        if (op == 2) {
            closePipe();
            return;
        }
        if (op == 3) writeFrame(4, payload);
    }
}
#else
bool DiscordPresence::connectPipe() { return false; }
void DiscordPresence::closePipe() { pipe_ = nullptr; }
bool DiscordPresence::writeFrame(uint32_t, const std::string&) { return false; }
bool DiscordPresence::readFrame(uint32_t&, std::string&, int) { return false; }
void DiscordPresence::drain() {}
#endif
