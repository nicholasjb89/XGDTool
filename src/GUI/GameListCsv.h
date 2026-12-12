#pragma once

#include <filesystem>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

namespace GameListCsv {
inline std::string path_text(const std::filesystem::path& path)
{
    const auto bytes = path.u8string();
    return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

// Always quote fields so commas, quotes and embedded newlines are preserved.
// Write UTF-8 in binary mode to keep CRLF record endings portable.
inline void write_row(std::ostream& out, const std::vector<std::string>& fields)
{
    bool first = true;
    for (const auto& field : fields)
    {
        if (!first)
            out.put(',');
        first = false;
        out.put('"');
        for (char c : field)
        {
            if (c == '"')
                out.put('"');
            out.put(c);
        }
        out.put('"');
    }
    out << "\r\n";
}

inline const std::vector<std::string>& header()
{
    static const std::vector<std::string> fields{
        "game_title", "title_id", "media_id", "disc_number", "disc_count",
        "source_format", "source_path", "source_parts", "output_path",
        "status", "details"
    };
    return fields;
}
} // namespace GameListCsv
