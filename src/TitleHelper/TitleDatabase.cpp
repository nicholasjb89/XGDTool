#include "TitleHelper/TitleDatabase.h"

#include <algorithm>
#include <chrono>
#include <system_error>
#include <cstdlib>
#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace {
using nlohmann::json;

std::string normalize_id(std::string id)
{
    if (id.size() != 8)
        return {};
    for (char& c : id) {
        if (c >= 'a' && c <= 'f')
            c = static_cast<char>(c - 'a' + 'A');
        if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F')))
            return {};
    }
    return id;
}

std::string trim(const std::string& value)
{
    const auto start = value.find_first_not_of(" \t\r\n");
    if (start == std::string::npos)
        return {};
    return value.substr(start, value.find_last_not_of(" \t\r\n") - start + 1);
}

std::vector<std::string> read_ids(const json& record, const char* key)
{
    std::vector<std::string> result;
    const auto field = record.find(key);
    if (field == record.end() || field->is_null())
        return result;
    if (!field->is_array())
        return result;
    for (const auto& value : *field) {
        if (value.is_string()) {
            auto id = normalize_id(value.get<std::string>());
            if (!id.empty())
                result.push_back(std::move(id));
        }
    }
    return result;
}

bool contains_id(const std::vector<std::string>& ids, const std::string& id)
{
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}
} // namespace

std::filesystem::path TitleDatabase::default_path()
{
#ifdef _WIN32
    const wchar_t* data = _wgetenv(L"LOCALAPPDATA");
    if (data && *data)
        return std::filesystem::path(data) / "XGDTool" / "database" / "games.json";
#else
    const char* data = std::getenv("XDG_DATA_HOME");
    if (data && *data && std::filesystem::path(data).is_absolute())
        return std::filesystem::path(data) / "XGDTool" / "database" / "games.json";
    const char* home = std::getenv("HOME");
    if (home && *home)
        return std::filesystem::path(home) / ".local" / "share" / "XGDTool" / "database" / "games.json";
#endif
    return {};
}

bool TitleDatabase::load(const std::filesystem::path& path, std::string& error)
{
    error.clear();
    try {
        if (path.empty())
            throw std::runtime_error("No local database path available");
        // Reject accidentally supplied disc images and unreasonably large indexes.
        if (!std::filesystem::is_regular_file(path))
            throw std::runtime_error("Local database file not found");
        if (std::filesystem::file_size(path) > max_bytes)
            throw std::runtime_error("Local database exceeds 32 MiB");
        std::ifstream input(path, std::ios::binary);
        if (!input)
            throw std::runtime_error("Unable to open local database");
        auto document = json::parse(input);
        if (!document.is_array())
            throw std::runtime_error("Local database must be a JSON array");

        std::vector<Record> parsed;
        for (const auto& item : document) {
            if (!item.is_object())
                continue;
            auto id = item.find("id");
            auto title = item.find("title");
            if (id == item.end() || title == item.end() ||
                !id->is_string() || !title->is_string())
                continue;
            Record record;
            record.id = normalize_id(id->get<std::string>());
            record.title = trim(title->get<std::string>());
            if (record.id.empty() || record.title.empty())
                continue;
            record.alternative_ids = read_ids(item, "alternative_id");
            record.media_ids = read_ids(item, "media_id");
            parsed.push_back(std::move(record));
        }
        if (parsed.empty())
            throw std::runtime_error("Local database contains no valid title records");
        records_.swap(parsed);
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}

bool TitleDatabase::install_json(const std::filesystem::path& path,
                                 const std::string& content,
                                 std::size_t& records, std::string& error)
{
    namespace fs = std::filesystem;
    records = 0;
    error.clear();
    try {
        if (path.empty() || path.filename().empty())
            throw std::runtime_error("No local database path available");
        if (content.empty() || content.size() > max_bytes)
            throw std::runtime_error("Database download is empty or exceeds 32 MiB");
        const auto destination = fs::absolute(path);
        const auto parent = destination.parent_path();
        fs::create_directories(parent);
        const auto status = fs::symlink_status(destination);
        if (fs::exists(status) && !fs::is_regular_file(status))
            throw std::runtime_error("Database destination is not a regular file");

        // Exclusively create staging beside the destination on the same filesystem.
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        struct Staging {
            fs::path path;
            ~Staging() {
                if (!path.empty()) {
                    std::error_code ec;
                    fs::remove_all(path, ec);
                }
            }
        } staging;
        for (unsigned attempt = 0; attempt < 100; ++attempt) {
            const auto candidate = parent / (".xgd-db-" + std::to_string(stamp) +
                                              "-" + std::to_string(attempt));
            if (fs::create_directory(candidate)) {
                staging.path = candidate;
                break;
            }
        }
        if (staging.path.empty())
            throw std::runtime_error("Cannot create database staging directory");
        const auto staged = staging.path / "games.json";
        {
            std::ofstream output(staged, std::ios::binary | std::ios::trunc);
            if (!output)
                throw std::runtime_error("Cannot open staged database for writing");
            output.write(content.data(), static_cast<std::streamsize>(content.size()));
            output.close();
            if (!output)
                throw std::runtime_error("Cannot finish writing staged database");
        }
        TitleDatabase validated;
        if (!validated.load(staged, error))
            return false;
        // Do not remove the old file first, even if rename fails.
        fs::rename(staged, destination);
        records = validated.size();
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}

std::optional<std::string> TitleDatabase::lookup(const std::string& title_id,
                                                 const std::string& media_id) const
{
    const auto id = normalize_id(title_id);
    const auto media = normalize_id(media_id);
    if (id.empty())
        return std::nullopt;

    std::vector<const Record*> matches;
    for (const auto& record : records_) {
        if (record.id == id)
            matches.push_back(&record);
    }
    // An exact Title ID always outranks an alternative ID (e.g. demo/DLC).
    if (matches.empty()) {
        for (const auto& record : records_) {
            if (contains_id(record.alternative_ids, id))
                matches.push_back(&record);
        }
    }
    if (matches.empty())
        return std::nullopt;
    if (!media.empty()) {
        std::vector<const Record*> media_matches;
        for (const auto* record : matches) {
            if (contains_id(record->media_ids, media))
                media_matches.push_back(record);
        }
        if (!media_matches.empty())
            matches.swap(media_matches);
    }
    // Do not guess between conflicting records; identical titles are harmless.
    const auto& title = matches.front()->title;
    for (const auto* record : matches) {
        if (record->title != title)
            return std::nullopt;
    }
    return title;
}
