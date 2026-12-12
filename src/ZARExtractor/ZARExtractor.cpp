#include <thread>

#include "XGD.h"
#include "ZARExtractor/ZARExtractor.h"
#include "ImageExtractor/ExtractionPath.h"

ZARExtractor::ZARExtractor(const std::filesystem::path& in_zar_path)
    : in_zar_path_(in_zar_path) {};

void ZARExtractor::list_files()
{
    std::unique_ptr<ZArchiveReader> z_reader(ZArchiveReader::OpenFromFile(in_zar_path_));

    if (!z_reader)
    {
        throw XGDException(ErrCode::FILE_OPEN, HERE(), "Failed to open ZArchive file");
    }

    calculate_total_recursive(z_reader.get(), "", true);
}

void ZARExtractor::calculate_total_recursive(ZArchiveReader* reader, std::string src_path, bool list_files)
{
    ZArchiveNodeHandle dir_handle = reader->LookUp(src_path, false, true);

    if (dir_handle == ZARCHIVE_INVALID_NODE)
    {
        throw std::runtime_error("Invalid archive directory");
    }

    uint32_t dir_entry_count = reader->GetDirEntryCount(dir_handle);

    for (uint32_t i = 0; i < dir_entry_count; ++i)
    {
        check_status_flags();
        ZArchiveReader::DirEntry dir_entry;
        
        if (!reader->GetDirEntry(dir_handle, i, dir_entry))
        {
            throw std::runtime_error("Invalid archive directory entry");
        }
        ExtractionPath::validate_component(dir_entry.name);

        if (dir_entry.isDirectory)
        {
            calculate_total_recursive(reader, src_path + "/" + std::string(dir_entry.name), list_files);
        }
        else if (dir_entry.isFile)
        {
            prog_total_ += dir_entry.size;

            if (list_files)
            {
                XGDLog() << src_path + "/" + std::string(dir_entry.name) << " (" << dir_entry.size << " Bytes)\n";
            }
        }
    }
}

void ZARExtractor::extract(const std::filesystem::path& out_dir_path)
{
    std::unique_ptr<ZArchiveReader> z_reader(ZArchiveReader::OpenFromFile(in_zar_path_));

    if (!z_reader)
    {
        throw XGDException(ErrCode::FILE_OPEN, HERE(), "Failed to open ZArchive file");
    }

    prog_total_ = 0;
    prog_processed_ = 0;
    calculate_total_recursive(z_reader.get(), "", false);
    ExtractionPath::Destination destination(out_dir_path);

    XGDLog() << "Extracting files from ZAR archive" << XGDLog::Endl;

    if (!extract_recursive(z_reader.get(), "", {}, destination))
    {
        throw XGDException(ErrCode::MISC, HERE(), "Failed to extract ZArchive file");
    }
}

bool ZARExtractor::extract_recursive(ZArchiveReader* reader, std::string src_path,
                                     const std::filesystem::path& relative,
                                     ExtractionPath::Destination& destination)
{
    ZArchiveNodeHandle dir_handle = reader->LookUp(src_path, false, true);

    if (dir_handle == ZARCHIVE_INVALID_NODE)
    {
        return false;
    }

    uint32_t dir_entry_count = reader->GetDirEntryCount(dir_handle);

    for (uint32_t i = 0; i < dir_entry_count; ++i)
    {
        check_status_flags();
        ZArchiveReader::DirEntry dir_entry;
        
        if (!reader->GetDirEntry(dir_handle, i, dir_entry))
        {
            return false;
        }

        const auto entry_path = relative / ExtractionPath::component(dir_entry.name);

        if (dir_entry.isDirectory)
        {
            destination.create_directory(entry_path);
            if (!extract_recursive(reader, src_path + "/" + std::string(dir_entry.name), entry_path, destination))
            {
                return false;
            }
        }
        else if (dir_entry.isFile)
        {
            if (!extract_file(reader, src_path + "/" + std::string(dir_entry.name), destination.new_file(entry_path)))
            {
                return false;
            }
        }
    }

    return true;
}

bool ZARExtractor::extract_file(ZArchiveReader* reader, std::string_view src_path, const std::filesystem::path& path)
{
    ZArchiveNodeHandle file_handle = reader->LookUp(src_path, true, false);

    if (file_handle == ZARCHIVE_INVALID_NODE)
    {
        return false;
    }

    std::vector<uint8_t> buffer;
    buffer.resize(XGD::BUFFER_SIZE);

    std::ofstream file_out(path, std::ios_base::binary | std::ios_base::out | std::ios_base::trunc);
    if (!file_out.is_open())
    {
        throw XGDException(ErrCode::FILE_OPEN, HERE(), path.string());
    }

    uint64_t read_offset = 0;

    while (true)
    {
        uint64_t bytes_read = reader->ReadFromFile(file_handle, read_offset, buffer.size(), buffer.data());

        if (bytes_read == 0)
        {
            break;
        }

        file_out.write((const char*)buffer.data(), bytes_read);
        if (!file_out)
            throw XGDException(ErrCode::FILE_WRITE, HERE(), path.string());
        read_offset += bytes_read;

        XGDLog().print_progress(prog_processed_ += bytes_read, prog_total_);

        check_status_flags();
    }

    file_out.close();
    if (file_out.fail())
        throw XGDException(ErrCode::FILE_WRITE, HERE(), path.string());

    if (read_offset != reader->GetFileSize(file_handle))
    {
        return false;
    }

    return true;
}

void ZARExtractor::check_status_flags()
{
    ProcessingControl::check_current();
}
