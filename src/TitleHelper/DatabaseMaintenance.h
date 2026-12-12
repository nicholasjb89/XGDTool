#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <curl/curl.h>
#include "XGDLog.h"
#include "InputHelper/ProcessingControl.h"
#include "TitleHelper/TitleDatabase.h"

namespace MetadataDownload {
struct DownloadBuffer {
    std::string data;
    size_t limit;
};

inline size_t append_response(char* contents, size_t size, size_t count, void* user)
{
    auto& buffer = *static_cast<DownloadBuffer*>(user);
    if (size && count > (buffer.limit - buffer.data.size()) / size)
        return 0;
    const size_t bytes = size * count;
    try {
        buffer.data.append(contents, bytes);
        return bytes;
    } catch (...) {
        // Never unwind a C++ exception through libcurl.
        return 0;
    }
}

inline bool download(const std::string& url, size_t limit, std::string& response, long timeout_ms = 10000L)
{
    ProcessingControl::check_current();
    response.clear();
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
    if (!curl)
        return false;
    DownloadBuffer buffer{{}, limit};
    curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl.get(), CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl.get(), CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl.get(), CURLOPT_CONNECTTIMEOUT_MS, 3000L);
    curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT_MS, timeout_ms);
    curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl.get(), CURLOPT_FAILONERROR, 1L);
    // Keep HTTPS on redirects too; leave certificate verification enabled.
#if LIBCURL_VERSION_NUM >= 0x075500
    curl_easy_setopt(curl.get(), CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(curl.get(), CURLOPT_REDIR_PROTOCOLS_STR, "https");
#else
    curl_easy_setopt(curl.get(), CURLOPT_PROTOCOLS, static_cast<long>(CURLPROTO_HTTPS));
    curl_easy_setopt(curl.get(), CURLOPT_REDIR_PROTOCOLS, static_cast<long>(CURLPROTO_HTTPS));
#endif
    curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, append_response);
    curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &buffer);
    const auto result = curl_easy_perform(curl.get());
    ProcessingControl::check_current();
    long status = 0;
    curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &status);
    if (result != CURLE_OK || status < 200 || status >= 300 || buffer.data.empty())
    {
        XGDLog(Debug) << "Optional metadata download failed: " << curl_easy_strerror(result)
                      << " (HTTP " << status << ")\n";
        return false;
    }
    response.swap(buffer.data);
    return true;
}
} // namespace MetadataDownload

namespace DatabaseMaintenance {
inline constexpr const char* source_url =
    "https://raw.githubusercontent.com/xenia-manager/x360db/main/games.json";

inline bool update(const std::filesystem::path& path, std::size_t& records,
                   std::string& error)
{
    records = 0;
    error.clear();
    if (path.empty()) {
        error = "No local database path available";
        return false;
    }
    try {
        std::string content;
        if (!MetadataDownload::download(source_url, TitleDatabase::max_bytes, content, 30000L)) {
            error = "Database download failed (use --debug for transport details)";
            return false;
        }
        return TitleDatabase::install_json(path, content, records, error);
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}
} // namespace DatabaseMaintenance
