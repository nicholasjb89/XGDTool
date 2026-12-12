#include "ImageReader/ImageReader.h"
#include "InputHelper/InputHelper.h"
#include "Executable/AttachXbeTool.h"

InputHelper::InputHelper(std::filesystem::path in_path, std::filesystem::path out_directory, OutputSettings output_settings)
    :   output_directory_(out_directory), 
        output_settings_((output_settings.auto_format != AutoFormat::NONE) ? get_auto_output_settings(output_settings.auto_format) : output_settings)
{
    // Automatic format presets must not silently enable network access.
    output_settings_.offline_mode = output_settings.offline_mode;
    add_input(in_path);

    if (output_directory_.empty()) 
    {
        output_directory_ = in_path.parent_path() / "XGDTool_Output";
    }

    output_directory_ = std::filesystem::absolute(output_directory_);
}

InputHelper::InputHelper(std::vector<std::filesystem::path> in_paths, std::filesystem::path out_directory, OutputSettings output_settings)
    :   output_directory_(out_directory), 
        output_settings_((output_settings.auto_format != AutoFormat::NONE) ? get_auto_output_settings(output_settings.auto_format) : output_settings)
{
    // Automatic format presets must not silently enable network access.
    output_settings_.offline_mode = output_settings.offline_mode;
    for (const auto& in_path : in_paths) 
    {
        add_input(in_path);
    }

    if (output_directory_.empty()) 
    {
        output_directory_ = in_paths.front().parent_path() / "XGDTool_Output";
    }

    output_directory_ = std::filesystem::absolute(output_directory_);
}

InputHelper::InputHelper(std::vector<InputInfo> inputs, std::filesystem::path out_directory, OutputSettings output_settings)
    : input_infos_(std::move(inputs)),
      output_settings_((output_settings.auto_format != AutoFormat::NONE) ?
          get_auto_output_settings(output_settings.auto_format) : output_settings),
      output_directory_(std::filesystem::absolute(out_directory))
{
    output_settings_.offline_mode = output_settings.offline_mode;
}

void InputHelper::add_input(const std::filesystem::path& in_path)
{
    auto discovered = discover_inputs(in_path);
    for (auto& input : discovered)
        input_infos_.push_back(std::move(input));
    remove_duplicate_infos(input_infos_);
}

void InputHelper::process_all() 
{
    failed_inputs_.clear();
    summary_ = {};

    for (auto& input_info : input_infos_) 
    {
        process_single(input_info);
    }
}

InputHelper::ProcessResult InputHelper::process_single(InputInfo input_info)
{
    ProcessResult result;
    try 
    {
        XGDLog() << "Processing: " << input_info.paths.front().string() + ((input_info.paths.size() > 1) ? (" and " + input_info.paths.back().string()) : "") << "\n";
        
        if (!input_info.discovery_error.empty())
            throw XGDException(ErrCode::ISO_INVALID, HERE(), input_info.discovery_error);

        std::vector<std::filesystem::path> out_paths;

        switch (output_settings_.file_type) 
        {
            case FileType::UNKNOWN:
                throw XGDException(ErrCode::ISO_INVALID, HERE(), "Unknown output file type");
            case FileType::DIR:
                out_paths = create_dir(input_info);
                break;
            case FileType::XBE:
                out_paths = create_attach_xbe(input_info);
                break;
            case FileType::LIST:
                list_files(input_info);
                break;
            default:
                out_paths = create_image(input_info);
                break;
        } 

        if (!out_paths.empty())
        {
            XGDLog() << "Successfully created: " << out_paths.front().string() + ((out_paths.size() > 1) ? (" and " + out_paths.back().string()) : "") << "\n";
        }
        result.outputs = std::move(out_paths);
        ++summary_.converted;
    }
    catch (const ExistingOutput& existing)
    {
        result.skipped_output = existing.path;
        reset_processor();
        ++summary_.skipped;
        XGDLog() << "Skipped - already exists: " << existing.path.string() << "\n";
    }
    catch (const XGDException& e) 
    {
        result.error = e.what();
        ++summary_.failed;
        reset_processor();
        failed_inputs_.insert(failed_inputs_.end(), input_info.paths.begin(), input_info.paths.end());
        XGDLog(Error) << e.what() << "\n";
    }
    catch (const std::exception& e) 
    {
        result.error = e.what();
        ++summary_.failed;
        reset_processor();
        failed_inputs_.insert(failed_inputs_.end(), input_info.paths.begin(), input_info.paths.end());
        XGDLog(Error) << e.what() << "\n";
    }
    return result;
}

std::vector<std::filesystem::path> InputHelper::create_image(InputInfo& input_info)
{
    std::filesystem::path temp_path;

    if (input_info.file_type == FileType::ZAR) 
    {
        temp_path = extract_temp_zar(input_info.paths.front());
        input_info.paths = { temp_path };
        input_info.file_type = FileType::DIR;
    }
    else if (input_info.file_type == FileType::XBE)
    {
        throw XGDException(ErrCode::ISO_INVALID, HERE(), "Cannot create image from XBE file");
    }

    std::unique_ptr<TitleHelper> title_helper;
    std::shared_ptr<ImageReader> image_reader;

    switch (input_info.file_type) 
    {
        case FileType::DIR:
            title_helper = std::make_unique<TitleHelper>(input_info.paths.front(), output_settings_.offline_mode);
            break;
        default:
            image_reader = ImageReader::create_instance(input_info.file_type, input_info.paths);
            title_helper = std::make_unique<TitleHelper>(image_reader, output_settings_.offline_mode);
            break;
    }

    std::filesystem::path out_path;
    try
    {
        out_path = get_output_path(output_directory_, *title_helper);
    }
    catch (const ExistingOutput&)
    {
        // ZAR inputs may have needed temporary extraction to identify
        // the title. Remove only our own staging directory on a skip.
        if (!temp_path.empty())
            std::filesystem::remove_all(temp_path);
        throw;
    }

    if (output_settings_.attach_xbe && title_helper->platform() == Platform::OGX)
        require_unused_output(out_path.parent_path() / "default.xbe");

    switch (input_info.file_type) 
    {
        case FileType::DIR:
            image_writer_ = ImageWriter::create_instance(input_info.paths.front(), *title_helper, output_settings_);
            break;
        default:
            image_writer_ = ImageWriter::create_instance(image_reader, *title_helper, output_settings_);
            break;
    }

    std::vector<std::filesystem::path> final_out_paths = image_writer_->convert(out_path);
    
    reset_processor();

    if (!temp_path.empty()) 
    {
        try
        {
            std::filesystem::remove_all(temp_path);
        }
        catch (const std::filesystem::filesystem_error& e)
        {
            throw XGDException(ErrCode::FS_REMOVE, HERE(), e.what());
        }
    }

    if (output_settings_.attach_xbe && title_helper->platform() == Platform::OGX)
    {
        AttachXbeTool attach_xbe_tool(*title_helper);
        attach_xbe_tool.generate_attach_xbe(final_out_paths.front().parent_path() / "default.xbe");
    }

    return final_out_paths;
}

std::vector<std::filesystem::path> InputHelper::create_dir(const InputInfo& input_info)
{
    if (input_info.file_type == FileType::DIR)
    {
        throw XGDException(ErrCode::ISO_INVALID, HERE(), "Cannot create directory from directory");
    }
    else if (input_info.file_type == FileType::XBE)
    {
        throw XGDException(ErrCode::ISO_INVALID, HERE(), "Cannot extract XBE file");
    }
    else if (input_info.file_type == FileType::ZAR)
    {
        const auto out_path = output_directory_ / input_info.paths.front().stem();
        require_unused_output(out_path, false, true);
        zar_extractor_ = std::make_unique<ZARExtractor>(input_info.paths.front());
        zar_extractor_->extract(out_path);
        reset_processor();
        return { output_directory_ / input_info.paths.front().stem() };
    }

    std::shared_ptr<ImageReader> image_reader = ImageReader::create_instance(input_info.file_type, input_info.paths);

    TitleHelper title_helper(image_reader, output_settings_.offline_mode);

    std::filesystem::path out_path = get_output_path(output_directory_, title_helper);

    image_extractor_ = std::make_unique<ImageExtractor>(*image_reader, title_helper, output_settings_.allowed_media_patch, output_settings_.rename_xbe);
    image_extractor_->extract(out_path);
    reset_processor();

    return { out_path };
}

std::vector<std::filesystem::path> InputHelper::create_attach_xbe(const InputInfo& input_info)
{
    if (input_info.file_type == FileType::DIR || input_info.file_type == FileType::ZAR || input_info.file_type == FileType::XBE)
    {
        throw XGDException(ErrCode::ISO_INVALID, HERE(), "Cannot create attach XBE from input type");
    }

    std::shared_ptr<ImageReader> image_reader = ImageReader::create_instance(input_info.file_type, input_info.paths);

    if (image_reader->platform() != Platform::OGX)
    {
        throw XGDException(ErrCode::ISO_INVALID, HERE(), "Attach XBE can only be created for OGX images");
    }

    TitleHelper title_helper(image_reader, output_settings_.offline_mode);

    std::filesystem::path out_path = get_output_path(input_info.paths.front().parent_path(), title_helper);

    AttachXbeTool attach_xbe_tool(title_helper); 
    attach_xbe_tool.generate_attach_xbe(out_path);

    return { out_path };
}

void InputHelper::list_files(const InputInfo& input_info) 
{
    if (input_info.file_type == FileType::DIR) 
    {
        throw XGDException(ErrCode::ISO_INVALID, HERE(), "Cannot list files from directory");
    }

    XGDLog() << "Files in image:\n";

    if (input_info.file_type == FileType::ZAR) 
    {
        ZARExtractor zar_extractor(input_info.paths.front());
        zar_extractor.list_files();
        return;
    }

    std::shared_ptr<ImageReader> image_reader = ImageReader::create_instance(input_info.file_type, input_info.paths);

    for (const auto& entry : image_reader->directory_entries()) 
    {
        if ((entry.header.attributes & Xiso::ATTRIBUTE_DIRECTORY) || entry.path.empty())
        {
            continue;
        }

        XGDLog() << entry.path.string() << " (" << entry.header.file_size << " bytes)\n";
    }
}

std::filesystem::path InputHelper::extract_temp_zar(const std::filesystem::path& in_path)
{
    std::filesystem::path temp_path = output_directory_ / "_temp";
    require_unused_output(temp_path);

    try 
    {
        std::filesystem::create_directories(temp_path);
    } 
    catch (const std::filesystem::filesystem_error& e) 
    {
        throw XGDException(ErrCode::FS_MKDIR, HERE(), e.what());
    }
    
    ZARExtractor zar_extractor(in_path);
    zar_extractor.extract(temp_path);

    return temp_path;
}

void InputHelper::cancel_processing() 
{
    if (image_writer_) 
    {
        image_writer_->cancel_processing();
    }
    if (image_extractor_) 
    {
        image_extractor_->cancel_processing();
    }
    if (zar_extractor_) 
    {
        zar_extractor_->cancel_processing();
    }
}

void InputHelper::pause_processing() 
{
    if (image_writer_) 
    {
        image_writer_->pause_processing();
    }
    if (image_extractor_) 
    {
        image_extractor_->pause_processing();
    }
    if (zar_extractor_) 
    {
        zar_extractor_->pause_processing();
    }
}

void InputHelper::resume_processing() 
{
    if (image_writer_) 
    {
        image_writer_->resume_processing();
    }
    if (image_extractor_) 
    {
        image_extractor_->resume_processing();
    }
    if (zar_extractor_) 
    {
        zar_extractor_->resume_processing();
    }
}

void InputHelper::reset_processor() 
{
    if (image_writer_) 
    {
        image_writer_.reset();
    }
    if (image_extractor_) 
    {
        image_extractor_.reset();
    }
    if (zar_extractor_) 
    {
        zar_extractor_.reset();
    }
}