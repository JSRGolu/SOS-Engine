#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace sos {

struct LogEntry {
    enum class Level : std::uint8_t { Debug = 0, Info, Warn, Error };
    Level level = Level::Info;
    std::string message;
};

/// Thread-safe spdlog-backed logger with in-memory ring buffer for SOS Studio Console.
class Log {
  public:
    static void init(std::string_view appName = "SOS");
    static void shutdown();

    static void debug(std::string_view msg);
    static void info(std::string_view msg);
    static void warn(std::string_view msg);
    static void error(std::string_view msg);

    static std::vector<LogEntry> recentEntries();
    static void clearEntries();
};

} // namespace sos

#define SOS_LOG_DEBUG(msg) ::sos::Log::debug(msg)
#define SOS_LOG_INFO(msg) ::sos::Log::info(msg)
#define SOS_LOG_WARN(msg) ::sos::Log::warn(msg)
#define SOS_LOG_ERROR(msg) ::sos::Log::error(msg)
