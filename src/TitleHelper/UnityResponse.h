#pragma once

#include <string>
#include <set>
#include <nlohmann/json.hpp>

namespace UnityResponse {
inline std::string title_name(const std::string& response, const std::string& media_id)
{
    const auto document = nlohmann::json::parse(response, nullptr, false);
    if (!document.is_object())
        return {};
    const auto media = document.find("MediaIDS");
    if (media == document.end() || !media->is_array())
        return {};
    std::set<std::string> matching, all;
    for (const auto& entry : *media)
    {
        if (!entry.is_object())
            continue;
        std::string id;
        const auto mid = entry.find("MediaID");
        if (mid != entry.end() && mid->is_string())
            id = mid->get<std::string>();
        for (char& c : id)
            if (c >= 'a' && c <= 'f')
                c = static_cast<char>(c - 'a' + 'A');
        const auto updates = entry.find("Updates");
        if (updates == entry.end() || !updates->is_array())
            continue;
        for (const auto& update : *updates)
        {
            if (!update.is_object())
                continue;
            const auto field = update.find("Name");
            if (field == update.end() || !field->is_string())
                continue;
            auto name = field->get<std::string>();
            const auto first = name.find_first_not_of(" \t\r\n");
            if (first == std::string::npos)
                continue;
            name = name.substr(first, name.find_last_not_of(" \t\r\n") - first + 1);
            all.insert(name);
            if (id == media_id)
                matching.insert(name);
        }
    }
    const auto& candidates = matching.empty() ? all : matching;
    return candidates.size() == 1 ? *candidates.begin() : std::string{};
}
} // namespace UnityResponse
