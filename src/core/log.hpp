#pragma once

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string_view>

namespace nfs {

class HResultError : public std::runtime_error {
public:
    HResultError(long code, std::string_view operation);
    [[nodiscard]] long code() const { return code_; }

private:
    long code_;
};

class Log {
public:
    explicit Log(const std::filesystem::path& file);
    void info(std::string_view message);
    void warn(std::string_view message);

private:
    void write(std::string_view level, std::string_view message);
    std::ofstream file_;
};

void check_hr(long result, std::string_view operation);

} // namespace nfs
