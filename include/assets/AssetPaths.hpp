#pragma once
#include <cctype>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
namespace sos {
/// Resolves asset roots cleanly across macOS .app bundles, standalone executables and dev builds.
class AssetPaths {
  public:
    static std::string pathToUtf8(const std::filesystem::path &p) {
        auto u8 = p.u8string();
        return std::string(reinterpret_cast<const char *>(u8.data()), u8.size());
    }

    static std::filesystem::path utf8ToPath(std::string_view s) {
        return std::filesystem::path(
            std::u8string_view(reinterpret_cast<const char8_t *>(s.data()), s.size()));
    }

    static std::optional<std::string> percentDecode(std::string_view src) {
        auto hex = [](char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            return -1;
        };
        std::string out;
        out.reserve(src.size());
        for (std::size_t i = 0; i < src.size(); ++i) {
            if (src[i] == '%') {
                if (i + 2 >= src.size())
                    return std::nullopt;
                int hi = hex(src[i + 1]);
                int lo = hex(src[i + 2]);
                if (hi < 0 || lo < 0)
                    return std::nullopt;
                char decoded = static_cast<char>((hi << 4) | lo);
                if (decoded == '\0')
                    return std::nullopt;
                out.push_back(decoded);
                i += 2;
            } else {
                if (src[i] == '\0')
                    return std::nullopt;
                out.push_back(src[i]);
            }
        }
        return out;
    }

    static std::filesystem::path resourceRoot(const std::filesystem::path &executable = {}) {
        std::error_code ec;
        if (!executable.empty()) {
            auto lexBase = executable.lexically_normal().parent_path();
            if (lexBase.filename() == "MacOS" && lexBase.parent_path().filename() == "Contents") {
                auto resources = lexBase.parent_path() / "Resources";
                if (std::filesystem::exists(resources, ec))
                    return resources;
            }
            auto canon = std::filesystem::weakly_canonical(executable, ec);
            auto base = (ec ? executable : canon).parent_path();
            if (base.filename() == "MacOS") {
                auto resources = base.parent_path() / "Resources";
                if (std::filesystem::exists(resources, ec))
                    return resources;
            }
            if (!base.empty() && std::filesystem::exists(base, ec))
                return base;
        }
        auto cwd = std::filesystem::current_path(ec);
        return ec ? std::filesystem::path{} : cwd;
    }

    static std::filesystem::path resolve(const std::filesystem::path &baseDir,
                                         const std::filesystem::path &relative) {
        if (relative.is_absolute())
            return relative;
        return baseDir.empty() ? relative : (baseDir / relative);
    }

    /// Sandboxed relative path resolution for untrusted asset references (glTF URIs, mtllib, textures).
    /// Rejects empty baseDir, NUL bytes, absolute/rooted/drive-relative/UNC paths, `..` escapes,
    /// and symlink escapes outside baseDir. Normalizes Windows `\` separators to `/`.
    static std::optional<std::filesystem::path> resolveWithin(const std::filesystem::path &baseDir,
                                                              std::string_view rawRel,
                                                              bool uriEncoded = false) {
        if (baseDir.empty() || rawRel.empty())
            return std::nullopt;
        std::string normalized;
        if (uriEncoded) {
            auto decoded = percentDecode(rawRel);
            if (!decoded)
                return std::nullopt;
            normalized = std::move(*decoded);
        } else {
            if (rawRel.find('\0') != std::string_view::npos)
                return std::nullopt;
            normalized.assign(rawRel);
        }
        for (char &c : normalized) {
            if (c == '\\')
                c = '/';
        }
        if (normalized.empty() || normalized.front() == '/')
            return std::nullopt;
        if (normalized.size() >= 2 &&
            std::isalpha(static_cast<unsigned char>(normalized[0])) && normalized[1] == ':')
            return std::nullopt;

        std::filesystem::path rel = utf8ToPath(normalized);
        if (rel.is_absolute() || rel.has_root_name() || rel.has_root_directory())
            return std::nullopt;

        int depth = 0;
        for (const auto &part : rel) {
            if (part == "..") {
                if (--depth < 0)
                    return std::nullopt;
            } else if (!part.empty() && part != ".") {
                ++depth;
            }
        }

        std::error_code ec;
        auto canonBase = std::filesystem::weakly_canonical(baseDir, ec);
        if (ec || canonBase.empty())
            return std::nullopt;
        auto canonCandidate = std::filesystem::weakly_canonical(canonBase / rel, ec);
        if (ec || canonCandidate.empty())
            return std::nullopt;

        auto baseIt = canonBase.begin();
        auto candIt = canonCandidate.begin();
        while (baseIt != canonBase.end()) {
            if (baseIt->empty() || *baseIt == ".") {
                ++baseIt;
                continue;
            }
            while (candIt != canonCandidate.end() && (candIt->empty() || *candIt == "."))
                ++candIt;
            if (candIt == canonCandidate.end() || *baseIt != *candIt)
                return std::nullopt;
            ++baseIt;
            ++candIt;
        }
        return canonCandidate;
    }
};
} // namespace sos
