#include <regex>
#include <algorithm>
#include <memory>
#include "TitleHelper/UnityResponse.h"

#include <curl/curl.h>
#include <nlohmann/json.hpp>
#include <openssl/sha.h>

#include "Utils/StringUtils.h"
#include "Utils/EndianUtils.h"
#include "TitleHelper/TitleHelper.h"
#include "TitleHelper/TitleDatabase.h"

#ifndef min
    #define min(a, b) ((a) < (b) ? (a) : (b))
#endif

namespace {
constexpr size_t max_metadata_bytes = 32 * 1024 * 1024;
constexpr size_t max_icon_bytes = 1024 * 1024;

struct DownloadBuffer {
    std::string data;
    size_t limit;
};

size_t append_response(char* contents, size_t size, size_t count, void* user)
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

bool download_metadata(const std::string& url, size_t limit, std::string& response)
{
    response.clear();
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
    if (!curl)
        return false;
    DownloadBuffer buffer{{}, limit};
    curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl.get(), CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl.get(), CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl.get(), CURLOPT_CONNECTTIMEOUT_MS, 3000L);
    curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT_MS, 10000L);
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
} // namespace

TitleHelper::TitleHelper(std::shared_ptr<ImageReader> image_reader, bool offline_mode) 
    : offline_mode_(offline_mode), image_reader_(image_reader) 
{
    initialize();
}

TitleHelper::TitleHelper(const std::filesystem::path& in_dir_path, bool offline_mode) 
    : offline_mode_(offline_mode), in_dir_path_(in_dir_path) 
{
    initialize();
}

void TitleHelper::initialize() 
{
    std::unique_ptr<ExeTool> exe_tool{nullptr};

    if (image_reader_)
    {
        exe_tool = std::make_unique<ExeTool>(*image_reader_, image_reader_->executable_entry().path); 
    }
    else
    {
        for (const auto& entry : std::filesystem::directory_iterator(in_dir_path_)) 
        {
            if (entry.is_regular_file() && StringUtils::case_insensitive_search(entry.path().string(), "default.xex")) 
            {
                exe_tool = std::make_unique<ExeTool>(entry.path());
                break;
            } 
            else if (entry.is_regular_file() && StringUtils::case_insensitive_search(entry.path().string(), "default.xbe")) 
            {
                exe_tool = std::make_unique<ExeTool>(entry.path());
                break;
            }
        }
    }

    if (!exe_tool) 
    {
        throw XGDException(ErrCode::MISC, HERE(), "No executable found.");
    }

    xex_cert_ = exe_tool->xex_cert();
    xbe_cert_ = exe_tool->xbe_cert();
    title_id_ = exe_tool->title_id();
    platform_ = exe_tool->platform();

    // Local metadata is available even in offline mode. Do not contact
    // a network service for title naming when the local index has a match.
    bool initialized = platform_ == Platform::X360 && set_x360_titles_local(*exe_tool);

    if (!initialized && !offline_mode_)
    {
        try
        {
            switch (platform_)
            {
                case Platform::X360:
                    initialized = set_x360_titles_online(*exe_tool);
                    break;
                case Platform::OGX:
                    initialized = set_ogx_titles_online(*exe_tool);
                    break;
                default:
                    break;
            }
        }
        catch (const std::exception& error)
        {
            XGDLog(Debug) << "Optional online metadata unavailable: " << error.what() << "\n";
        }
        if (!initialized)
            XGDLog() << "Online title lookup unavailable; using offline naming.\n";
    }

    if (!initialized) 
    {
        initialize_offline(*exe_tool);
    }

    XGDLog(Debug) << "Title information retrieved for: " << title_name_ << XGDLog::Endl;
}

void TitleHelper::initialize_offline(ExeTool& exe_tool) 
{
    if (platform_ == Platform::X360)
    {
        // A dashboard content directory such as 00004000 is not a title.
        apply_x360_title(exe_tool, StringUtils::uint32_to_hex_string(title_id_));
        return;
    }
    if (image_reader_) 
    {
        title_name_ = image_reader_->name();
    }
    else 
    {
        title_name_ = in_dir_path_.filename().string();
    }

    size_t t_pos = min(title_name_.find(" ("), title_name_.find(" ["));
    if (t_pos != std::string::npos) 
    {
        title_name_ = title_name_.substr(0, t_pos);
    }

    clean_title_name(title_name_);

    folder_name_ = title_name_;
    god_folder_name_ = title_name_;
    iso_name_ = title_name_;
    utf16_title_name_ = StringUtils::utf8_to_utf16(title_name_);

    unique_name_ = create_unique_name(exe_tool.xex_cert());
    folder_name_ = folder_name_.substr(0, 42);
    god_folder_name_ = god_folder_name_.substr(0, 31) + " [" + StringUtils::uint32_to_hex_string(exe_tool.title_id()) + "]";
    iso_name_ = iso_name_.substr(0, 36);

    if (utf16_title_name_.size() > 40) {
        utf16_title_name_.resize(40);
    }
}

bool TitleHelper::set_ogx_titles_online(ExeTool& exe_tool) 
{
    std::string json_string;
    if (!download_metadata(REPACK_LIST_URL, max_metadata_bytes, json_string))
        return false;
    const auto json = nlohmann::json::parse(json_string, nullptr, false);
    if (!json.is_array())
        return false;

    std::stringstream title_id_ss;
    title_id_ss << std::hex << std::setw(8) << std::setfill('0') << std::uppercase << exe_tool.xbe_cert().title_id;
    std::string title_id_str = title_id_ss.str();

    std::stringstream version_ss;
    version_ss << std::hex << std::setw(8) << std::setfill('0') << std::uppercase << exe_tool.xbe_cert().cert_version;
    std::string version_str = version_ss.str();

    std::string region_str;

    switch (exe_tool.xbe_cert().region_code) 
    {
        case 0x00000001:
            region_str = "USA";
            break;
        case 0x00000002:
            region_str = "JPN";
            break;
        case 0x00000004:
            region_str = "PAL";
            break;
        case 0x00000007:
            region_str = "GLO";
            break;
        case 0x80000000:
            region_str = "DBG";
            break;
        default:
            break;
    }

    if (!region_str.empty()) 
    {
        for (const auto& entry : json) 
        {
            if (entry["Title ID"] == title_id_str && entry["Version"] == version_str && entry["Region"] == region_str) 
            {
                title_name_ = entry["XBE Title"];
                iso_name_ = entry["ISO Name"];
                folder_name_ = entry["Folder Name"];
                break;
            }
        }
    }
    if (title_name_.empty() && !region_str.empty()) 
    {
        for (const auto& entry : json) 
        {
            if (entry["Title ID"] == title_id_str && entry["Region"] == region_str) 
            {
                title_name_ = entry["XBE Title"];
                iso_name_ = entry["ISO Name"];
                folder_name_ = entry["Folder Name"];
                break;
            }
        }
    }
    if (title_name_.empty()) 
    {
        for (const auto& entry : json) 
        {
            if (entry["Title ID"] == title_id_str) 
            {
                title_name_ = entry["XBE Title"];
                iso_name_ = entry["ISO Name"];
                folder_name_ = entry["Folder Name"];
                break;
            }
        }
    }
    if (title_name_.empty()) 
    {
        return false;
    }

    size_t cut_len = sizeof(" (RGN)") - 1;
    if (title_name_.size() > cut_len) 
    {
        title_name_ = title_name_.substr(0, title_name_.size() - cut_len);
    }

    utf16_title_name_ = StringUtils::utf8_to_utf16(title_name_);
    unique_name_ = create_unique_name(exe_tool.xex_cert());
    god_folder_name_ = title_name_;
    god_folder_name_ = god_folder_name_.substr(0, 31) + " [" + StringUtils::uint32_to_hex_string(title_id_) + "]";

    return true;
}

bool TitleHelper::set_x360_titles_local(ExeTool& exe_tool)
{
    TitleDatabase database;
    std::string error;
    if (!database.load(TitleDatabase::default_path(), error))
    {
        XGDLog(Debug) << "Local title database unavailable: " << error << "\n";
        return false;
    }

    const auto title_id = StringUtils::uint32_to_hex_string(title_id_);
    // The execution-info struct is read as raw big-endian XEX bytes.
    // Normalize a copy; other consumers still expect the original struct.
    uint32_t host_media_id = xex_cert_.media_id;
    EndianUtils::big_32(host_media_id);
    const auto media_id = StringUtils::uint32_to_hex_string(host_media_id);
    const auto title = database.lookup(title_id, media_id);
    if (!title)
    {
        XGDLog(Debug) << "No unambiguous local title for " << title_id << "\n";
        return false;
    }

    apply_x360_title(exe_tool, *title);
    XGDLog() << "Local title database: " << title_id << " -> " << title_name_ << "\n";
    return true;
}

bool TitleHelper::set_x360_titles_online(ExeTool& exe_tool) 
{
    title_id_ = exe_tool.title_id();

    std::string name = unity_get_title_name(title_id_);
    if (name.empty())
        return false;

    apply_x360_title(exe_tool, name);
    XGDLog() << "XboxUnity title: " << StringUtils::uint32_to_hex_string(title_id_)
             << " -> " << title_name_ << "\n";
    return true;
}

namespace {
std::string safe_title(std::string name, const std::string& fallback)
{
    for (char& ch : name)
    {
        if (static_cast<unsigned char>(ch) < 32 ||
            static_cast<unsigned char>(ch) == 127 ||
            std::string("<>:\"/\\|?*").find(ch) != std::string::npos)
            ch = '_';
    }
    auto first = name.find_first_not_of(" .");
    if (first == std::string::npos)
        return fallback;
    name = name.substr(first, name.find_last_not_of(" .") - first + 1);

    // Windows also reserves device names followed by extensions.
    std::string stem = name.substr(0, name.find('.'));
    const auto last = stem.find_last_not_of(' ');
    if (last != std::string::npos)
        stem.erase(last + 1);
    for (char& ch : stem)
        if (ch >= 'a' && ch <= 'z')
            ch = static_cast<char>(ch - 'a' + 'A');
    if (!StringUtils::safe_string(stem) || stem == "CONIN$" || stem == "CONOUT$" ||
        stem == "COM\xC2\xB9" || stem == "COM\xC2\xB2" || stem == "COM\xC2\xB3" ||
        stem == "LPT\xC2\xB9" || stem == "LPT\xC2\xB2" || stem == "LPT\xC2\xB3")
        name = "_" + name;
    return name;
}

std::string bounded_title(const std::string& name, size_t limit,
                          const std::string& suffix, const std::string& fallback)
{
    // Reserve room before truncating so disc numbers and IDs never disappear.
    auto base = StringUtils::truncate_utf8(name, limit - suffix.size() + 1);
    return safe_title(base, fallback) + suffix;
}
} // namespace

std::string TitleHelper::release_suffix() const
{
    uint32_t media_id = xex_cert_.media_id;
    EndianUtils::big_32(media_id);
    return " [" + StringUtils::uint32_to_hex_string(title_id_) + "-" +
        StringUtils::uint32_to_hex_string(media_id) + "]";
}

void TitleHelper::apply_x360_title(ExeTool& exe_tool, const std::string& name)
{
    const auto id = StringUtils::uint32_to_hex_string(title_id_);
    const auto base = safe_title(name, id);
    std::string disc_suffix;
    if (xex_cert_.disc_count > 1 && xex_cert_.disc_number > 0 &&
        xex_cert_.disc_number <= xex_cert_.disc_count)
    {
        disc_suffix = " (Disc " + std::to_string(xex_cert_.disc_number) + ")";
    }

    title_name_ = bounded_title(base, 40, "", id);
    iso_name_ = bounded_title(base, 36, disc_suffix, id);
    folder_name_ = bounded_title(base, 42, disc_suffix, id);
    god_folder_name_ = bounded_title(base, 42, disc_suffix + " [" + id + "]", id);

    unique_name_ = create_unique_name(exe_tool.xex_cert());
    utf16_title_name_ = StringUtils::utf8_to_utf16(title_name_);
    if (utf16_title_name_.size() > 40)
        utf16_title_name_.resize(40);
}

const std::vector<char>& TitleHelper::title_icon()
{
    if (!icon_attempted_ && !offline_mode_)
    {
        icon_attempted_ = true;
        try
        {
            unity_get_title_icon(title_id_, title_icon_data_);
        }
        catch (const std::exception& error)
        {
            XGDLog(Debug) << "Optional title icon unavailable: " << error.what() << "\n";
        }
    }
    return title_icon_data_;
}

std::string TitleHelper::unity_get_title_name(uint32_t title_id)
{
    std::string response;
    if (!download_metadata(UNITY_URL_PREFIX + StringUtils::uint32_to_hex_string(title_id),
                           max_metadata_bytes, response))
        return {};
    uint32_t media_id = xex_cert_.media_id;
    EndianUtils::big_32(media_id);
    return UnityResponse::title_name(response, StringUtils::uint32_to_hex_string(media_id));
}

bool TitleHelper::unity_get_title_icon(uint32_t title_id, std::vector<char>& icon_data)
{
    std::string response;
    if (!download_metadata("https://xboxunity.net/Resources/Lib/Icon.php?tid=" +
                           StringUtils::uint32_to_hex_string(title_id), max_icon_bytes, response))
        return false;
    const std::string png_signature("\x89PNG\r\n\x1a\n", 8);
    if (response.compare(0, png_signature.size(), png_signature) != 0)
        return false;
    icon_data.assign(response.begin(), response.end());
    return true;
}

// Games on Demand

template <typename T>
void TitleHelper::write_little_endian(std::ostream& os, T value) 
{
    for (size_t i = 0; i < sizeof(T); ++i) 
    {
        os.put(static_cast<char>(value & 0xFF));
        if (sizeof(T) > 1) 
        {
            value >>= 8;
        }
    }
}

std::string TitleHelper::create_unique_name(const Xex::ExecutionInfo& xex_cert) 
{
    std::ostringstream ss;
    write_little_endian(ss, xex_cert.title_id);
    write_little_endian(ss, xex_cert.media_id);
    write_little_endian(ss, xex_cert.disc_number);
    write_little_endian(ss, xex_cert.disc_count);

    std::string data = ss.str();

    unsigned char hash[SHA_DIGEST_LENGTH];
    SHA1(reinterpret_cast<const unsigned char*>(data.c_str()), data.size(), hash);

    std::ostringstream hex_stream;
    for (size_t i = 0; i < SHA_DIGEST_LENGTH / 2; ++i) 
    {
        hex_stream << std::setw(2) << std::setfill('0') << std::hex << static_cast<int>(hash[i]);
    }

    std::string unique_name = hex_stream.str();
    std::transform(unique_name.begin(), unique_name.end(), unique_name.begin(), ::toupper);

    return unique_name;
}

void TitleHelper::clean_title_name(std::string& title) 
{
    std::regex parenr_regex(R"(\(.*?\))");
    std::string result = std::regex_replace(title, parenr_regex, "");
    std::regex space_regex(R"(\s{2,})");
    result = std::regex_replace(result, space_regex, " ");
    title = result;
}