#include "core/Log.hpp"
#include <deque>
#include <memory>
#include <mutex>
#include <spdlog/sinks/base_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

namespace sos {
namespace {

constexpr std::size_t kMaxRingEntries = 500;

struct RingState {
    std::mutex mutex;
    std::deque<LogEntry> entries;
};

RingState &ringState() {
    static RingState s;
    return s;
}

class RingBufferSink final : public spdlog::sinks::base_sink<std::mutex> {
  protected:
    void sink_it_(const spdlog::details::log_msg &msg) override {
        LogEntry::Level lvl = LogEntry::Level::Info;
        switch (msg.level) {
        case spdlog::level::trace:
        case spdlog::level::debug: lvl = LogEntry::Level::Debug; break;
        case spdlog::level::warn: lvl = LogEntry::Level::Warn; break;
        case spdlog::level::err:
        case spdlog::level::critical: lvl = LogEntry::Level::Error; break;
        default: lvl = LogEntry::Level::Info; break;
        }
        auto &st = ringState();
        std::lock_guard lock(st.mutex);
        st.entries.push_back({lvl, std::string(msg.payload.data(), msg.payload.size())});
        while (st.entries.size() > kMaxRingEntries)
            st.entries.pop_front();
    }
    void flush_() override {}
};

std::mutex &loggerMutex() {
    static std::mutex m;
    return m;
}

std::shared_ptr<spdlog::logger> &activeLogger() {
    static std::shared_ptr<spdlog::logger> logger;
    return logger;
}

std::shared_ptr<spdlog::logger> initLocked(std::string_view appName) {
    auto &lg = activeLogger();
    if (lg)
        return lg;
    auto consoleSink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
    consoleSink->set_pattern("[%H:%M:%S] [%^%l%$] %v");
    auto ringSink = std::make_shared<RingBufferSink>();
    std::vector<spdlog::sink_ptr> sinks{consoleSink, ringSink};
    lg = std::make_shared<spdlog::logger>(std::string(appName), sinks.begin(), sinks.end());
    lg->set_level(spdlog::level::debug);
    spdlog::set_default_logger(lg);
    return lg;
}

} // namespace

void Log::init(std::string_view appName) {
    std::lock_guard lock(loggerMutex());
    initLocked(appName);
}

void Log::shutdown() {
    std::lock_guard lock(loggerMutex());
    activeLogger().reset();
    spdlog::shutdown();
}

void Log::debug(std::string_view msg) {
    std::lock_guard lock(loggerMutex());
    auto &lg = activeLogger();
    if (!lg)
        initLocked("SOS");
    lg->debug(msg);
}
void Log::info(std::string_view msg) {
    std::lock_guard lock(loggerMutex());
    auto &lg = activeLogger();
    if (!lg)
        initLocked("SOS");
    lg->info(msg);
}
void Log::warn(std::string_view msg) {
    std::lock_guard lock(loggerMutex());
    auto &lg = activeLogger();
    if (!lg)
        initLocked("SOS");
    lg->warn(msg);
}
void Log::error(std::string_view msg) {
    std::lock_guard lock(loggerMutex());
    auto &lg = activeLogger();
    if (!lg)
        initLocked("SOS");
    lg->error(msg);
}

std::vector<LogEntry> Log::recentEntries() {
    auto &st = ringState();
    std::lock_guard lock(st.mutex);
    return {st.entries.begin(), st.entries.end()};
}

void Log::clearEntries() {
    auto &st = ringState();
    std::lock_guard lock(st.mutex);
    st.entries.clear();
}

} // namespace sos
