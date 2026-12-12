#include <cstring>
#include <thread>

#include "Executable/ExeTool.h"
#include "Utils/StringUtils.h"
#include "ImageExtractor/ImageExtractor.h"
#include "ImageExtractor/ExtractionPath.h"

ImageExtractor::ImageExtractor(ImageReader& image_reader, TitleHelper& title_helper, const bool allowed_media_patch, const bool rename_xbe)
    : image_reader_(image_reader), title_helper_(title_helper), allowed_media_patch_(allowed_media_patch), rename_xbe_(rename_xbe) {}

void ImageExtractor::extract(const std::filesystem::path& out_dir_path) 
{
    const std::vector<Xiso::DirectoryEntry>& dir_entries = image_reader_.directory_entries();
    
    prog_total_ = image_reader_.total_file_bytes();
    prog_processed_ = 0;

    // Check raw names as well as assembled paths: a separator in a raw
    // filename is never a legitimate directory hierarchy.
    for (const auto& entry : dir_entries)
    {
        check_status_flags();
        ExtractionPath::validate_component(entry.filename);
        ExtractionPath::validate_relative(entry.path);
    }

    ExtractionPath::Destination destination(out_dir_path);
    XGDLog() << "Extracting image" << XGDLog::Endl;

    // ImageReader returns directories first in path order, so their
    // parents must have been created before extracting any file.
    for (const auto& entry : dir_entries)
    {
        check_status_flags();
        if (entry.header.attributes & Xiso::ATTRIBUTE_DIRECTORY)
            destination.create_directory(entry.path);
        else
        {
            const auto output = destination.new_file(entry.path);
            if ((allowed_media_patch_ || rename_xbe_) &&
                StringUtils::to_lower(entry.filename) == "default.xbe")
                extract_file_xbe_patch(entry, output);
            else
                extract_file(entry, output);
        }
    }
}

void ImageExtractor::extract_file(const Xiso::DirectoryEntry& dir_entry, const std::filesystem::path& output) 
{
    std::ofstream out_file(output, std::ios::binary);
    if (!out_file.is_open()) 
    {
        throw XGDException(ErrCode::FILE_OPEN, HERE(), "Failed to open file for writing: " + output.string());
    }
    
    size_t bytes_remaining = dir_entry.header.file_size;
    uint64_t read_position = image_reader_.image_offset() + static_cast<uint64_t>(dir_entry.header.start_sector) * Xiso::SECTOR_SIZE;

    std::vector<char> buffer(XGD::BUFFER_SIZE);

    while (bytes_remaining > 0) 
    {
        size_t read_size = std::min(bytes_remaining, buffer.size());

        image_reader_.read_bytes(read_position, read_size, buffer.data());

        out_file.write(buffer.data(), read_size);
        if (!out_file) 
        {
            throw XGDException(ErrCode::FILE_WRITE, HERE(), "Failed to write to file: " + output.string());
        }

        bytes_remaining -= read_size;
        read_position += read_size;

        XGDLog().print_progress(prog_processed_ += read_size, prog_total_);

        check_status_flags();
    }

    out_file.close();

    if (out_file.fail())

        throw XGDException(ErrCode::FILE_WRITE, HERE(), "Failed to close output file");
}

void ImageExtractor::extract_file_xbe_patch(const Xiso::DirectoryEntry& dir_entry, const std::filesystem::path& output) 
{
    ExeTool exe_tool(image_reader_, dir_entry.path);
    Xbe::Cert xbe_cert = exe_tool.xbe_cert();
    if (exe_tool.cert_offset() > dir_entry.header.file_size ||
        sizeof(Xbe::Cert) > dir_entry.header.file_size - exe_tool.cert_offset())
        throw XGDException(ErrCode::XBE_INVALID, HERE(), "XBE certificate exceeds extracted file bounds");

    if (allowed_media_patch_)
    {
        uint32_t patch = Xbe::AllowedMedia::HARD_DISK | Xbe::AllowedMedia::NONSECURE_HARD_DISK | Xbe::AllowedMedia::MEDIA_BOARD;
        EndianUtils::little_32(patch);
        xbe_cert.allowed_media_types |= patch;
    }
    if (rename_xbe_)
    {
        std::memcpy(&xbe_cert.title_name, title_helper_.title_name().data(), std::min(title_helper_.title_name().size() * sizeof(char16_t), static_cast<size_t>(80)));
    }
    
    size_t bytes_remaining = dir_entry.header.file_size;
    uint32_t current_sector = static_cast<uint32_t>(image_reader_.image_offset() / Xiso::SECTOR_SIZE) + dir_entry.header.start_sector;

    uint64_t cert_offset = static_cast<uint64_t>(current_sector) * Xiso::SECTOR_SIZE + exe_tool.cert_offset();
    uint32_t cert_sector = static_cast<uint32_t>(cert_offset / Xiso::SECTOR_SIZE);
    uint32_t cert_offset_in_sector = static_cast<uint32_t>(cert_offset % Xiso::SECTOR_SIZE);

    std::vector<char> buffer(Xiso::SECTOR_SIZE);

    std::ofstream out_file(output, std::ios::binary);
    if (!out_file.is_open()) 
    {
        throw XGDException(ErrCode::FILE_OPEN, HERE(), "Failed to open file for writing: " + output.string());
    }

    while (bytes_remaining > 0) 
    {
        if (current_sector == cert_sector) 
        {
            std::vector<char> cert_buffer(Xiso::SECTOR_SIZE * 2);
            size_t write_size = std::min(bytes_remaining, cert_buffer.size());
            
            image_reader_.read_sector(current_sector, cert_buffer.data());
            current_sector++;

            if (write_size > Xiso::SECTOR_SIZE && current_sector < image_reader_.total_sectors())
            {
                image_reader_.read_sector(current_sector, cert_buffer.data() + Xiso::SECTOR_SIZE);
                current_sector++;
            }

            std::memcpy(cert_buffer.data() + cert_offset_in_sector, &xbe_cert, sizeof(Xbe::Cert));

            out_file.write(cert_buffer.data(), write_size);
            if (out_file.fail())
            {
                throw XGDException(ErrCode::FILE_WRITE, HERE(), "Failed to write to file: " + output.string());
            }

            bytes_remaining -= write_size;

            XGDLog().print_progress(prog_processed_ += write_size, prog_total_);

            check_status_flags();

            continue;
        } 

        size_t write_size = std::min(bytes_remaining, static_cast<size_t>(Xiso::SECTOR_SIZE));

        image_reader_.read_sector(current_sector, buffer.data());

        out_file.write(buffer.data(), write_size);
        if (!out_file) 
        {
            throw XGDException(ErrCode::FILE_WRITE, HERE(), "Failed to write to file: " + output.string());
        }

        bytes_remaining -= write_size;
        current_sector++;

        XGDLog().print_progress(prog_processed_ += write_size, prog_total_);

        check_status_flags();
    }

    out_file.close();

    if (out_file.fail())

        throw XGDException(ErrCode::FILE_WRITE, HERE(), "Failed to close output file");
}

void ImageExtractor::check_status_flags()
{
    ProcessingControl::check_current();
}
