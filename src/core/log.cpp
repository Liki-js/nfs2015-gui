#include "core/log.hpp"

#include <Windows.h>

#include <ctime>
#include <format>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace nfs {

Log::Log(const std::filesystem::path& file) {
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    if (!error) file_.open(file, std::ios::trunc);
}

void Log::info(std::string_view message) { write("INFO", message); }
void Log::warn(std::string_view message) { write("WARN", message); }

void Log::write(std::string_view level, std::string_view message) {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_s(&local, &now);
    std::ostringstream line;
    line << std::put_time(&local, "%Y-%m-%d %H:%M:%S") << ' ' << level << ' ' << message << '\n';
    const std::string entry = line.str();
    if (file_) file_ << entry << std::flush;
    OutputDebugStringA(entry.c_str());
}

HResultError::HResultError(long code, std::string_view operation)
    : std::runtime_error(std::format("{} (HRESULT 0x{:08X})", operation, static_cast<unsigned long>(code))),
      code_(code) {}

void check_hr(long result, std::string_view operation) {
    if (FAILED(result)) throw HResultError(result, operation);
}

} // namespace nfs
