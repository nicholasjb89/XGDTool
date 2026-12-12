#ifndef XGDTOOL_TITLE_DATABASE_H
#define XGDTOOL_TITLE_DATABASE_H

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// Read-only local x360db index. No network access and no dependency on the GUI.
class TitleDatabase {
public:
    static std::filesystem::path default_path();
    static constexpr std::size_t max_bytes = 32 * 1024 * 1024;
    // Validate a staged replacement before installing it.
    static bool install_json(const std::filesystem::path& path,
                             const std::string& content,
                             std::size_t& records, std::string& error);

    // A failed reload leaves the previous valid index intact.
    bool load(const std::filesystem::path& path, std::string& error);
    std::size_t size() const { return records_.size(); }
    std::optional<std::string> lookup(const std::string& title_id,
                                      const std::string& media_id = "") const;

private:
    struct Record {
        std::string id;
        std::string title;
        std::vector<std::string> alternative_ids;
        std::vector<std::string> media_ids;
    };
    std::vector<Record> records_;
};

#endif
