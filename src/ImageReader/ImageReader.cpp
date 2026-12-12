#include "InputHelper/ProcessingControl.h"
#include <algorithm>
#include <deque>
#include <set>

#include "ImageReader/XisoReader/XisoReader.h"
#include "ImageReader/CCIReader/CCIReader.h"
#include "ImageReader/GoDReader/GoDReader.h"
#include "ImageReader/CSOReader/CSOReader.h"
#include "ImageReader/ImageReader.h"
#include "XGD.h"
#include "Utils/StringUtils.h"

std::shared_ptr<ImageReader> ImageReader::create_instance(FileType in_file_type, const std::vector<std::filesystem::path>& paths) 
{
    switch (in_file_type) 
    {
        case FileType::CCI:
            return std::make_shared<CCIReader>(paths);
        case FileType::ISO:
            return std::make_shared<XisoReader>(paths);
        case FileType::GoD:
            return std::make_shared<GoDReader>(paths);
        case FileType::CSO:
            return std::make_shared<CSOReader>(paths);
        default:
            throw XGDException(ErrCode::ISO_INVALID, HERE(), "Unsupported ImageReader file type");
    }
}

const std::vector<Xiso::DirectoryEntry>& ImageReader::directory_entries() 
{
    if (directory_entries_.empty()) 
    {
        populate_directory_entries(false);
    }
    return directory_entries_;
}

const Xiso::DirectoryEntry& ImageReader::executable_entry() 
{
    if (executable_entry_.path.empty()) 
    {
        populate_directory_entries(true);
    }
    return executable_entry_;
}

Platform ImageReader::platform() 
{
    if (platform_ == Platform::UNKNOWN) 
    {
        if (StringUtils::case_insensitive_search(executable_entry().filename, ".xex"))
        {
            platform_ = Platform::X360;
        }
        else if (StringUtils::case_insensitive_search(executable_entry().filename, ".xbe"))
        {
            platform_ = Platform::OGX;
        }
        else
        {
            throw XGDException(ErrCode::MISC, HERE(), "Unknown platform");
        }
    }
    return platform_;
}

void ImageReader::read_volume_descriptor(uint64_t offset, size_t size, char* out_buffer)
{
    read_bytes(image_offset() + Xiso::MAGIC_OFFSET + offset, size, out_buffer);
}

Xiso::FileTime ImageReader::file_time() 
{
    read_volume_descriptor( Xiso::MAGIC_DATA_LEN + sizeof(uint32_t) * 2, 
                sizeof(Xiso::FileTime), 
                reinterpret_cast<char*>(&file_time_));

    return file_time_;
}

uint64_t ImageReader::total_file_bytes() 
{
    if (total_file_bytes_ == 0) 
    {
        for (const auto& entry : directory_entries()) 
        {
            if (!(entry.header.attributes & Xiso::ATTRIBUTE_DIRECTORY)) 
            {
                total_file_bytes_ += entry.header.file_size;
            }
        }
    }
    return total_file_bytes_;
}

uint32_t ImageReader::max_data_sector() 
{
    if (data_sectors_.empty()) 
    {
        data_sectors();
    }
    return max_data_sector_;
}

const std::unordered_set<uint32_t>& ImageReader::data_sectors() 
{
    if (!data_sectors_.empty()) 
    {
        return data_sectors_;
    }

    populate_data_sectors();

    auto max_data_sector_it = std::max_element(data_sectors_.begin(), data_sectors_.end());
    max_data_sector_ = (max_data_sector_it != data_sectors_.end()) ? *max_data_sector_it : 0;

    std::unordered_set<uint32_t> security_sectors;

    if (platform() == Platform::OGX && get_security_sectors(security_sectors)) 
    {
        for (const auto& sector : security_sectors) 
        {
            data_sectors_.insert(sector);
        }
    }
    else //Image is either Xbox 360 or already scrubbed/rewritten
    {
        for (uint32_t i = static_cast<uint32_t>(image_offset() / Xiso::SECTOR_SIZE); i < max_data_sector_; ++i) 
        {
            data_sectors_.insert(i);
        } 
    }
    return data_sectors_;
}

void ImageReader::validate_extent(uint64_t position, uint64_t size)
{
    if (size == 0)
        return; // Empty files/directories do not reference payload sectors.
    const uint64_t end = uint64_t(total_sectors()) * Xiso::SECTOR_SIZE;
    if (position < stored_data_begin() || position >= end || size > end - position)
        throw XGDException(ErrCode::ISO_INVALID, HERE(), "Filesystem extent out of bounds");
}

Xiso::DirectoryEntry ImageReader::root_directory()
{
    Xiso::DirectoryEntry root{};
    read_volume_descriptor(Xiso::MAGIC_DATA_LEN, sizeof(uint32_t) * 2,
                           reinterpret_cast<char*>(&root.header.start_sector));
    EndianUtils::little_32(root.header.start_sector);
    EndianUtils::little_32(root.header.file_size);
    root.position = uint64_t(root.header.start_sector) * Xiso::SECTOR_SIZE;
    validate_extent(image_offset() + root.position, root.header.file_size);
    if (root.header.file_size < sizeof(Xiso::DirectoryEntry::Header))
        throw XGDException(ErrCode::ISO_INVALID, HERE(), "Invalid root directory size");
    return root;
}

void ImageReader::populate_directory_entries(bool exe_only)
{
    // Commit the cache only after a complete successful traversal. Preview
    // may stop at the executable; it must not erase a valid full cache.
    std::vector<Xiso::DirectoryEntry> parsed;
    std::deque<Xiso::DirectoryEntry> pending{root_directory()};
    std::unordered_set<uint64_t> visited;
    std::set<std::filesystem::path> paths;
    std::unordered_set<uint64_t> directory_tables;
    directory_tables.insert(pending.front().position);

    while (!pending.empty())
    {
        ProcessingControl::check_current();
        auto current = std::move(pending.front());
        pending.pop_front();
        const uint64_t relative = current.offset * sizeof(uint32_t);
        const uint64_t size = current.header.file_size;
        constexpr auto header_size = sizeof(Xiso::DirectoryEntry::Header);
        if (relative > size || header_size > size - relative)
            throw XGDException(ErrCode::ISO_INVALID, HERE(), "Directory node header out of bounds");

        const uint64_t position = image_offset() + current.position + relative;
        if (!visited.insert(position).second)
            throw XGDException(ErrCode::ISO_INVALID, HERE(), "Cyclic or repeated directory node");

        Xiso::DirectoryEntry entry{};
        read_bytes(position, header_size, reinterpret_cast<char*>(&entry.header));
        EndianUtils::little_16(entry.header.left_offset);
        EndianUtils::little_16(entry.header.right_offset);
        EndianUtils::little_32(entry.header.start_sector);
        EndianUtils::little_32(entry.header.file_size);

        // An empty directory emitted by the writer is a padded sector.
        if (entry.header.left_offset == Xiso::PAD_SHORT)
            continue;

        const size_t length = entry.header.name_length;
        if (!length || length > size - relative - header_size)
            throw XGDException(ErrCode::ISO_INVALID, HERE(), "Directory entry name out of bounds");
        entry.filename.resize(length);
        read_bytes(position + header_size, length, entry.filename.data());
        if (entry.filename.find('\0') != std::string::npos)
            throw XGDException(ErrCode::ISO_INVALID, HERE(), "Invalid directory entry name");

        auto queue_link = [&](uint16_t link) {
            if (!link)
                return;
            const uint64_t next = uint64_t(link) * sizeof(uint32_t);
            if (next > size || header_size > size - next)
                throw XGDException(ErrCode::ISO_INVALID, HERE(), "Directory link out of bounds");
            auto sibling = current;
            sibling.offset = link;
            pending.push_back(std::move(sibling));
        };
        queue_link(entry.header.left_offset);
        queue_link(entry.header.right_offset);

        const bool directory = (entry.header.attributes & Xiso::ATTRIBUTE_DIRECTORY) != 0;
        entry.path = current.path / entry.filename;
        entry.position = uint64_t(entry.header.start_sector) * Xiso::SECTOR_SIZE;
        entry.offset = 0;
        validate_extent(image_offset() + entry.position, entry.header.file_size);

        if (exe_only)
        {
            const auto filename = StringUtils::to_lower(entry.filename);
            if (!directory && entry.header.file_size > 0 &&
                (filename == "default.xex" || filename == "default.xbe"))
            {
                executable_entry_ = std::move(entry);
                return;
            }
            continue;
        }

        if (!paths.insert(entry.path).second)
            throw XGDException(ErrCode::ISO_INVALID, HERE(), "Duplicate filesystem path");
        if (directory && entry.header.file_size > 0)
        {
            if (!directory_tables.insert(entry.position).second)
                throw XGDException(ErrCode::ISO_INVALID, HERE(), "Cyclic or repeated directory table");
            pending.push_back(entry);
        }
        // Retain empty files and directories as actual filesystem entries.
        parsed.push_back(std::move(entry));
    }

    if (exe_only)
        throw XGDException(ErrCode::MISC, HERE(), "No executable found in GoD image");

    std::sort(parsed.begin(), parsed.end(), [](const auto& a, const auto& b) {
        const bool a_is_dir = a.header.attributes & Xiso::ATTRIBUTE_DIRECTORY;
        const bool b_is_dir = b.header.attributes & Xiso::ATTRIBUTE_DIRECTORY;
        if (a_is_dir != b_is_dir)
            return a_is_dir > b_is_dir;
        return a.path < b.path;
    });
    directory_entries_.swap(parsed);
}

void ImageReader::populate_data_sectors()
{
    // Use the same checked traversal as listing and reauthoring. In
    // particular, never subtract an unvalidated child offset from a size.
    const auto& entries = directory_entries();
    const auto root = root_directory();
    std::unordered_set<uint32_t> sectors;
    const uint64_t sector_offset = image_offset() / Xiso::SECTOR_SIZE;
    const uint64_t header_sector = sector_offset + Xiso::MAGIC_OFFSET / Xiso::SECTOR_SIZE;
    sectors.insert(static_cast<uint32_t>(header_sector));
    sectors.insert(static_cast<uint32_t>(header_sector + 1));

    auto add_extent = [&](const Xiso::DirectoryEntry& entry) {
        const uint64_t count = (uint64_t(entry.header.file_size) + Xiso::SECTOR_SIZE - 1) /
            Xiso::SECTOR_SIZE;
        const uint64_t first = sector_offset + entry.header.start_sector;
        for (uint64_t i = 0; i < count; ++i)
            sectors.insert(static_cast<uint32_t>(first + i));
    };
    add_extent(root);
    for (const auto& entry : entries)
        add_extent(entry);
    data_sectors_.swap(sectors);
}

bool ImageReader::get_security_sectors(std::unordered_set<uint32_t>& out_security_sectors) 
{
    out_security_sectors.clear();

    if (total_sectors() != Xiso::REDUMP_GAME_SECTORS && total_sectors() != Xiso::REDUMP_TOTAL_SECTORS)
    {
        return false;
    }

    bool compare_mode = false;
    uint32_t sector_offset = static_cast<uint32_t>(image_offset() / Xiso::SECTOR_SIZE);
    bool flag = false;
    uint32_t start = 0;
    const uint32_t end_sector = 0x345B60;

    std::vector<char> sector_buffer(Xiso::SECTOR_SIZE);

    XGDLog() << "Reading security sectors" << XGDLog::Endl;
    
    for (uint32_t sector_index = 0; sector_index <= end_sector; ++sector_index) 
    {
        ProcessingControl::check_current();
        uint32_t current_sector = sector_offset + sector_index;
        read_sector(current_sector, sector_buffer.data());

        bool is_data_sector = data_sectors_.find(current_sector) != data_sectors_.end();
        bool is_empty_sector = true;
        for (auto& byte : sector_buffer) 
        {
            if (byte != 0) 
            {
                is_empty_sector = false;
                break;
            }
        }

        if (is_empty_sector && !flag && !is_data_sector) 
        {
            start = current_sector;
            flag = true;
        } 
        else if (!is_empty_sector && flag) 
        {
            uint32_t end = current_sector - 1;
            flag = false;

            if (end - start == 0xFFF) 
            {
                for (uint32_t i = start; i <= end; ++i) 
                {
                    out_security_sectors.insert(i);
                }
            } 
            else if (compare_mode && (end - start) > 0xFFF) 
            {
                XGDLog().print_progress(100, 100);
                return false;
            }
        }

        XGDLog().print_progress(sector_index, end_sector);
    }
    return true;
}