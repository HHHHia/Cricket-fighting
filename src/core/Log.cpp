#include "orbduel/core/Log.hpp"

#include <cstdio>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>

namespace orbduel {
namespace log {

namespace {

namespace fs = std::filesystem;

// 日志同时落盘：双击启动的 exe 没有控制台，出问题时只能靠这个文件。
// 依次尝试：%LOCALAPPDATA%/OrbDuel → 临时目录/OrbDuel → 当前目录。
// 前两个在低完整性进程里可能被拒，当前目录通常还能写；全失败就只往控制台写，不影响游戏。
std::ofstream& logFile() {
    static std::ofstream stream = [] {
        std::vector<fs::path> candidates;
        std::error_code ec;
        if (const char* base = std::getenv("LOCALAPPDATA")) {
            candidates.push_back(fs::path(base) / "OrbDuel");
        }
        candidates.push_back(fs::temp_directory_path(ec) / "OrbDuel");
        candidates.push_back(fs::current_path(ec));

        for (const fs::path& dir : candidates) {
            std::error_code dirEc;
            fs::create_directories(dir, dirEc);
            if (dirEc) {
                continue;
            }
            std::ofstream out(dir / "orbduel.log", std::ios::binary | std::ios::trunc);
            if (out) {
                return out;
            }
        }
        return std::ofstream{};
    }();
    return stream;
}

std::deque<std::string>& buffer() {
    static std::deque<std::string> lines;
    return lines;
}

// 旁路模拟会把一局重跑一遍，info 量翻倍会把真正那局的日志淹掉。
bool& quiet() {
    static bool flag = false;
    return flag;
}

void push(const char* tag, const std::string& message) {
    std::printf("[%s] %s\n", tag, message.c_str());
    std::fflush(stdout);
    const std::string line = std::string("[") + tag + "] " + message;
    std::ofstream& file = logFile();
    if (file) {
        file << line << "\n";
        file.flush();
    }
    auto& lines = buffer();
    lines.push_back(line);
    while (lines.size() > 16) {
        lines.pop_front();
    }
}
} // namespace

void info(const std::string& message) {
    if (quiet()) {
        return;
    }
    push("info", message);
}
void warn(const std::string& message) { push("warn", message); }
void error(const std::string& message) { push("error", message); }

void setQuiet(bool flag) { quiet() = flag; }

void clear() { buffer().clear(); }

std::vector<std::string> recentLines(std::size_t lines) {
    std::vector<std::string> out;
    const auto& source = buffer();
    const std::size_t take = lines < source.size() ? lines : source.size();
    out.reserve(take);
    for (std::size_t i = source.size() - take; i < source.size(); ++i) {
        out.push_back(source[i]);
    }
    return out;
}

} // namespace log
} // namespace orbduel
