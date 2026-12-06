#include "util.hpp"

#include <curl/curl.h>
#include <openssl/evp.h>

#include <fstream>
#include <iostream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <thread>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <csignal>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#endif

void httpInit() { curl_global_init(CURL_GLOBAL_DEFAULT); }

static size_t cbString(char* p, size_t s, size_t n, void* ud) {
    static_cast<std::string*>(ud)->append(p, s * n);
    return s * n;
}

static size_t cbFile(char* p, size_t s, size_t n, void* ud) {
    auto* f = static_cast<std::ofstream*>(ud);
    f->write(p, static_cast<std::streamsize>(s * n));
    return f->good() ? s * n : 0;
}

namespace {
struct Curl {
    CURL* c;
    curl_slist* headers = nullptr;
    Curl() : c(curl_easy_init()) {
        curl_easy_setopt(c, CURLOPT_USERAGENT, "SlacLauncher/0.1");
        curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 20L);
    }
    ~Curl() {
        if (headers) curl_slist_free_all(headers);
        curl_easy_cleanup(c);
    }
    void addHeader(const std::string& h) { headers = curl_slist_append(headers, h.c_str()); }
    void applyHeaders() { curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers); }
};

HttpResponse request(bool post, const std::string& url, const std::string& body,
                     const std::string& contentType,
                     const std::vector<std::string>& headers) {
    HttpResponse r;
    Curl h;
    for (auto& s : headers) h.addHeader(s);
    if (!contentType.empty()) h.addHeader("Content-Type: " + contentType);
    h.applyHeaders();
    curl_easy_setopt(h.c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(h.c, CURLOPT_WRITEFUNCTION, cbString);
    curl_easy_setopt(h.c, CURLOPT_WRITEDATA, &r.body);
    if (post) {
        curl_easy_setopt(h.c, CURLOPT_POST, 1L);
        curl_easy_setopt(h.c, CURLOPT_POSTFIELDS, body.c_str());
        curl_easy_setopt(h.c, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
    }
    CURLcode rc = curl_easy_perform(h.c);
    if (rc != CURLE_OK)
        throw std::runtime_error("HTTP error for " + url + ": " + curl_easy_strerror(rc));
    curl_easy_getinfo(h.c, CURLINFO_RESPONSE_CODE, &r.status);
    return r;
}
}

HttpResponse httpGet(const std::string& url, const std::vector<std::string>& headers) {
    return request(false, url, "", "", headers);
}

HttpResponse httpPost(const std::string& url, const std::string& body,
                      const std::string& contentType,
                      const std::vector<std::string>& headers) {
    return request(true, url, body, contentType, headers);
}

HttpResponse httpPostJson(const std::string& url, const json& body,
                          const std::vector<std::string>& headers) {
    std::vector<std::string> h = headers;
    h.push_back("Accept: application/json");
    return request(true, url, body.dump(), "application/json", h);
}

namespace {
struct ProgressCtx {
    const std::function<void(long long)>* onBytes = nullptr;
    const std::atomic<bool>* cancel = nullptr;
    curl_off_t last = 0;
};

int cbProgress(void* ud, curl_off_t, curl_off_t dlnow, curl_off_t, curl_off_t) {
    auto* p = static_cast<ProgressCtx*>(ud);
    if (p->cancel && p->cancel->load()) return 1;
    if (p->onBytes && *p->onBytes && dlnow > p->last) {
        (*p->onBytes)(static_cast<long long>(dlnow - p->last));
        p->last = dlnow;
    }
    return 0;
}
}

void downloadFile(const std::string& url, const fs::path& dst,
                  const std::function<void(long long)>& onBytes, const std::atomic<bool>* cancel) {
    fs::create_directories(dst.parent_path());
    fs::path tmp = dst;
    tmp += ".part";
    {
        std::ofstream f(tmp, std::ios::binary);
        if (!f) throw std::runtime_error("Cannot write " + tmp.string());
        ProgressCtx pc;
        pc.onBytes = &onBytes;
        pc.cancel = cancel;
        Curl h;
        curl_easy_setopt(h.c, CURLOPT_URL, url.c_str());
        curl_easy_setopt(h.c, CURLOPT_FAILONERROR, 1L);
        curl_easy_setopt(h.c, CURLOPT_WRITEFUNCTION, cbFile);
        curl_easy_setopt(h.c, CURLOPT_WRITEDATA, &f);
        curl_easy_setopt(h.c, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(h.c, CURLOPT_XFERINFOFUNCTION, cbProgress);
        curl_easy_setopt(h.c, CURLOPT_XFERINFODATA, &pc);
        CURLcode rc = curl_easy_perform(h.c);
        f.close();
        if (rc != CURLE_OK) {
            std::error_code ec;
            fs::remove(tmp, ec);
            if (rc == CURLE_ABORTED_BY_CALLBACK) throw std::runtime_error("Отменено");
            throw std::runtime_error("Download failed: " + url + " (" + curl_easy_strerror(rc) + ")");
        }
    }
    fs::rename(tmp, dst);
}

std::string urlEncode(const std::string& s) {
    std::string out;
    char buf[4];
    for (unsigned char ch : s) {
        if (isalnum(ch) || ch == '-' || ch == '_' || ch == '.' || ch == '~') {
            out += static_cast<char>(ch);
        } else {
            snprintf(buf, sizeof buf, "%%%02X", ch);
            out += buf;
        }
    }
    return out;
}

std::string sha1File(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return "";
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    EVP_DigestInit_ex(ctx, EVP_sha1(), nullptr);
    char buf[65536];
    while (f.read(buf, sizeof buf) || f.gcount() > 0)
        EVP_DigestUpdate(ctx, buf, static_cast<size_t>(f.gcount()));
    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    EVP_DigestFinal_ex(ctx, md, &len);
    EVP_MD_CTX_free(ctx);
    std::string hex;
    char b[3];
    for (unsigned i = 0; i < len; i++) {
        snprintf(b, sizeof b, "%02x", md[i]);
        hex += b;
    }
    return hex;
}

std::string readFile(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) throw std::runtime_error("Cannot read " + p.string());
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

void writeFile(const fs::path& p, const std::string& data) {
    if (p.has_parent_path()) fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    if (!f) throw std::runtime_error("Cannot write " + p.string());
    f << data;
}

json readJson(const fs::path& p, const json& fallback) {
    if (!fs::exists(p)) return fallback;
    json j = json::parse(readFile(p), nullptr, false);
    return j.is_discarded() ? fallback : j;
}

void writeJson(const fs::path& p, const json& j) { writeFile(p, j.dump(2)); }

std::string randomHex(size_t bytes) {
    static thread_local std::mt19937_64 rng{std::random_device{}()};
    std::string out;
    char b[3];
    for (size_t i = 0; i < bytes; i++) {
        snprintf(b, sizeof b, "%02x", static_cast<unsigned>(rng() & 0xff));
        out += b;
    }
    return out;
}

std::string readPassword(const std::string& prompt) {
    std::cout << prompt << std::flush;
    std::string pw;
#ifdef _WIN32
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;
    GetConsoleMode(h, &mode);
    SetConsoleMode(h, mode & ~ENABLE_ECHO_INPUT);
    std::getline(std::cin, pw);
    SetConsoleMode(h, mode);
#else
    termios oldt{};
    tcgetattr(STDIN_FILENO, &oldt);
    termios newt = oldt;
    newt.c_lflag &= ~ECHO;
    tcsetattr(STDIN_FILENO, TCSANOW, &newt);
    std::getline(std::cin, pw);
    tcsetattr(STDIN_FILENO, TCSANOW, &oldt);
#endif
    std::cout << "\n";
    return pw;
}

namespace {
struct LineSplitter {
    const std::function<void(const std::string&)>& onLine;
    std::string acc;
    void feed(const char* p, size_t n) {
        acc.append(p, n);
        size_t pos;
        while ((pos = acc.find('\n')) != std::string::npos) {
            std::string line = acc.substr(0, pos);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            onLine(line);
            acc.erase(0, pos + 1);
        }
    }
    void finish() {
        if (!acc.empty()) onLine(acc);
        acc.clear();
    }
};
}

#ifdef _WIN32
static std::string quoteArg(const std::string& a) {
    if (!a.empty() && a.find_first_of(" \t\"") == std::string::npos) return a;
    std::string r = "\"";
    size_t bs = 0;
    for (char ch : a) {
        if (ch == '\\') {
            bs++;
        } else if (ch == '"') {
            r.append(bs * 2 + 1, '\\');
            r += '"';
            bs = 0;
        } else {
            r.append(bs, '\\');
            bs = 0;
            r += ch;
        }
    }
    r.append(bs * 2, '\\');
    r += '"';
    return r;
}

int runProcess(const std::vector<std::string>& args, const fs::path& cwd, const std::atomic<bool>* stop,
               const std::function<void(const std::string&)>& onLine) {
    std::string cmd;
    for (auto& a : args) cmd += quoteArg(a) + " ";
    std::vector<char> buf(cmd.begin(), cmd.end());
    buf.push_back('\0');
    STARTUPINFOA si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};

    const bool capture = static_cast<bool>(onLine);
    HANDLE rd = nullptr, wr = nullptr;
    if (capture) {
        SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
        if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
        SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
        si.dwFlags |= STARTF_USESTDHANDLES;
        si.hStdOutput = wr;
        si.hStdError = wr;
        si.hStdInput = nullptr;
    }
    std::string wd = cwd.string();
    if (!CreateProcessA(nullptr, buf.data(), nullptr, nullptr, TRUE, (capture ? CREATE_NO_WINDOW : 0) | NORMAL_PRIORITY_CLASS, nullptr,
                        wd.c_str(), &si, &pi)) {
        const DWORD e = GetLastError();
        if (capture) {
            CloseHandle(rd);
            CloseHandle(wr);
            onLine(tl("Не удалось запустить Java (код ") + std::to_string(e) + "): " + args[0]);
        }
        std::cerr << "CreateProcess failed (" << e << "). Check the Java path in config.json\n";
        return -1;
    }

    std::thread reader;
    std::atomic<bool> readerDone{false};
    if (capture) {
        CloseHandle(wr);
        reader = std::thread([&] {
            LineSplitter sp{onLine, {}};
            char chunk[8192];
            DWORD n = 0;
            while (ReadFile(rd, chunk, sizeof chunk, &n, nullptr) && n > 0) sp.feed(chunk, n);
            sp.finish();
            readerDone = true;
        });
    }

    while (WaitForSingleObject(pi.hProcess, 250) == WAIT_TIMEOUT) {
        if (stop && *stop) {
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 5000);
            break;
        }
    }
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);

    if (capture) {
        for (int i = 0; i < 40 && !readerDone; i++) Sleep(50);
        if (!readerDone) CancelSynchronousIo(reader.native_handle());
        reader.join();
        CloseHandle(rd);
    }
    return static_cast<int>(code);
}
#else
int runProcess(const std::vector<std::string>& args, const fs::path& cwd, const std::atomic<bool>* stop,
               const std::function<void(const std::string&)>& onLine) {
    int fds[2] = {-1, -1};
    const bool capture = static_cast<bool>(onLine);
    if (capture && pipe(fds) != 0) return -1;
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        if (capture) {
            dup2(fds[1], 1);
            dup2(fds[1], 2);
            close(fds[0]);
            close(fds[1]);
        }
        if (chdir(cwd.c_str()) != 0) _exit(127);
        std::vector<char*> argv;
        for (auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);
        execvp(argv[0], argv.data());
        _exit(127);
    }
    std::thread reader;
    if (capture) {
        close(fds[1]);
        reader = std::thread([&] {
            LineSplitter sp{onLine, {}};
            char chunk[8192];
            ssize_t n;
            while ((n = read(fds[0], chunk, sizeof chunk)) > 0) sp.feed(chunk, static_cast<size_t>(n));
            sp.finish();
        });
    }
    int status = 0;
    bool killed = false;
    while (waitpid(pid, &status, WNOHANG) == 0) {
        if (stop && *stop && !killed) {
            kill(pid, SIGKILL);
            killed = true;
        }
        usleep(250000);
    }
    if (capture) {
        reader.join();
        close(fds[0]);
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;

}
#endif
