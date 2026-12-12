#pragma once

#include <filesystem>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>

// Disc and archive names are untrusted. Apply a common portable filename
// policy before creating anything; do not sanitize or silently omit entries.
namespace ExtractionPath {
namespace fs = std::filesystem;

inline std::string utf8(const fs::path& path)
{
    const auto bytes = path.u8string();
    return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

inline std::string lower_ascii(std::string value)
{
    for (char& c : value)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return value;
}

inline void validate_component(std::string_view name)
{
    auto reject = [] { throw std::runtime_error("Unsafe extraction path component"); };
    if (name.empty() || name == "." || name == ".." ||
        name.back() == '.' || name.back() == ' ')
        reject();
    for (unsigned char c : name)
        if (c < 32 || c == 127 ||
            std::string_view("/\\:*?\"<>|").find(static_cast<char>(c)) != std::string_view::npos)
            reject();

    // Windows device names are reserved even with a file extension.
    auto stem = lower_ascii(std::string(name.substr(0, name.find('.'))));
    while (!stem.empty() && stem.back() == ' ')
        stem.pop_back();
    if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul" ||
        stem == "conin$" || stem == "conout$")
        reject();
    if (stem.rfind("com", 0) == 0 || stem.rfind("lpt", 0) == 0)
    {
        const auto digit = stem.substr(3);
        if ((digit.size() == 1 && digit[0] >= '1' && digit[0] <= '9') ||
            digit == "\xC2\xB9" || digit == "\xC2\xB2" || digit == "\xC2\xB3")
            reject();
    }
}

inline fs::path component(std::string_view name)
{
    validate_component(name);
    auto path = fs::u8path(name.begin(), name.end());
    if (path.has_root_path() || path.has_parent_path() || path.filename() != path)
        throw std::runtime_error("Unsafe extraction path component");
    return path;
}

inline void validate_relative(const fs::path& path)
{
    if (path.empty() || path.has_root_path())
        throw std::runtime_error("Unsafe extraction path: expected a relative path");
    for (const auto& part : path)
        validate_component(utf8(part));
}

// All callers extract into an empty, privately owned RC1 staging directory.
// Reject aliases and collisions instead of following or truncating them.
// This is not a sandbox against another process modifying the stage concurrently.
class Destination {
public:
    explicit Destination(const fs::path& root)
    {
        const auto status = fs::symlink_status(root);
        if (!fs::exists(status))
        {
            if (!fs::create_directory(root))
                throw std::runtime_error("Cannot create extraction root");
        }
        else if (!fs::is_directory(status) || !fs::is_empty(root))
            throw std::runtime_error("Extraction root must be an empty directory");
        root_ = fs::canonical(root);
        directories_.insert(fs::path{});
    }

    void create_directory(const fs::path& relative)
    {
        const auto path = reserve(relative);
        if (!fs::create_directory(path))
            throw std::runtime_error("Cannot create extraction directory");
        directories_.insert(relative);
    }

    fs::path new_file(const fs::path& relative)
    {
        return reserve(relative);
    }

private:
    fs::path reserve(const fs::path& relative)
    {
        validate_relative(relative);
        if (!directories_.count(relative.parent_path()))
            throw std::runtime_error("Unsafe extraction path: parent directory not created by this extraction");

        // Verify every ancestor, not just the leaf. Do not follow symlinks.
        auto parent = root_;
        if (!fs::is_directory(fs::symlink_status(parent)))
            throw std::runtime_error("Unsafe extraction path: invalid root");
        for (const auto& part : relative.parent_path())
        {
            parent /= part;
            if (!fs::is_directory(fs::symlink_status(parent)))
                throw std::runtime_error("Unsafe extraction path: invalid parent");
        }
        // Canonical parent must be the exact directory we walked.
        if (fs::canonical(parent) != parent)
            throw std::runtime_error("Unsafe extraction path: redirected parent");

        const auto path = root_ / relative;
        const auto bytes = relative.generic_u8string();
        const auto key = lower_ascii(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        if (!names_.insert(key).second || fs::exists(fs::symlink_status(path)))
            throw std::runtime_error("Extraction path collision");
        return path;
    }

    fs::path root_;
    std::set<fs::path> directories_;
    std::set<std::string> names_;
};
} // namespace ExtractionPath
