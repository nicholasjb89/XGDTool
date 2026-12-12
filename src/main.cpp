#include <cstdint>
#include <filesystem>

#include "XGD.h"
#include "InputHelper/Types.h"
#include "InputHelper/InputHelper.h" 

#ifndef ENABLE_GUI

#include <CLI/CLI.hpp>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <iostream>
#include "TitleHelper/DatabaseMaintenance.h"

namespace {
int database_info(const std::filesystem::path& path)
{
    std::cout << "Database path: " << path.string() << '\n';
    TitleDatabase database;
    std::string error;
    if (!database.load(path, error)) {
        std::cout << "Status: unavailable (" << error << ")\n";
        return 1;
    }
    std::cout << "Status: valid\nRecords: " << database.size() << '\n';
    std::error_code ec;
    const auto modified = std::filesystem::last_write_time(path, ec);
    if (!ec) {
        const auto time = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
            modified - std::filesystem::file_time_type::clock::now() +
            std::chrono::system_clock::now());
        const auto stamp = std::chrono::system_clock::to_time_t(time);
        if (const auto* utc = std::gmtime(&stamp))
            std::cout << "Last modified (UTC): " << std::put_time(utc, "%Y-%m-%d %H:%M:%S") << '\n';
    }
    return 0;
}
} // namespace

int main(int argc, char** argv)
{
    CLI::App app{"XGDTool"};
    argv = app.ensure_utf8(argv);

    std::filesystem::path in_path;
    std::filesystem::path out_directory;
    OutputSettings output_settings;
    bool update_db = false;
    bool db_info = false;

    auto* output_format_group = app.add_option_group("Output Format")->require_option(1);

    output_format_group->add_flag_function("--extract",  [&](int64_t) { output_settings.file_type = FileType::DIR; }, "Extracts all files to a directory");
    output_format_group->add_flag_function("--xiso",     [&](int64_t) { output_settings.file_type = FileType::ISO; }, "Creates an XISO image");
    output_format_group->add_flag_function("--god",      [&](int64_t) { output_settings.file_type = FileType::GoD; }, "Creates a Games on Demand image");
    output_format_group->add_flag_function("--cci",      [&](int64_t) { output_settings.file_type = FileType::CCI; }, "Creates a CCI archive");
    output_format_group->add_flag_function("--cso",      [&](int64_t) { output_settings.file_type = FileType::CSO; }, "Creates a CSO archive");
    output_format_group->add_flag_function("--zar",      [&](int64_t) { output_settings.file_type = FileType::ZAR; }, "Creates a ZAR archive");
    output_format_group->add_flag_function("--xbe",      [&](int64_t) { output_settings.file_type = FileType::XBE; }, "Generates an attach XBE file");

    output_format_group->add_flag_function("--ogxbox",   [&](int64_t) { output_settings.auto_format = AutoFormat::OGXBOX;  }, "Automatically choose format and settings for use with OG Xbox");
    output_format_group->add_flag_function("--xbox360",  [&](int64_t) { output_settings.auto_format = AutoFormat::XBOX360; }, "Automatically choose format and settings for use with Xbox 360");
    output_format_group->add_flag_function("--xemu",     [&](int64_t) { output_settings.auto_format = AutoFormat::XEMU;    }, "Automatically choose format and settings for use with Xemu");
    output_format_group->add_flag_function("--xenia",    [&](int64_t) { output_settings.auto_format = AutoFormat::XENIA;   }, "Automatically choose format and settings for use with Xenia");

    output_format_group->add_flag_function("--list",     [&](int64_t) { output_settings.file_type = FileType::LIST; }, "List file contents of input image");
    output_format_group->add_flag("--update-db", update_db, "Download and validate the local Xbox 360 title database");
    output_format_group->add_flag("--db-info", db_info, "Show local Xbox 360 title database status");
    output_format_group->set_help_flag    ("--help",     "Print this help message and exit");
    output_format_group->set_version_flag ("--version",  XGD::VERSION);

    auto* settings_group = app.add_option_group("Settings");

    settings_group->add_flag_function("--partial-scrub", [&](int64_t) { output_settings.scrub_type = ScrubType::PARTIAL; }, "Scrubs and trims the output image, random padding data is removed");
    settings_group->add_flag_function("--full-scrub",    [&](int64_t) { output_settings.scrub_type = ScrubType::FULL;    }, "Completely reauthor the resulting image, this will produce the smallest file possible");
    settings_group->add_flag_function("--split",         [&](int64_t) { output_settings.split = true;                    }, "Splits the resulting XISO file if it's too large for OG Xbox");
    settings_group->add_flag_function("--rename",        [&](int64_t) { output_settings.rename_xbe = true;               }, "Patches the title field of resulting XBE files to one found in the database");
    settings_group->add_flag_function("--attach-xbe",    [&](int64_t) { output_settings.attach_xbe = true;               }, "Generates an attach XBE file along with the output file");
    settings_group->add_flag_function("--am-patch",      [&](int64_t) { output_settings.allowed_media_patch = true;      }, "Patches the Allowed Media field in resulting XBE files");
    settings_group->add_flag_function("--offline",       [&](int64_t) { output_settings.offline_mode = true;             }, "Disables online lookups; local title database remains available");
    settings_group->add_flag_function("--debug",         [&](int64_t) { XGDLog().set_log_level(LogLevel::Debug);         }, "Enable debug logging");
    settings_group->add_flag_function("--quiet",         [&](int64_t) { XGDLog().set_log_level(LogLevel::Error);         }, "Disable all logging except for warnings and errors");

    auto* input_arg = app.add_option("input_path", in_path, "Input path (required for conversion/listing)");
    auto* output_arg = app.add_option("output_directory", out_directory, "Output directory");

    CLI11_PARSE(app, argc, argv);

    if (update_db || db_info)
    {
        if (input_arg->count() || output_arg->count()) {
            std::cerr << "Database commands do not accept input or output paths.\n";
            return 1;
        }
        const auto path = TitleDatabase::default_path();
        if (db_info)
            return database_info(path);
        if (output_settings.offline_mode) {
            std::cerr << "--update-db cannot be used with --offline.\n";
            return 1;
        }
        std::cout << "Updating database: " << path.string() << '\n';
        std::size_t records = 0;
        std::string error;
        if (!DatabaseMaintenance::update(path, records, error)) {
            std::cerr << "Database update failed: " << error << '\n';
            return 1;
        }
        std::cout << "Database updated: " << records << " records.\n";
        return 0;
    }

    if (!input_arg->count()) {
        std::cerr << "An input path is required for conversion or listing.\n";
        return 1;
    }
    try
    {
        if (!std::filesystem::exists(in_path)) 
        {
            XGDLog(Error) << "Input path does not exist: " << in_path.string() << XGDLog::Endl;
            return 1;
        }

        InputHelper input_helper(std::filesystem::absolute(in_path), out_directory, output_settings);
        input_helper.process_all();

        for (const auto& failed_input : input_helper.failed_inputs()) 
        {
            XGDLog(Error) << "Failed to process input: " << failed_input.string() << "\n";
        }

        const auto counts = input_helper.summary();
        XGDLog() << "Finished processing input files\n"
                 << (output_settings.file_type == FileType::LIST ? "Listed: " : "Converted: ")
                 << counts.converted << "\nSkipped: " << counts.skipped
                 << "\nFailed: " << counts.failed << "\n";

        return (counts.failed || counts.cancelled || input_helper.cancellation_requested()) ? 1 : 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "Processing failed: " << error.what() << '\n';
        return 1;
    }
}

#else // ENABLE_GUI

#include <wx/wx.h>

#include "GUI/MainFrame.h"  

class AppEntry : public wxApp
{
public:
    AppEntry() {};
    ~AppEntry() {};

    virtual bool OnInit();

private:
    MainFrame* frame_{nullptr};
};

bool AppEntry::OnInit()
{
    frame_ = new MainFrame(XGD::NAME, wxPoint(50, 50), wxSize(800, 600));
    frame_->Show();
    return true;
}

wxIMPLEMENT_APP(AppEntry);

#endif // ENABLE_GUI