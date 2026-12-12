#include <algorithm>
#include <system_error>
#include <functional>

#include "Utils/StringUtils.h"
#include "InputHelper/InputHelper.h"

namespace {
std::string lower_filename(const std::filesystem::path& path)
{
    const auto raw = path.filename().u8string();
    std::string name(reinterpret_cast<const char*>(raw.data()), raw.size());
    for (char& c : name)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return name;
}
}

bool InputHelper::has_extension(const std::filesystem::path& path, const std::string& extension)
{
    return lower_filename(path.extension()) == extension;
}

bool InputHelper::is_extracted_dir(const std::filesystem::path& path)
{
    for (const auto& entry : std::filesystem::directory_iterator(path))
    {
        const auto name = lower_filename(entry.path());
        if ((name == "default.xex" || name == "default.xbe") && entry.is_regular_file())
            return true;
    }
    return false;
}

FileType InputHelper::get_filetype(const std::filesystem::path& path)
{
    if (has_extension(path, ".iso")) return FileType::ISO;
    if (has_extension(path, ".zar")) return FileType::ZAR;
    if (has_extension(path, ".cso")) return FileType::CSO;
    if (has_extension(path, ".cci")) return FileType::CCI;
    if (has_extension(path, ".xbe")) return FileType::XBE;
    return FileType::UNKNOWN;
}

std::vector<InputHelper::InputInfo> InputHelper::discover_inputs(const std::filesystem::path& root)
{
    namespace fs = std::filesystem;
    std::vector<InputInfo> found;
    if (root.empty())
        return found;

    auto add = [&](FileType type, std::vector<fs::path> paths, std::string error = {}) {
        // Canonicalize selected aliases and split sets, without requiring
        // a missing or unreadable input to become readable.
        for (auto& path : paths)
        {
            std::error_code ec;
            auto resolved = fs::weakly_canonical(path, ec);
            if (!ec)
                path = std::move(resolved);
        }
        for (const auto& input : found)
            if (input.paths == paths)
                return;
        found.push_back({type, std::move(paths), std::move(error)});
    };

    std::function<void(const fs::path&, unsigned, bool)> scan;
    scan = [&](const fs::path& path, unsigned depth, bool explicit_selection) {
        try
        {
            if (!explicit_selection && fs::is_symlink(fs::symlink_status(path)))
                return; // Do not follow recursive directory aliases or loops.
            if (fs::is_directory(path))
            {
                // A .data directory is one package, never its containing
                // title/content directory (which may have multiple discs).
                if (has_extension(path, ".data"))
                {
                    add(FileType::GoD, {path});
                    return;
                }
                if (is_extracted_dir(path))
                {
                    add(FileType::DIR, {path});
                    return;
                }
                if (depth >= 10)
                    return;

                std::vector<fs::path> children;
                for (const auto& entry : fs::directory_iterator(path))
                    children.push_back(entry.path());
                std::sort(children.begin(), children.end());
                for (const auto& child : children)
                    scan(child, depth + 1, false);
                return;
            }
            if (fs::is_regular_file(path))
            {
                const auto type = get_filetype(path);
                if (type != FileType::UNKNOWN)
                {
                    // Nested loose XBE files are not disc images; a root
                    // default.xbe is already represented by its directory.
                    if (type == FileType::XBE && !explicit_selection)
                        return;
                    add(type, find_split_filepaths(path));
                    return;
                }
            }
            if (explicit_selection)
                add(FileType::UNKNOWN, {path}, "Unsupported or missing input");
        }
        catch (const std::exception& e)
        {
            add(FileType::UNKNOWN, {path}, e.what());
        }
    };

    // A trailing separator or explicitly selected symlink must not hide
    // the package extension. Canonicalize before classifying the root.
    std::error_code ec;
    const auto resolved = fs::weakly_canonical(root, ec);
    scan(ec ? root : resolved, 0, true);
    if (found.empty())
        add(FileType::UNKNOWN, {root}, "No supported game inputs found");
    return found;
}

std::vector<std::filesystem::path> InputHelper::find_split_filepaths(const std::filesystem::path& in_filepath) 
{
    std::string extension = in_filepath.extension().string();
    std::filesystem::path stem = in_filepath.stem();
    std::string stem_str = stem.string();

    if (stem_str.size() > 2) 
    {
        std::string subextension = stem_str.substr(stem_str.size() - 2);
        if (subextension == ".1" || subextension == ".2") 
        {
            std::string base_filename = stem_str.substr(0, stem_str.size() - 2);
            std::filesystem::path base_path = in_filepath.parent_path() / base_filename;

            if (subextension == ".1") 
            {
                std::filesystem::path in_filepath1 = in_filepath;
                std::filesystem::path in_filepath2 = base_path.string() + ".2" + extension;
                if (std::filesystem::exists(in_filepath2)) 
                {
                    return { in_filepath1, in_filepath2 };
                }
            } 
            else if (subextension == ".2") 
            {
                std::filesystem::path in_filepath1 = base_path.string() + ".1" + extension;
                std::filesystem::path in_filepath2 = in_filepath;
                if (std::filesystem::exists(in_filepath1)) 
                {
                    return { in_filepath1, in_filepath2 };
                } 
                else 
                {
                    throw XGDException(ErrCode::FS_EXISTS, HERE(), "Missing first part of split file: " + in_filepath.string());
                }
            }
        }
    }
    return { in_filepath };
}

namespace {
// C++17 returns std::string from u8string(); C++20 returns std::u8string.
// Preserve the UTF-8 bytes for our existing std::string operations.
std::string path_utf8(const std::filesystem::path& path)
{
    const auto bytes = path.u8string();
    return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

// Case-insensitive ASCII matching also protects portable libraries copied
// between Linux and Windows. Match dangling symlinks as occupied names.
std::string ascii_lower(std::string value)
{
    for (char& c : value)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return value;
}

bool occupied(const std::filesystem::path& path, bool split_family)
{
    namespace fs = std::filesystem;
    if (fs::exists(fs::symlink_status(path)))
        return true;
    const auto parent = path.parent_path();
    if (!fs::exists(parent))
        return false;
    const auto name = ascii_lower(path_utf8(path.filename()));
    const auto prefix = ascii_lower(path_utf8(path.stem())) + ".";
    const auto extension = ascii_lower(path_utf8(path.extension()));
    for (const auto& entry : fs::directory_iterator(parent))
    {
        const auto other = ascii_lower(path_utf8(entry.path().filename()));
        if (other == name)
            return true;
        // Writers may first create title.1.iso/cci/cso and rename it.
        // Reserve all numbered variants, including zero-padded ones.
        if (split_family && other.size() > prefix.size() + extension.size() &&
            other.compare(0, prefix.size(), prefix) == 0 &&
            other.compare(other.size() - extension.size(), extension.size(), extension) == 0)
        {
            const auto number = other.substr(prefix.size(),
                other.size() - prefix.size() - extension.size());
            if (std::all_of(number.begin(), number.end(),
                            [](char c) { return c >= '0' && c <= '9'; }))
                return true;
        }
    }
    return false;
}
} // namespace

void InputHelper::require_unused_output(const std::filesystem::path& path, bool split_family)
{
    if (occupied(path, split_family))
        throw XGDException(ErrCode::FS_EXISTS, HERE(),
                           "Output already exists; refusing to overwrite: " + path.string());
}

std::filesystem::path InputHelper::get_output_path(const std::filesystem::path& out_directory, TitleHelper& title_helper)
{
    std::filesystem::path out_path = out_directory;

    switch (output_settings_.file_type)
    {
        case FileType::DIR:
            out_path /= title_helper.folder_name();
            break;
        case FileType::ISO:
            if (!output_settings_.xemu_paths && title_helper.platform() != Platform::X360) 
            {
                out_path /= title_helper.folder_name();
            } 
            if (title_helper.platform() == Platform::X360)
                out_path /= std::filesystem::u8path(title_helper.iso_name() + ".iso");
            else
                out_path /= title_helper.iso_name() + ".iso";
            break;
        case FileType::CCI:
            out_path /= title_helper.folder_name();
            out_path /= title_helper.iso_name() + ".cci";
            break;
        case FileType::CSO:
            out_path /= title_helper.folder_name();
            out_path /= title_helper.iso_name() + ".cso";
            break;
        case FileType::ZAR:
            out_path /= title_helper.iso_name() + ".zar";
            break;
        case FileType::XBE:
            out_path /= "default.xbe";
            break;
        case FileType::GoD:
            out_path /= title_helper.god_folder_name();
            break;
        default:
            throw XGDException(ErrCode::MISC, HERE(), "Invalid output file type");
    }
    const bool split_family = output_settings_.file_type == FileType::ISO ||
        output_settings_.file_type == FileType::CCI || output_settings_.file_type == FileType::CSO;
    if (output_settings_.file_type == FileType::ISO &&
        title_helper.platform() == Platform::X360 && occupied(out_path, true))
    {
        // A second release may share the same display title. Try one
        // deterministic release-specific name, then refuse further collisions.
        const auto alternate = path_utf8(out_path.stem()) + title_helper.release_suffix() +
            path_utf8(out_path.extension());
        out_path = out_path.parent_path() / std::filesystem::u8path(alternate);
    }
    require_unused_output(out_path, split_family);
    return out_path;
}

OutputSettings InputHelper::get_auto_output_settings(const AutoFormat auto_format) 
{
    OutputSettings output_settings;

    switch (auto_format) 
    {
        case AutoFormat::OGXBOX:
            output_settings.file_type = FileType::DIR;
            output_settings.allowed_media_patch = true;
            output_settings.rename_xbe = true;
            break;
        case AutoFormat::XBOX360:
            output_settings.file_type = FileType::GoD;
            output_settings.scrub_type = ScrubType::FULL;
            break;
        case AutoFormat::XENIA:
        case AutoFormat::XEMU:
            output_settings.file_type = FileType::ISO;
            output_settings.scrub_type = ScrubType::FULL;
            output_settings.attach_xbe = false;
            output_settings.allowed_media_patch = false;
            output_settings.split = false;
            output_settings.xemu_paths = true;
            break;
        default:
            break;
    }

    return output_settings;
}

void InputHelper::remove_duplicate_infos(std::vector<InputInfo>& input_infos)
{
    std::vector<InputInfo> unique;
    for (auto& item : input_infos)
    {
        if (std::none_of(unique.begin(), unique.end(), [&](const InputInfo& other) {
                return other.paths == item.paths;
            }))
            unique.push_back(std::move(item));
    }
    input_infos.swap(unique);
}
