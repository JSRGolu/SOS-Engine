#pragma once
#include "core/Math.hpp"
#include <nlohmann/json.hpp>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>

namespace glm {

inline float sosSanitizeFloat(float v) { return std::isfinite(v) ? v : 0.0f; }
inline double sosSanitizeDouble(double v) { return std::isfinite(v) ? v : 0.0; }

inline void to_json(nlohmann::json &j, const vec2 &v) {
    j = nlohmann::json::array({sosSanitizeFloat(v.x), sosSanitizeFloat(v.y)});
}
inline void from_json(const nlohmann::json &j, vec2 &v) {
    if (j.is_array() && j.size() >= 2 && j[0].is_number() && j[1].is_number()) {
        float x = j[0].get<float>();
        float y = j[1].get<float>();
        v.x = sosSanitizeFloat(x);
        v.y = sosSanitizeFloat(y);
    }
}

inline void to_json(nlohmann::json &j, const vec3 &v) {
    j = nlohmann::json::array(
        {sosSanitizeFloat(v.x), sosSanitizeFloat(v.y), sosSanitizeFloat(v.z)});
}
inline void from_json(const nlohmann::json &j, vec3 &v) {
    if (j.is_array() && j.size() >= 3 && j[0].is_number() && j[1].is_number() &&
        j[2].is_number()) {
        v.x = sosSanitizeFloat(j[0].get<float>());
        v.y = sosSanitizeFloat(j[1].get<float>());
        v.z = sosSanitizeFloat(j[2].get<float>());
    }
}

inline void to_json(nlohmann::json &j, const dvec3 &v) {
    j = nlohmann::json::array(
        {sosSanitizeDouble(v.x), sosSanitizeDouble(v.y), sosSanitizeDouble(v.z)});
}
inline void from_json(const nlohmann::json &j, dvec3 &v) {
    if (j.is_array() && j.size() >= 3 && j[0].is_number() && j[1].is_number() &&
        j[2].is_number()) {
        v.x = sosSanitizeDouble(j[0].get<double>());
        v.y = sosSanitizeDouble(j[1].get<double>());
        v.z = sosSanitizeDouble(j[2].get<double>());
    }
}

inline void to_json(nlohmann::json &j, const vec4 &v) {
    j = nlohmann::json::array({sosSanitizeFloat(v.x), sosSanitizeFloat(v.y),
                               sosSanitizeFloat(v.z), sosSanitizeFloat(v.w)});
}
inline void from_json(const nlohmann::json &j, vec4 &v) {
    if (j.is_array() && j.size() >= 4 && j[0].is_number() && j[1].is_number() &&
        j[2].is_number() && j[3].is_number()) {
        v.x = sosSanitizeFloat(j[0].get<float>());
        v.y = sosSanitizeFloat(j[1].get<float>());
        v.z = sosSanitizeFloat(j[2].get<float>());
        v.w = sosSanitizeFloat(j[3].get<float>());
    }
}

inline void to_json(nlohmann::json &j, const quat &q) {
    // Store as [x, y, z, w] for scene file readability and glTF parity.
    j = nlohmann::json::array({sosSanitizeFloat(q.x), sosSanitizeFloat(q.y),
                               sosSanitizeFloat(q.z), sosSanitizeFloat(q.w)});
}
inline void from_json(const nlohmann::json &j, quat &q) {
    if (j.is_array() && j.size() >= 4 && j[0].is_number() && j[1].is_number() &&
        j[2].is_number() && j[3].is_number()) {
        q.x = sosSanitizeFloat(j[0].get<float>());
        q.y = sosSanitizeFloat(j[1].get<float>());
        q.z = sosSanitizeFloat(j[2].get<float>());
        q.w = sosSanitizeFloat(j[3].get<float>());
    }
}

} // namespace glm

namespace sos {

inline constexpr std::uintmax_t kMaxJsonFileBytes = 64ull * 1024ull * 1024ull;

inline bool loadJsonFile(const std::filesystem::path &path, nlohmann::json &out,
                         std::string *errOut = nullptr) {
    const std::string pathStr = path.string();
    if (pathStr.empty() || pathStr.find('\0') != std::string::npos) {
        if (errOut)
            *errOut = "Invalid JSON file path";
        return false;
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec) {
        if (errOut)
            *errOut = "Cannot open JSON file: " + pathStr;
        return false;
    }
    const auto fsz = std::filesystem::file_size(path, ec);
    if (ec || fsz > kMaxJsonFileBytes) {
        if (errOut)
            *errOut = "JSON file exceeds 64 MB size limit: " + pathStr;
        return false;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        if (errOut)
            *errOut = "Cannot open JSON file: " + pathStr;
        return false;
    }
    std::string text(static_cast<std::size_t>(fsz), '\0');
    if (fsz > 0 && !in.read(text.data(), static_cast<std::streamsize>(fsz))) {
        if (errOut)
            *errOut = "Cannot read JSON file: " + pathStr;
        return false;
    }
    // Strip UTF-8 BOM if present.
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF) {
        text.erase(0, 3);
    }
    try {
        out = nlohmann::json::parse(text);
        return true;
    } catch (const std::exception &e) {
        if (errOut)
            *errOut = std::string("JSON parse error: ") + e.what();
        return false;
    }
}

inline bool saveJsonFile(const std::filesystem::path &path, const nlohmann::json &doc,
                         std::string *errOut = nullptr, int indent = 2) {
    const std::string pathStr = path.string();
    if (pathStr.empty() || pathStr.find('\0') != std::string::npos) {
        if (errOut)
            *errOut = "Invalid JSON output path";
        return false;
    }
    std::error_code ec;
    if (path.has_parent_path())
        std::filesystem::create_directories(path.parent_path(), ec);
    std::filesystem::path tmpPath = path;
    tmpPath += ".tmp";
    {
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        if (!out) {
            if (errOut)
                *errOut = "Cannot write JSON file: " + pathStr;
            return false;
        }
        out << doc.dump(indent) << '\n';
        out.flush();
        if (!out.good()) {
            out.close();
            std::filesystem::remove(tmpPath, ec);
            if (errOut)
                *errOut = "Failed writing JSON file: " + pathStr;
            return false;
        }
    }
    std::filesystem::rename(tmpPath, path, ec);
    if (ec) {
        std::filesystem::remove(tmpPath, ec);
        if (errOut)
            *errOut = "Failed finalizing JSON file: " + pathStr;
        return false;
    }
    return true;
}

} // namespace sos
