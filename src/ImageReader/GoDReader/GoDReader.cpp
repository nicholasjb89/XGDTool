#include "InputHelper/ProcessingControl.h"
#include <cstring>
#include <algorithm>
#include <numeric>
#include <limits>

#include "XGD.h"
#include "Utils/StringUtils.h"
#include "ImageReader/GoDReader/GoDReader.h"

GoDReader::GoDReader(const std::vector<std::filesystem::path>& in_god_directory) 
    : in_god_directory_(in_god_directory.front()) 
{
    populate_data_files(in_god_directory_, 5);

    if (in_god_data_paths_.empty())
    {
        throw XGDException(
            ErrCode::ISO_INVALID,
            HERE(),
            "No GoD data files found."
        );
    }

    std::sort(in_god_data_paths_.begin(), in_god_data_paths_.end(), [](const auto& a, const auto& b) 
    {
        return StringUtils::to_lower(a.filename().string()) <
               StringUtils::to_lower(b.filename().string());
    });

    // Apply the same numbering and package containment rules to both
    // standard and Enhanced GDF layouts before opening any fragments.
    const auto data_dir = in_god_data_paths_.front().parent_path();
    for (size_t i = 0; i < in_god_data_paths_.size(); ++i)
    {
        const auto number = std::to_string(i);
        const auto expected = "data" + std::string(number.size() < 4 ? 4 - number.size() : 0, '0') + number;
        const auto& path = in_god_data_paths_[i];
        if (path.parent_path() != data_dir || StringUtils::to_lower(path.filename().string()) != expected)
            throw XGDException(ErrCode::ISO_INVALID, HERE(),
                "Missing, unexpected or mixed SVOD data fragment: " + path.string());
    }

    for (const auto& data_path : in_god_data_paths_) 
    {
        in_files_.push_back(std::make_unique<std::ifstream>(data_path, std::ios::binary));
        if (!in_files_.back()->is_open()) 
        {
            throw XGDException(ErrCode::FILE_OPEN, HERE(), data_path.string());
        }
    }

    detect_layout();

    // Each fragment starts with a master hash block. Each subsequent
    // group contains a hash block followed by up to 204 4 KiB data blocks.
    const uint64_t sectors_per_part =
        uint64_t(GoD::DATA_BLOCKS_PER_PART) * GoD::BLOCK_SIZE / Xiso::SECTOR_SIZE;
    const uint64_t full_part_bytes = uint64_t(GoD::BLOCKS_PER_PART) * GoD::BLOCK_SIZE;

    for (size_t i = 0; i < in_god_data_paths_.size(); ++i)
    {
        const auto bytes = std::filesystem::file_size(in_god_data_paths_[i]);
        if (bytes > full_part_bytes || bytes % Xiso::SECTOR_SIZE != 0 ||
            (i + 1 < in_god_data_paths_.size() && bytes != full_part_bytes))
        {
            throw XGDException(ErrCode::ISO_INVALID, HERE(),
                "Invalid SVOD fragment size: " + in_god_data_paths_[i].string());
        }
    }

    const uint64_t last_sectors =
        std::filesystem::file_size(in_god_data_paths_.back()) / Xiso::SECTOR_SIZE;
    constexpr uint64_t hash_sectors = GoD::BLOCK_SIZE / Xiso::SECTOR_SIZE;
    constexpr uint64_t group_data = GoD::DATA_BLOCKS_PER_SHT * hash_sectors;
    constexpr uint64_t group_size = group_data + hash_sectors;
    if (last_sectors <= 2 * hash_sectors)
    {
        throw XGDException(ErrCode::ISO_INVALID, HERE(), "SVOD final fragment has no data.");
    }
    const uint64_t after_master = last_sectors - hash_sectors;
    const uint64_t remainder = after_master % group_size;
    const uint64_t last_data = (after_master / group_size) * group_data +
        (remainder > hash_sectors ? remainder - hash_sectors : 0);
    const uint64_t physical_sectors =
        (in_god_data_paths_.size() - 1) * sectors_per_part + last_data;

    // Enhanced GDF directory entries retain the original disc sector numbers.
    // Its first physical sector is the volume descriptor, not disc sector 32.
    const uint64_t end_sector = enhanced_gdf_
        ? start_data_sector_ + physical_sectors - 2
        : physical_sectors;
    if (end_sector > std::numeric_limits<uint32_t>::max() ||
        physical_sectors < 2 || end_sector == 0)
    {
        throw XGDException(ErrCode::ISO_INVALID, HERE(), "Invalid SVOD sector count.");
    }
    total_sectors_ = static_cast<uint32_t>(end_sector);

    XGDLog(Debug) << "GoD data files opened: " << in_files_.size() << "\n";
    XGDLog(Debug) << "SVOD layout: " << (enhanced_gdf_ ? "Enhanced GDF" : "standard")
                  << ", start data sector: " << start_data_sector_
                  << ", logical end sector: " << total_sectors_ << "\n";
}

GoDReader::~GoDReader() 
{
    for (auto& in_file : in_files_) 
    {
        if (in_file->is_open()) 
        {
            in_file->close();
        }
    }
}

void GoDReader::populate_data_files(const std::filesystem::path& in_directory, int search_depth) 
{
    if (search_depth < 0) 
    {
        return;
    }
    for (const auto& entry : std::filesystem::directory_iterator(in_directory)) 
    {
        ProcessingControl::check_current();
        if (entry.is_symlink())
            continue; // Never mix a package with externally linked fragments.
        if (entry.is_regular_file())
        {
            // Only fragment basenames qualify. A parent directory containing
            // "data" must not turn its companion header into a fragment.
            const auto name = StringUtils::to_lower(entry.path().filename().string());
            if (name.size() == 8 && name.compare(0, 4, "data") == 0 &&
                std::all_of(name.begin() + 4, name.end(),
                            [](char c) { return c >= '0' && c <= '9'; }))
            {
                in_god_data_paths_.push_back(entry.path());
            }
        } 
        else if (entry.is_directory()) 
        {
            populate_data_files(entry.path(), search_depth - 1);
        }
    }
}

void GoDReader::detect_layout()
{
    auto has_magic = [this](uint64_t offset)
    {
        char magic[Xiso::MAGIC_DATA_LEN];
        auto& file = *in_files_.front();
        file.clear();
        file.seekg(offset, std::ios::beg);
        file.read(magic, sizeof(magic));
        const bool matches = !file.fail() &&
            std::memcmp(magic, Xiso::MAGIC_DATA, sizeof(magic)) == 0;
        file.clear();
        return matches;
    };

    const bool standard_magic = has_magic(0x12000);
    const bool enhanced_magic = has_magic(0x2000);

    // A dashboard-installed disc has a CON/LIVE/PIRS header beside its .data
    // directory. Legacy standard-layout directories may omit that header.
    const auto data_dir = in_god_data_paths_.front().parent_path();
    auto header_path = data_dir;
    header_path.replace_extension();
    if (StringUtils::to_lower(data_dir.extension().string()) == ".data" &&
        std::filesystem::is_regular_file(header_path))
    {
        std::ifstream header(header_path, std::ios::binary);
        unsigned char metadata[0x3AD]{};
        header.read(reinterpret_cast<char*>(metadata), sizeof(metadata));
        if (!header.fail() &&
            (std::memcmp(metadata, "CON ", 4) == 0 ||
             std::memcmp(metadata, "LIVE", 4) == 0 ||
             std::memcmp(metadata, "PIRS", 4) == 0) &&
            metadata[0x379] == 0x24)
        {
            enhanced_gdf_ = (metadata[0x391] & 0x40) != 0;
            if (enhanced_gdf_)
            {
                if (!enhanced_magic)
                {
                    throw XGDException(ErrCode::ISO_INVALID, HERE(),
                        "Enhanced GDF flag is set but its volume descriptor is missing.");
                }
                // SVOD start block is a 24-bit little-endian count of 4 KiB blocks.
                const uint32_t start_block = uint32_t(metadata[0x395]) |
                    (uint32_t(metadata[0x396]) << 8) |
                    (uint32_t(metadata[0x397]) << 16);
                start_data_sector_ = uint64_t(start_block) * 2;
                const uint32_t fragment_count = (uint32_t(metadata[0x39D]) << 24) |
                    (uint32_t(metadata[0x39E]) << 16) |
                    (uint32_t(metadata[0x39F]) << 8) |
                    uint32_t(metadata[0x3A0]);
                if (fragment_count != in_god_data_paths_.size())
                {
                    throw XGDException(ErrCode::ISO_INVALID, HERE(),
                        "SVOD header fragment count does not match files on disk.");
                }
                return;
            }
        }
    }

    if (!standard_magic)
    {
        throw XGDException(ErrCode::ISO_INVALID, HERE(),
            enhanced_magic
                ? "Enhanced GDF volume descriptor found but valid companion SVOD metadata is missing."
                : "Unsupported SVOD layout: no standard volume descriptor found.");
    }
}

void GoDReader::read_volume_descriptor(uint64_t offset, size_t size, char* out_buffer)
{
    if (!enhanced_gdf_)
    {
        ImageReader::read_volume_descriptor(offset, size, out_buffer);
        return;
    }

    if (offset > Xiso::SECTOR_SIZE || size > Xiso::SECTOR_SIZE - offset)
    {
        throw XGDException(ErrCode::FILE_READ, HERE(), "Invalid Enhanced GDF descriptor range.");
    }
    if (size == 0)
    {
        return;
    }
    auto& file = *in_files_.front();
    file.seekg(0x2000 + offset, std::ios::beg);
    if (file.fail())
    {
        throw XGDException(ErrCode::FILE_SEEK, HERE());
    }
    file.read(out_buffer, size);
    if (file.fail())
    {
        throw XGDException(ErrCode::FILE_READ, HERE());
    }
}

GoDReader::Remap GoDReader::remap_sector(uint64_t xiso_sector)
{
    if (enhanced_gdf_)
    {
        // Reference: Xenia StfsContainerDevice::BlockToOffsetSVOD.
        // Translate absolute disc-sector numbers to fragment-relative sectors,
        // accounting for the two extra Enhanced GDF descriptor sectors.
        // https://github.com/xenia-project/xenia/blob/master/src/xenia/vfs/devices/stfs_container_device.cc
        if (xiso_sector + 2 < start_data_sector_)
        {
            throw XGDException(ErrCode::FILE_READ, HERE(),
                "Enhanced GDF sector precedes the stored data range: " +
                std::to_string(xiso_sector));
        }
        xiso_sector = xiso_sector + 2 - start_data_sector_;
    }

    uint64_t block_num = (xiso_sector * Xiso::SECTOR_SIZE) / GoD::BLOCK_SIZE;
    uint32_t file_index = static_cast<uint32_t>(block_num / GoD::DATA_BLOCKS_PER_PART);
    uint64_t data_block_within_file = block_num % GoD::DATA_BLOCKS_PER_PART;
    uint32_t hash_index = static_cast<uint32_t>(data_block_within_file / GoD::DATA_BLOCKS_PER_SHT);

    uint64_t remapped_offset = GoD::BLOCK_SIZE; // master hashtable
    remapped_offset += ((hash_index + 1) * GoD::BLOCK_SIZE); // Add subhash table blocks
    remapped_offset += (data_block_within_file * GoD::BLOCK_SIZE); // Add data blocks
    remapped_offset += (xiso_sector * Xiso::SECTOR_SIZE) % GoD::BLOCK_SIZE; // Add offset within data block
    return { remapped_offset, file_index };
}

GoDReader::Remap GoDReader::remap_offset(uint64_t xiso_offset) 
{
    Remap remapped = remap_sector(xiso_offset / Xiso::SECTOR_SIZE);
    remapped.offset += (xiso_offset % Xiso::SECTOR_SIZE);
    return { remapped.offset, remapped.file_index };
}

void GoDReader::read_sector(const uint32_t sector, char* out_buffer)
{
    Remap remap = remap_sector(static_cast<uint64_t>(sector));

    if (remap.file_index >= in_files_.size() ||
        sector >= total_sectors_)
    {
        throw XGDException(
            ErrCode::FILE_READ,
            HERE(),
            "GoD sector out of bounds. Sector: " +
            std::to_string(sector) +
            ", file index: " +
            std::to_string(remap.file_index) +
            ", available files: " +
            std::to_string(in_files_.size())
        );
    }

    auto& file = *in_files_[remap.file_index];

    file.seekg(remap.offset, std::ios::beg);

    if (file.fail())
    {
        throw XGDException(ErrCode::FILE_SEEK, HERE());
    }

    file.read(out_buffer, Xiso::SECTOR_SIZE);

    if (file.fail())
    {
        throw XGDException(ErrCode::FILE_READ, HERE());
    }

    XGDLog(Debug) << "Read sector " << sector
                  << " from file " << remap.file_index
                  << " at offset " << remap.offset << "\n";
}

void GoDReader::read_bytes(
    const uint64_t offset,
    const size_t size,
    char* out_buffer)
{
    if (size == 0)
    {
        return;
    }

    const uint64_t total_bytes =
        static_cast<uint64_t>(total_sectors_) *
        Xiso::SECTOR_SIZE;

    if (offset >= total_bytes ||
        size > total_bytes - offset)
    {
        throw XGDException(
            ErrCode::FILE_READ,
            HERE(),
            "GoD byte range out of bounds. Offset: " +
            std::to_string(offset) +
            ", requested bytes: " +
            std::to_string(size) +
            ", image bytes: " +
            std::to_string(total_bytes)
        );
    }

    uint64_t position = offset;
    size_t remaining = size;
    char buffer[Xiso::SECTOR_SIZE];

    while (remaining > 0)
    {
        const auto sector = position / Xiso::SECTOR_SIZE;
        const auto sector_offset = position % Xiso::SECTOR_SIZE;

        const size_t bytes_to_copy = std::min<size_t>(
            remaining,
            Xiso::SECTOR_SIZE - sector_offset
        );

        read_sector(static_cast<uint32_t>(sector), buffer);

        std::memcpy(
            out_buffer,
            buffer + sector_offset,
            bytes_to_copy
        );

        position += bytes_to_copy;
        out_buffer += bytes_to_copy;
        remaining -= bytes_to_copy;
    }
}
