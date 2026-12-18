#pragma once
#include "core/Math.hpp"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <string>

namespace glm {

inline void to_json(nlohmann::json &j, const vec2 &v) { j = nlohmann::json::array({v.x, v.y}); }
inline void from_json(const nlohmann::json &j, vec2 &v) {
    if (j.is_array() && j.size() >= 2) {
        v.x = j[0].get<float>();
        v.y = j[1].get<float>();
    }
}

inline void to_json(nlohmann::json &j, const vec3 &v) {
    j = nlohmann::json::array({v.x, v.y, v.z});
}
inline void from_json(const nlohmann::json &j, vec3 &v) {
    if (j.is_array() && j.size() >= 3) {
        v.x = j[0].get<float>();
        v.y = j[1].get<float>();
        v.z = j[2].get<float>();
    }
}

inline void to_json(nlohmann::json &j, const dvec3 &v) {
    j = nlohmann::json::array({v.x, v.y, v.z});
}
inline void from_json(const nlohmann::json &j, dvec3 &v) {
    if (j.is_array() && j.size() >= 3) {
        v.x = j[0].get<double>();
        v.y = j[1].get<double>();
        v.z = j[2].get<double>();
    }
}

inline void to_json(nlohmann::json &j, const vec4 &v) {
    j = nlohmann::json::array({v.x, v.y, v.z, v.w});
}
inline void from_json(const nlohmann::json &j, vec4 &v) {
    if (j.is_array() && j.size() >= 4) {
        v.x = j[0].get<float>();
        v.y = j[1].get<float>();
        v.z = j[2].get<float>();
        v.w = j[3].get<float>();
    }
}

inline void to_json(nlohmann::json &j, const quat &q) {
    // Store as [x, y, z, w] for scene file readability and glTF parity.
    j = nlohmann::json::array({q.x, q.y, q.z, q.w});
}
inline void from_json(const nlohmann::json &j, quat &q) {
    if (j.is_array() && j.size() >= 4) {
        q.x = j[0].get<float>();
        q.y = j[1].get<float>();
        q.z = j[2].get<float>();
        q.w = j[3].get<float>();
    }
}

} // namespace glm

namespace sos {

inline bool loadJsonFile(const std::filesystem::path &path, nlohmann::json &out,
                         std::string *errOut = nullptr) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        if (errOut)
            *errOut = "Cannot open JSON file: " + path.string();
        return false;
    }
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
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
    std::error_code ec;
    if (path.has_parent_path())
        std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        if (errOut)
            *errOut = "Cannot write JSON file: " + path.string();
        return false;
    }
    out << doc.dump(indent) << '\n';
    if (!out.good()) {
        if (errOut)
            *errOut = "Failed writing JSON file: " + path.string();
        return false;
    }
    return true;
}

} // namespace sos
