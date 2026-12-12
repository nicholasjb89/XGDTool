#include <chrono>
#include <algorithm>
#include "TitleHelper/DatabaseMaintenance.h"

#include "GUI/MainFrame.h"

namespace {
wxString display_path(const std::filesystem::path& path)
{
    const auto bytes = path.u8string();
    return wxString::FromUTF8(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}
}

wxDEFINE_EVENT(wxEVT_UPDATE_CURRENT_PROGRESS, wxThreadEvent);
wxDEFINE_EVENT(wxEVT_UPDATE_TOTAL_PROGRESS, wxThreadEvent);
wxDEFINE_EVENT(wxEVT_THREAD_COMPLETED, wxThreadEvent);
wxDEFINE_EVENT(wxEVT_UPDATE_CURRENT_STAGE, wxThreadEvent);

wxDEFINE_EVENT(wxEVT_FILE_RESULT, wxThreadEvent);
wxDEFINE_EVENT(wxEVT_DATABASE_COMPLETED, wxThreadEvent);


wxGauge* MainFrame::current_progress_bar_ = nullptr;

MainFrame::MainFrame(const wxString& title, const wxPoint& pos, const wxSize& size)
    : wxFrame(nullptr, wxID_ANY, title, pos, size) 
{
    create_frame();
    update_button_states();
    update_controls_state();

    Bind(wxEVT_UPDATE_CURRENT_PROGRESS, &MainFrame::on_update_current_progress, this);
    Bind(wxEVT_UPDATE_TOTAL_PROGRESS, &MainFrame::on_update_total_progress, this);
    Bind(wxEVT_THREAD_COMPLETED, &MainFrame::on_thread_completed, this);
    Bind(wxEVT_UPDATE_CURRENT_STAGE, &MainFrame::on_update_current_stage, this);
    Bind(wxEVT_FILE_RESULT, &MainFrame::on_file_result, this);
    Bind(wxEVT_DATABASE_COMPLETED, &MainFrame::on_database_completed, this);
    refresh_database_status();
}

void MainFrame::stop_all_processing()
{
    if ((current_status_ == Status::PROCESSING || current_status_ == Status::PAUSED) && input_helper_)
    {
        const bool paused = current_status_ == Status::PAUSED;
        current_status_ = Status::CANCELED;
        if (paused)
            input_helper_->resume_processing();
        input_helper_->cancel_processing();
    }

    if (processing_thread_ && processing_thread_->joinable())
    {
        processing_thread_->join();
        processing_thread_.reset();
    }
}

MainFrame::~MainFrame()
{
    stop_all_processing();
}

void MainFrame::on_pause_process(wxCommandEvent& event)
{
    if (current_status_ != Status::PROCESSING && current_status_ != Status::PAUSED)
        return;
    current_status_ = current_status_ == Status::PAUSED ? Status::PROCESSING : Status::PAUSED;
    process_buttons_.pause->SetLabel(current_status_ == Status::PAUSED ? "Resume" : "Pause");

    if (current_status_ == Status::PAUSED)
    {
        stored_status_ = status_field_->GetValue().ToStdString();
        status_field_->SetValue("Paused");

        if (input_helper_)
        {
            input_helper_->pause_processing();
        }
    }
    else
    {
        if (status_field_->GetValue().ToStdString() == "Paused") // status field was not updated by the processing thread
        {
            status_field_->SetValue(stored_status_);
        }

        if (input_helper_)
        {
            input_helper_->resume_processing();
        }
    }
    update_button_states();
}

void MainFrame::on_cancel_process(wxCommandEvent& event)
{
    if (current_status_ == Status::PAUSED)
    {
        input_helper_->resume_processing();
    }
    else if (current_status_ != Status::PROCESSING)
    {
        return;
    }

    current_status_ = Status::CANCELED;
    
    if (input_helper_)
    {
        input_helper_->cancel_processing();
    }
    update_button_states();
    status_field_->SetValue("Cancelling...");
}

void MainFrame::on_process_all(wxCommandEvent& event)
{
    if (current_status_ != Status::IDLE)
        return;
    if (input_paths_.empty())
    {
        wxLogMessage("No input files selected");
        return;
    }

    if (output_path_.empty())
    {
        wxLogMessage("No output directory selected");
        return;
    }

    input_helper_.reset();
    try
    {
        input_helper_ = std::make_unique<InputHelper>(input_paths_, output_path_, parse_ui_settings());
    }
    catch (const std::exception& error)
    {
        wxMessageBox(wxString::FromUTF8(error.what()), "Cannot process input", wxOK | wxICON_ERROR, this);
        return;
    }

    if (input_helper_->input_infos().empty())
    {
        wxLogMessage("No valid files found in the selected input path");
        input_helper_.reset();
        return;
    }

    populate_file_list();
    status_field_->SetValue("Processing input files");

    total_progress_bar_->SetRange(input_helper_->input_infos().size());
    total_progress_bar_->SetValue(0);

    current_status_ = Status::PROCESSING;
    update_button_states();
    
    try
    {
        processing_thread_ = std::make_unique<std::thread>(&MainFrame::process_files, this);
    }
    catch (const std::exception& error)
    {
        current_status_ = Status::IDLE;
        update_button_states();
        status_field_->SetValue("Could not start conversion");
        wxMessageBox(wxString::FromUTF8(error.what()), "Conversion error", wxOK | wxICON_ERROR, this);
    }
}

void MainFrame::process_files()
{
    uint64_t total = input_helper_->input_infos().size();
    uint64_t progress = 0;

    for (const auto& input_info : input_helper_->input_infos())
    {
        if (current_status_ == Status::CANCELED)
            break;
        auto result = input_helper_->process_single(input_info);
        auto* result_event = new wxThreadEvent(wxEVT_FILE_RESULT);
        result_event->SetInt(static_cast<int>(progress));
        result_event->SetPayload(result);
        wxQueueEvent(this, result_event);
        progress++;

        wxThreadEvent* total_progress_event = new wxThreadEvent(wxEVT_UPDATE_TOTAL_PROGRESS);
        total_progress_event->SetPayload(std::make_pair(progress, total));
        wxQueueEvent(this, total_progress_event);
    }

    wxThreadEvent* thread_completed_event = new wxThreadEvent(wxEVT_THREAD_COMPLETED);
    wxQueueEvent(this, thread_completed_event);
}

void MainFrame::on_thread_completed(wxThreadEvent& event)
{
    if (processing_thread_ && processing_thread_->joinable())
    {
        processing_thread_->join();
        processing_thread_.reset();
    }

    const bool cancelled = current_status_ == Status::CANCELED;
    const bool failed = !input_helper_->failed_inputs().empty();
    if (cancelled)
        status_field_->SetValue("Processing cancelled");
    else if (failed)
        status_field_->SetValue("Completed with errors (double-click a result for details)");
    else
        status_field_->SetValue("Processing complete");

    current_status_ = Status::IDLE;
    update_button_states();
    if (!cancelled && !failed)
        update_current_progress_bar(100, 100);

    if (failed && !cancelled)
        wxMessageBox("One or more inputs failed. Double-click the result in the file list to see the actual error.",
                     "Conversion errors", wxOK | wxICON_WARNING, this);

    input_helper_.reset();
}

void MainFrame::on_pick_input_path(wxCommandEvent& event)
{
    wxString choices[] = { "Select File(s)", "Select Directory" };
    int choice = wxGetSingleChoiceIndex("Choose the type of selection:", "Select", 2, choices, this);

    if (choice < 0 || current_status_ != Status::IDLE)
        return;
    file_list_->DeleteAllItems();
    result_details_.clear();
    input_picker_.field->Clear();
    input_paths_.clear();
    input_helper_.reset();

    if (choice == 0)
    {
        wxString wildcard = "Xbox image files (*.iso;*.cci;*.cso;*.zar;)|*.iso;*.cci;*.cso;*.zar;|All files (*.*)|*.*";
        wxFileDialog open_file_dialog(this, "Select file(s)", "", "", wildcard, wxFD_OPEN | wxFD_FILE_MUST_EXIST | wxFD_MULTIPLE);

        if (open_file_dialog.ShowModal() == wxID_OK)
        {
            wxArrayString file_paths;
            open_file_dialog.GetPaths(file_paths);

            for (const auto& file_path : file_paths)
            {
                input_picker_.field->AppendText(file_path + "\n"); 
                input_paths_.push_back(std::filesystem::path(file_path.ToStdString()));
            }
        }
    }
    else if (choice == 1)
    {
        wxDirDialog open_dir_dialog(this, "Select a directory", "", wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);

        if (open_dir_dialog.ShowModal() == wxID_OK)
        {
            wxString dir_path = open_dir_dialog.GetPath();
            input_picker_.field->SetValue(dir_path);
            input_paths_.push_back(dir_path.ToStdString());
        }
    }

    if (input_paths_.empty())
    {
        return;
    }

    try
    {
        input_helper_ = std::make_unique<InputHelper>(input_paths_, "", OutputSettings());
    }
    catch (const std::exception& error)
    {
        wxMessageBox(wxString::FromUTF8(error.what()), "Cannot read input", wxOK | wxICON_ERROR, this);
        return;
    }

    if (input_helper_->input_infos().empty())
    {
        wxLogMessage("No valid files found in selected input path");
        return;
    }

    populate_file_list();
}

void MainFrame::populate_file_list()
{
    file_list_->DeleteAllItems();
    result_details_.clear();
    for (const auto& input_info : input_helper_->input_infos())
    {
        long item_index = file_list_->InsertItem(file_list_->GetItemCount(), get_file_type_string(input_info.file_type));
        file_list_->SetItem(item_index, 1, display_path(input_info.paths.front().filename()));
        file_list_->SetItem(item_index, 2, "Pending");
        result_details_.push_back("Not processed yet.");
    }
}

void MainFrame::on_file_result(wxThreadEvent& event)
{
    const int index = event.GetInt();
    if (index < 0 || static_cast<size_t>(index) >= result_details_.size())
        return;
    const auto result = event.GetPayload<InputHelper::ProcessResult>();
    wxString detail;
    if (!result.error.empty())
    {
        detail = wxString::FromUTF8(result.error.c_str());
        file_list_->SetItem(index, 2, "Failed: " + detail);
    }
    else
    {
        detail = "Created:\n";
        wxString names;
        for (const auto& path : result.outputs)
        {
            if (!names.empty())
                names += "; ";
            names += display_path(path.filename());
            detail += display_path(path) + "\n";
        }
        file_list_->SetItem(index, 2, names.empty() ? wxString("Completed") : names);
    }
    result_details_[index] = detail;
}

void MainFrame::refresh_database_status()
{
    const auto path = TitleDatabase::default_path();
    TitleDatabase db;
    std::string error;
    if (db.load(path, error))
        database_status_->SetLabel(wxString::Format("%llu titles installed", static_cast<unsigned long long>(db.size())));
    else
        database_status_->SetLabel("Missing or invalid");
    database_description_ = "Database path:\n" + display_path(path) +
                            "\n\nStatus: " + database_status_->GetLabel();
    if (!error.empty())
        database_description_ += "\n" + wxString::FromUTF8(error.c_str());
    database_status_->SetToolTip(database_description_);
    Layout();
}

void MainFrame::on_database_details(wxCommandEvent&)
{
    if (current_status_ != Status::IDLE)
        return;
    refresh_database_status();
    wxMessageBox(database_description_, "Local title database", wxOK | wxICON_INFORMATION, this);
}

void MainFrame::on_update_database(wxCommandEvent&)
{
    if (current_status_ != Status::IDLE || out_settings_cbs_.offline_mode->GetValue())
        return;
    current_status_ = Status::UPDATING_DATABASE;
    status_field_->SetValue("Downloading and validating title database...");
    update_button_states();
    try
    {
        processing_thread_ = std::make_unique<std::thread>([this] {
            std::size_t records = 0;
            std::string error;
            DatabaseMaintenance::update(TitleDatabase::default_path(), records, error);
            auto* event = new wxThreadEvent(wxEVT_DATABASE_COMPLETED);
            event->SetPayload(error);
            wxQueueEvent(this, event);
        });
    }
    catch (const std::exception& error)
    {
        current_status_ = Status::IDLE;
        update_button_states();
        status_field_->SetValue("Could not start database update");
        wxMessageBox(wxString::FromUTF8(error.what()), "Database update failed", wxOK | wxICON_ERROR, this);
    }
}

void MainFrame::on_database_completed(wxThreadEvent& event)
{
    if (processing_thread_ && processing_thread_->joinable())
        processing_thread_->join();
    processing_thread_.reset();
    current_status_ = Status::IDLE;
    refresh_database_status();
    update_button_states();
    const auto error = event.GetPayload<std::string>();
    if (error.empty())
        status_field_->SetValue("Database updated: " + database_status_->GetLabel());
    else
    {
        status_field_->SetValue("Database update failed");
        wxMessageBox(wxString::FromUTF8(error.c_str()), "Database update failed", wxOK | wxICON_ERROR, this);
    }
}

void MainFrame::on_pick_output_path(wxCommandEvent& event)
{
    wxDirDialog open_dir_dialog(this, "Select a GoD/Game/Batch directory", "", wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);

    if (open_dir_dialog.ShowModal() == wxID_OK)
    {
        wxString dir_path = open_dir_dialog.GetPath();
        output_picker_.field->Clear();
        output_picker_.field->SetValue(dir_path);
        output_path_ = std::filesystem::path(dir_path.ToStdString());
    }
}

void MainFrame::update_progress_bar(uint64_t progress, uint64_t total)
{
    wxThreadEvent* event = new wxThreadEvent(wxEVT_UPDATE_CURRENT_PROGRESS);
    event->SetPayload(std::make_pair(progress, total));
    wxQueueEvent(wxTheApp->GetTopWindow(), event);
}

void MainFrame::update_current_progress_bar(uint64_t progress, uint64_t total)
{
    if (!current_progress_bar_) 
    {
        return;
    }

    double percentage = total ? static_cast<double>(progress) / static_cast<double>(total) * 100.0 : 0.0;
    auto gauge_range = current_progress_bar_->GetRange();
    int gauge_value = static_cast<int>(percentage / 100.0 * gauge_range);

    if (gauge_value < 0) 
    {
        gauge_value = 0;
    } 
    else if (gauge_value > gauge_range) 
    {
        gauge_value = gauge_range;
    }

    current_progress_bar_->SetValue(gauge_value);
}

void MainFrame::on_update_current_progress(wxThreadEvent& event)
{
    auto data = event.GetPayload<std::pair<uint64_t, uint64_t>>();
    uint64_t progress = data.first;
    uint64_t total = data.second;

    update_current_progress_bar(progress, total);
}

void MainFrame::on_update_total_progress(wxThreadEvent& event)
{
    auto data = event.GetPayload<std::pair<uint64_t, uint64_t>>();
    uint64_t progress = data.first;
    uint64_t total = data.second;

    if (total_progress_bar_) 
    {
        total_progress_bar_->SetRange(total);
        total_progress_bar_->SetValue(progress);
    }
}

void MainFrame::update_status_field(const std::string status)
{
    wxThreadEvent* event = new wxThreadEvent(wxEVT_UPDATE_CURRENT_STAGE);
    event->SetPayload(status);
    wxQueueEvent(wxTheApp->GetTopWindow(), event);
}

void MainFrame::on_update_current_stage(wxThreadEvent& event)
{
    auto data = event.GetPayload<std::string>();
    if (current_status_ == Status::PROCESSING)
        status_field_->SetValue(wxString::FromUTF8(data.c_str()));
}

std::string MainFrame::get_file_type_string(FileType type)
{
    switch (type)
    {
        case FileType::ISO:
            return "ISO";
        case FileType::GoD:
            return "GoD";
        case FileType::CCI:
            return "CCI";
        case FileType::CSO:
            return "CSO";
        case FileType::ZAR:
            return "ZAR";
        case FileType::DIR:
            return "DIR";
        case FileType::XBE:
            return "XBE";
        default:
            return "UNKNOWN";
    }
}

void MainFrame::update_controls_state()
{
    bool enable_scrub_options = out_format_rbs_.iso->GetValue() || out_format_rbs_.god->GetValue() || out_format_rbs_.cci->GetValue() || out_format_rbs_.cso->GetValue();
    out_scrub_rbs_.none->Enable(enable_scrub_options);
    out_scrub_rbs_.partial->Enable(enable_scrub_options);
    out_scrub_rbs_.full->Enable(enable_scrub_options);
    if (!enable_scrub_options)
    {
        out_scrub_rbs_.none->SetValue(true);
    }

    bool enable_split_option = out_format_rbs_.iso->GetValue();
    out_settings_cbs_.split->Enable(enable_split_option);
    if (!enable_split_option)
    {
        out_settings_cbs_.split->SetValue(false);
    }

    bool enable_attach_xbe_option = out_format_rbs_.iso->GetValue() || out_format_rbs_.cci->GetValue() || out_format_rbs_.cso->GetValue();
    out_settings_cbs_.attach_xbe->Enable(enable_attach_xbe_option);
    if (!enable_attach_xbe_option)
    {
        out_settings_cbs_.attach_xbe->SetValue(false);
    }

    bool allowed_media_patch = out_format_rbs_.extract->GetValue();
    out_settings_cbs_.allowed_media_xbe->Enable(allowed_media_patch);
    if (!allowed_media_patch)
    {
        out_settings_cbs_.allowed_media_xbe->SetValue(false);
    }

    bool enable_rename_xbe_option = out_format_rbs_.extract->GetValue();
    out_settings_cbs_.rename_xbe->Enable(enable_rename_xbe_option);
    if (!enable_rename_xbe_option)
    {
        out_settings_cbs_.rename_xbe->SetValue(false);
    }
}

void MainFrame::update_button_states()
{
    const bool processing = current_status_ != Status::IDLE;
    const bool paused = current_status_ == Status::PAUSED;
    const bool convertible = current_status_ == Status::PROCESSING || paused;

    process_buttons_.pause->SetLabel(!paused ? "Pause" : "Resume");

    process_buttons_.process->Enable(!processing);
    process_buttons_.pause->Enable(convertible);
    process_buttons_.cancel->Enable(convertible);
    database_update_->Enable(!processing && !out_settings_cbs_.offline_mode->GetValue());
    database_details_->Enable(!processing);
    
    input_picker_.button->Enable(!processing);
    output_picker_.button->Enable(!processing);

    out_format_rbs_.iso->Enable(!processing);
    out_format_rbs_.god->Enable(!processing);
    out_format_rbs_.cci->Enable(!processing);
    out_format_rbs_.cso->Enable(!processing);
    out_format_rbs_.zar->Enable(!processing);
    out_format_rbs_.extract->Enable(!processing);

    auto_format_rbs_.ogxbox->Enable(!processing);
    auto_format_rbs_.xbox360->Enable(!processing);
    auto_format_rbs_.xemu->Enable(!processing);
    auto_format_rbs_.xenia->Enable(!processing);

    out_scrub_rbs_.none->Enable(!processing);
    out_scrub_rbs_.partial->Enable(!processing);
    out_scrub_rbs_.full->Enable(!processing);

    out_settings_cbs_.split->Enable(!processing);
    out_settings_cbs_.attach_xbe->Enable(!processing);
    out_settings_cbs_.allowed_media_xbe->Enable(!processing);
    out_settings_cbs_.rename_xbe->Enable(!processing);
    out_settings_cbs_.offline_mode->Enable(!processing);
    if (!processing)
        update_controls_state();
}

OutputSettings MainFrame::parse_ui_settings()
{
    OutputSettings output_settings;

    if (out_format_rbs_.iso->GetValue())
    {
        output_settings.file_type = FileType::ISO;
    }
    else if (out_format_rbs_.god->GetValue())
    {
        output_settings.file_type = FileType::GoD;
    }
    else if (out_format_rbs_.cci->GetValue())
    {
        output_settings.file_type = FileType::CCI;
    }
    else if (out_format_rbs_.cso->GetValue())
    {
        output_settings.file_type = FileType::CSO;
    }
    else if (out_format_rbs_.zar->GetValue())
    {
        output_settings.file_type = FileType::ZAR;
    }
    else if (out_format_rbs_.extract->GetValue())
    {
        output_settings.file_type = FileType::DIR;
    }
    else if (auto_format_rbs_.ogxbox->GetValue())
    {
        output_settings.auto_format = AutoFormat::OGXBOX;
    }
    else if (auto_format_rbs_.xbox360->GetValue())
    {
        output_settings.auto_format = AutoFormat::XBOX360;
    }
    else if (auto_format_rbs_.xemu->GetValue())
    {
        output_settings.auto_format = AutoFormat::XEMU;
    }
    else if (auto_format_rbs_.xenia->GetValue())
    {
        output_settings.auto_format = AutoFormat::XENIA;
    }

    if (out_scrub_rbs_.none->GetValue())
    {
        output_settings.scrub_type = ScrubType::NONE;
    }
    else if (out_scrub_rbs_.partial->GetValue())
    {
        output_settings.scrub_type = ScrubType::PARTIAL;
    }
    else if (out_scrub_rbs_.full->GetValue())
    {
        output_settings.scrub_type = ScrubType::FULL;
    }

    output_settings.split = out_settings_cbs_.split->GetValue();
    output_settings.attach_xbe = out_settings_cbs_.attach_xbe->GetValue();
    output_settings.allowed_media_patch = out_settings_cbs_.allowed_media_xbe->GetValue();
    output_settings.rename_xbe = out_settings_cbs_.rename_xbe->GetValue();
    output_settings.offline_mode = out_settings_cbs_.offline_mode->GetValue();

    return output_settings;
}