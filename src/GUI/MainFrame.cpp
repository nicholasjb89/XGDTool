#include <chrono>
#include <algorithm>
#include <stdexcept>
#include <wx/utils.h>
#include "TitleHelper/DatabaseMaintenance.h"
#include "Utils/EndianUtils.h"
#include "Utils/StringUtils.h"

#include "GUI/MainFrame.h"
#include "GUI/GameListCsv.h"
#include "GUI/QueueSelection.h"
#include <fstream>

namespace {
wxString display_path(const std::filesystem::path& path)
{
    const auto bytes = path.u8string();
    return wxString::FromUTF8(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}
std::filesystem::path selected_path(const wxString& value)
{
    const auto bytes = value.utf8_str();
    return std::filesystem::u8path(bytes.data(), bytes.data() + bytes.length());
}
wxString display_text(const std::string& value)
{
    return wxString::FromUTF8(value.c_str());
}
std::string csv_text(const wxString& value)
{
    const auto bytes = value.utf8_str();
    return std::string(bytes.data() ? bytes.data() : "", bytes.length());
}
}

wxDEFINE_EVENT(wxEVT_UPDATE_CURRENT_PROGRESS, wxThreadEvent);
wxDEFINE_EVENT(wxEVT_UPDATE_TOTAL_PROGRESS, wxThreadEvent);
wxDEFINE_EVENT(wxEVT_THREAD_COMPLETED, wxThreadEvent);
wxDEFINE_EVENT(wxEVT_UPDATE_CURRENT_STAGE, wxThreadEvent);

wxDEFINE_EVENT(wxEVT_FILE_RESULT, wxThreadEvent);
wxDEFINE_EVENT(wxEVT_DATABASE_COMPLETED, wxThreadEvent);


thread_local MainFrame* MainFrame::worker_log_target_ = nullptr;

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
    Bind(wxEVT_CLOSE_WINDOW, &MainFrame::on_close, this);
    refresh_database_status();
}

void MainFrame::stop_all_processing()
{
    if (input_helper_)
        input_helper_->cancel_processing(); // wakes paused workers as well
    if (processing_thread_ && processing_thread_->joinable())
        processing_thread_->join();
    processing_thread_.reset();
    input_helper_.reset();
}

MainFrame::~MainFrame()
{
    stop_all_processing();
}

void MainFrame::on_close(wxCloseEvent& event)
{
    if (!processing_thread_)
    {
        Destroy();
        return;
    }

    closing_ = true;
    if (input_helper_)
    {
        input_helper_->cancel_processing();
        current_status_ = Status::CANCELED;
    }

    if (event.CanVeto())
    {
        // Keep the frame/event target alive until the worker has stopped.
        // Completion handles destruction on the GUI thread.
        event.Veto();
        update_button_states();
        status_field_->SetValue("Closing - waiting for processing to stop...");
        return;
    }

    // OS shutdown or another non-vetoable close: join before destruction.
    stop_all_processing();
    Destroy();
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

void MainFrame::on_cancel_process(wxCommandEvent&)
{
    if (current_status_ != Status::PROCESSING && current_status_ != Status::PAUSED)
        return;
    current_status_ = Status::CANCELED;
    if (input_helper_)
        input_helper_->cancel_processing();
    update_button_states();
    status_field_->SetValue("Cancelling...");
}

void MainFrame::on_process_all(wxCommandEvent& event)
{
    if (current_status_ != Status::IDLE)
        return;
    const auto selected_rows = QueueSelection::checked_rows(queue_);
    if (selected_rows.empty())
    {
        wxLogMessage("No checked input files");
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
        std::vector<InputHelper::InputInfo> inputs;
        inputs.reserve(selected_rows.size());
        for (const auto index : selected_rows)
        {
            const auto& entry = queue_[index];
            auto input = entry.input;
            if (input.discovery_error.empty() && !entry.preview_error.empty())
                input.discovery_error = entry.preview_error.ToStdString();
            inputs.push_back(std::move(input));
        }
        input_helper_ = std::make_unique<InputHelper>(std::move(inputs), output_path_, parse_ui_settings());
        active_rows_ = selected_rows;
        for (const auto index : active_rows_)
            reset_queue_result(queue_[index]);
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
    update_current_progress_bar(0, 100);

    current_status_ = Status::PROCESSING;
    update_button_states();
    
    try
    {
        processing_thread_ = std::make_unique<std::thread>(&MainFrame::process_files, this);
    }
    catch (const std::exception& error)
    {
        input_helper_.reset();
        active_rows_.clear();
        current_status_ = Status::IDLE;
        update_button_states();
        status_field_->SetValue("Could not start conversion");
        wxMessageBox(wxString::FromUTF8(error.what()), "Conversion error", wxOK | wxICON_ERROR, this);
    }
}

void MainFrame::process_files()
{
    worker_log_target_ = this;
    std::string unexpected_error;
    try
    {
        const uint64_t total = input_helper_->input_infos().size();
        uint64_t progress = 0;
        for (const auto& input_info : input_helper_->input_infos())
        {
            if (input_helper_->cancellation_requested())
                break;
            auto result = input_helper_->process_single(input_info);
            const bool cancelled = result.cancelled;
            auto* result_event = new wxThreadEvent(wxEVT_FILE_RESULT);
            result_event->SetInt(static_cast<int>(active_rows_.at(progress)));
            result_event->SetPayload(result);
            wxQueueEvent(this, result_event);
            ++progress;

            auto* total_event = new wxThreadEvent(wxEVT_UPDATE_TOTAL_PROGRESS);
            total_event->SetPayload(std::make_pair(progress, total));
            wxQueueEvent(this, total_event);
            if (cancelled)
                break;
        }
    }
    catch (const std::exception& e)
    {
        unexpected_error = e.what();
    }
    catch (...)
    {
        unexpected_error = "Unexpected processing error";
    }
    worker_log_target_ = nullptr;
    auto* completed = new wxThreadEvent(wxEVT_THREAD_COMPLETED);
    completed->SetPayload(unexpected_error);
    wxQueueEvent(this, completed);
}

void MainFrame::on_thread_completed(wxThreadEvent& event)
{
    if (!processing_thread_ || !input_helper_)
        return;
    if (processing_thread_->joinable())
        processing_thread_->join();
    processing_thread_.reset();

    const bool cancellation_requested = input_helper_->cancellation_requested();
    const auto counts = input_helper_->summary();
    const auto remaining = input_helper_->input_infos().size() -
        counts.converted - counts.skipped - counts.failed - counts.cancelled;
    const bool cancelled = cancellation_requested && (remaining || counts.cancelled);
    const auto error = event.GetPayload<std::string>();
    input_helper_.reset();
    active_rows_.clear();

    if (closing_)
    {
        Destroy();
        return;
    }

    wxString message = !error.empty() ? "Stopped with error" : cancelled ? "Cancelled" : "Complete";
    message += wxString::Format(" | Converted: %llu | Skipped: %llu | Failed: %llu",
        static_cast<unsigned long long>(counts.converted),
        static_cast<unsigned long long>(counts.skipped),
        static_cast<unsigned long long>(counts.failed));
    if (counts.cancelled)
        message += wxString::Format(" | Cancelled: %llu", static_cast<unsigned long long>(counts.cancelled));
    if (remaining)
        message += wxString::Format(" | Remaining: %llu", static_cast<unsigned long long>(remaining));
    status_field_->SetValue(message);

    current_status_ = Status::IDLE;
    update_button_states();
    if (!cancelled && !counts.failed && error.empty())
        update_current_progress_bar(100, 100);
    if (!error.empty())
        wxMessageBox(display_text(error), "Processing stopped", wxOK | wxICON_ERROR, this);
    else if (counts.failed && !cancelled)
        wxMessageBox("One or more inputs failed. Double-click the result in the file list to see the actual error.",
                     "Conversion errors", wxOK | wxICON_WARNING, this);
}

void MainFrame::on_add_files(wxCommandEvent&)
{
    if (current_status_ != Status::IDLE)
        return;
    wxFileDialog dialog(this, "Add Xbox images", "", "",
        "Xbox images (*.iso;*.cci;*.cso;*.zar;*.xbe)|*.iso;*.cci;*.cso;*.zar;*.xbe|All files (*.*)|*.*",
        wxFD_OPEN | wxFD_FILE_MUST_EXIST | wxFD_MULTIPLE);
    if (dialog.ShowModal() != wxID_OK)
        return;
    wxArrayString selected;
    dialog.GetPaths(selected);
    std::vector<std::filesystem::path> paths;
    for (const auto& path : selected)
        paths.push_back(selected_path(path));
    append_inputs(paths);
}

void MainFrame::on_add_directory(wxCommandEvent&)
{
    if (current_status_ != Status::IDLE)
        return;
    wxDirDialog dialog(this, "Add game or parent directory", "", wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);
    if (dialog.ShowModal() == wxID_OK)
        append_inputs({selected_path(dialog.GetPath())});
}

void MainFrame::append_inputs(const std::vector<std::filesystem::path>& paths)
{
    wxBusyCursor busy;
    TitleDatabase database;
    std::string error;
    database.load(TitleDatabase::default_path(), error);
    std::size_t added = 0;
    for (const auto& path : paths)
    {
        for (auto& input : InputHelper::discover_inputs(path))
        {
            if (std::any_of(queue_.begin(), queue_.end(), [&](const QueueEntry& entry) {
                    return entry.input.paths == input.paths;
                }))
                continue;
            QueueEntry entry;
            entry.input = std::move(input);
            inspect_entry(entry, database);
            reset_queue_result(entry);
            queue_.push_back(std::move(entry));
            ++added;
        }
    }
    populate_file_list();
    status_field_->SetValue(wxString::Format("Added %llu input(s); duplicate inputs ignored",
                            static_cast<unsigned long long>(added)));
}

void MainFrame::inspect_entry(QueueEntry& entry, const TitleDatabase& database)
{
    const auto& input = entry.input;
    const auto& path = input.paths.front();
    entry.title = display_path(path.stem());
    entry.preview_error.clear();
    entry.title_id.clear();
    entry.media_id.clear();
    entry.disc_number.clear();
    entry.disc_count.clear();
    entry.metadata = "Source:\n";
    for (const auto& part : input.paths)
        entry.metadata += display_path(part) + "\n";
    try
    {
        if (!input.discovery_error.empty())
            throw std::runtime_error(input.discovery_error);

        std::unique_ptr<ExeTool> exe;
        // Keep the image reader alive until the executable metadata is read.
        std::shared_ptr<ImageReader> reader;
        switch (input.file_type)
        {
            case FileType::DIR:
                for (const auto& file : std::filesystem::directory_iterator(path))
                {
                    const auto name = display_path(file.path().filename()).Lower();
                    if (file.is_regular_file() && (name == "default.xex" || name == "default.xbe"))
                    {
                        exe = std::make_unique<ExeTool>(file.path());
                        break;
                    }
                }
                if (!exe)
                    throw std::runtime_error("No default executable found");
                break;
            case FileType::XBE:
                exe = std::make_unique<ExeTool>(path);
                break;
            case FileType::ZAR:
            {
                // ZArchive is not an ImageReader format. Do not extract or
                // write temporary game files merely to populate the queue.
                std::unique_ptr<ZArchiveReader> archive(ZArchiveReader::OpenFromFile(path));
                if (!archive)
                    throw std::runtime_error("Cannot open ZArchive");
                entry.metadata = "Game: " + entry.title + "\n\n" + entry.metadata +
                    "\nTitle preview unavailable for ZArchive; showing archive filename.";
                return;
            }
            default:
                reader = ImageReader::create_instance(input.file_type, input.paths);
                exe = std::make_unique<ExeTool>(*reader, reader->executable_entry().path);
                break;
        }
        const auto id = StringUtils::uint32_to_hex_string(exe->title_id());
        entry.title_id = id;
        entry.metadata += "\nTitle ID: " + display_text(id);
        if (exe->platform() == Platform::X360)
        {
            const auto cert = exe->xex_cert();
            uint32_t media = cert.media_id;
            EndianUtils::big_32(media);
            const auto media_id = StringUtils::uint32_to_hex_string(media);
            entry.media_id = media_id;
            if (cert.disc_number > 0 && cert.disc_number <= cert.disc_count)
            {
                entry.disc_number = std::to_string(cert.disc_number);
                entry.disc_count = std::to_string(cert.disc_count);
            }
            entry.metadata += "\nMedia ID: " + display_text(media_id);
            auto title = database.lookup(id, media_id);
            entry.title = title ? display_text(*title) : "Unknown Game [" + display_text(id) + "]";
            if (cert.disc_count > 1 && cert.disc_number > 0 && cert.disc_number <= cert.disc_count)
            {
                entry.title += wxString::Format(" (Disc %u)", static_cast<unsigned>(cert.disc_number));
                entry.metadata += wxString::Format("\nDisc: %u of %u", static_cast<unsigned>(cert.disc_number),
                                                   static_cast<unsigned>(cert.disc_count));
            }
            entry.metadata += title ? "\nTitle source: local database" : "\nTitle source: no unambiguous local match";
        }
        else
        {
            const auto& cert = exe->xbe_cert();
            const auto embedded = StringUtils::utf16_to_utf8(std::u16string(cert.title_name, 40));
            entry.title = embedded.empty() ? "Unknown Game [" + display_text(id) + "]" : display_text(embedded);
            entry.metadata += "\nMedia ID: not applicable\nTitle source: embedded XBE certificate";
        }
    }
    catch (const std::exception& error)
    {
        entry.preview_error = display_text(error.what());
        entry.metadata += "\n\nInput error: " + entry.preview_error;
    }
    entry.metadata = "Game: " + entry.title + "\n\n" + entry.metadata;
}

void MainFrame::reset_queue_result(QueueEntry& entry)
{
    entry.output_path.clear();
    entry.export_status = entry.preview_error.empty() ? "pending" : "invalid";
    entry.result = entry.preview_error.empty() ? wxString("Pending") : wxString("Invalid input");
    entry.result_details = entry.preview_error.empty() ? wxString("Not processed yet.") : entry.preview_error;
}

void MainFrame::refresh_queue_titles()
{
    wxBusyCursor busy;
    TitleDatabase database;
    std::string error;
    database.load(TitleDatabase::default_path(), error);
    for (auto& entry : queue_)
    {
        const bool not_processed = entry.result == "Pending" || entry.result == "Invalid input";
        inspect_entry(entry, database);
        if (not_processed)
            reset_queue_result(entry);
    }
    populate_file_list();
}

void MainFrame::on_remove_selected(wxCommandEvent&)
{
    if (current_status_ != Status::IDLE)
        return;
    // Delete backwards so the remaining selected indices stay valid.
    for (long index = file_list_->GetItemCount(); index-- > 0; )
        if (file_list_->IsRowSelected(index))
            queue_.erase(queue_.begin() + index);
    populate_file_list();
}

void MainFrame::on_clear_queue(wxCommandEvent&)
{
    if (current_status_ != Status::IDLE)
        return;
    queue_.clear();
    populate_file_list();
}

void MainFrame::on_export_game_list(wxCommandEvent&)
{
    if (current_status_ != Status::IDLE || closing_)
        return;
    const auto selected_rows = QueueSelection::checked_rows(queue_);
    if (selected_rows.empty())
        return;

    wxFileDialog dialog(this, "Export checked games", display_path(output_path_),
                        "game_list.csv", "CSV files (*.csv)|*.csv",
                        wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (dialog.ShowModal() != wxID_OK)
        return;

    try
    {
        const auto path = selected_path(dialog.GetPath());
        if (GameListCsv::path_text(path.extension()) != ".csv" &&
            GameListCsv::path_text(path.extension()) != ".CSV")
            throw std::runtime_error("Choose a .csv filename");

        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out)
            throw std::runtime_error("Cannot open game list for writing");
        GameListCsv::write_row(out, GameListCsv::header());
        for (const auto index : selected_rows)
        {
            const auto& entry = queue_[index];
            const auto& sources = entry.input.paths;
            GameListCsv::write_row(out, {
                csv_text(entry.title), entry.title_id, entry.media_id,
                entry.disc_number, entry.disc_count,
                get_file_type_string(entry.input.file_type),
                sources.empty() ? "" : GameListCsv::path_text(std::filesystem::absolute(sources.front())),
                std::to_string(sources.size()),
                entry.output_path.empty() ? "" : GameListCsv::path_text(std::filesystem::absolute(entry.output_path)),
                entry.export_status, csv_text(entry.result_details)
            });
        }
        out.close();
        if (!out)
            throw std::runtime_error("Failed to finish writing game list");
        status_field_->SetValue(wxString::Format("Exported %llu game(s): ",
            static_cast<unsigned long long>(selected_rows.size())) + display_path(path));
    }
    catch (const std::exception& e)
    {
        wxMessageBox(display_text(e.what()), "Game list export failed", wxOK | wxICON_ERROR, this);
    }
}

void MainFrame::on_queue_check(wxDataViewEvent& event)
{
    if (rebuilding_file_list_ || current_status_ != Status::IDLE || closing_)
        return;
    const auto item = event.GetItem();
    if (!item.IsOk())
        return;
    const auto index = file_list_->ItemToRow(item);
    if (index < 0 || static_cast<std::size_t>(index) >= queue_.size())
        return;
    const bool checked = file_list_->GetToggleValue(index, 0);
    if (queue_[index].enabled == checked)
        return;
    queue_[index].enabled = checked;
    update_queue_count();
    update_button_states();
}

void MainFrame::set_all_checked(bool checked)
{
    if (current_status_ != Status::IDLE || closing_)
        return;
    for (auto& entry : queue_)
        entry.enabled = checked;
    rebuilding_file_list_ = true;
    for (long i = 0; i < file_list_->GetItemCount(); ++i)
        file_list_->SetToggleValue(checked, i, 0);
    rebuilding_file_list_ = false;
    update_queue_count();
    update_button_states();
}

void MainFrame::update_queue_count()
{
    const auto checked = QueueSelection::checked_rows(queue_).size();
    queue_count_->SetLabel(wxString::Format("%llu of %llu checked",
        static_cast<unsigned long long>(checked),
        static_cast<unsigned long long>(queue_.size())));
}

void MainFrame::populate_file_list()
{
    rebuilding_file_list_ = true;
    file_list_->Freeze();
    file_list_->DeleteAllItems();
    for (const auto& entry : queue_)
    {
        wxVector<wxVariant> values;
        values.push_back(wxVariant(entry.enabled));
        values.push_back(wxVariant(entry.title));
        values.push_back(wxVariant(display_text(get_file_type_string(entry.input.file_type))));
        values.push_back(wxVariant(entry.result));
        file_list_->AppendItem(values);
    }
    file_list_->Thaw();
    rebuilding_file_list_ = false;
    update_queue_count();
    update_button_states();
}

void MainFrame::on_file_result(wxThreadEvent& event)
{
    const int index = event.GetInt();
    if (index < 0 || static_cast<size_t>(index) >= queue_.size())
        return;
    auto& entry = queue_[index];
    const auto result = event.GetPayload<InputHelper::ProcessResult>();
    entry.output_path.clear();
    if (result.cancelled)
    {
        entry.export_status = "cancelled";
        entry.result = "Cancelled";
        entry.result_details = "Conversion cancelled before publication. Retry to process again.";
    }
    else if (!result.skipped_output.empty())
    {
        entry.export_status = "skipped";
        entry.output_path = result.skipped_output;
        entry.result = "Skipped - already exists";
        entry.result_details = "Existing output (not modified):\n" + display_path(result.skipped_output);
    }
    else if (!result.error.empty())
    {
        entry.export_status = "failed";
        entry.result_details = display_text(result.error);
        entry.result = "Failed: " + entry.result_details;
    }
    else
    {
        entry.export_status = "created";
        // The independent verifier supports one output image, not split
        // sets or auxiliary files. Never guess which member to verify.
        if (result.outputs.size() == 1)
            entry.output_path = result.outputs.front();
        entry.result_details = "Created:\n";
        wxString names;
        for (const auto& path : result.outputs)
        {
            if (!names.empty())
                names += "; ";
            names += display_path(path.filename());
            entry.result_details += display_path(path) + "\n";
        }
        entry.result = names.empty() ? wxString("Completed") : "Created: " + names;
    }
    file_list_->SetTextValue(entry.result, index, 3);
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
            try {
                DatabaseMaintenance::update(TitleDatabase::default_path(), records, error);
            } catch (const std::exception& e) {
                error = e.what();
            } catch (...) {
                error = "Unexpected database update error";
            }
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
    if (!processing_thread_)
        return;
    if (processing_thread_->joinable())
        processing_thread_->join();
    processing_thread_.reset();
    if (closing_)
    {
        Destroy();
        return;
    }
    current_status_ = Status::IDLE;
    refresh_database_status();
    update_button_states();
    const auto error = event.GetPayload<std::string>();
    if (error.empty())
    {
        refresh_queue_titles();
        status_field_->SetValue("Database updated: " + database_status_->GetLabel());
    }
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
        output_path_ = selected_path(dir_path);
    }
}

void MainFrame::update_progress_bar(uint64_t progress, uint64_t total)
{
    if (!worker_log_target_)
        return;
    wxThreadEvent* event = new wxThreadEvent(wxEVT_UPDATE_CURRENT_PROGRESS);
    event->SetPayload(std::make_pair(progress, total));
    wxQueueEvent(worker_log_target_, event);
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
    if (current_status_ != Status::PROCESSING || closing_)
        return;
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
    if (!worker_log_target_)
        return;
    wxThreadEvent* event = new wxThreadEvent(wxEVT_UPDATE_CURRENT_STAGE);
    event->SetPayload(status);
    wxQueueEvent(worker_log_target_, event);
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
            return "SVOD/GoD";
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
    const bool processing = closing_ || current_status_ != Status::IDLE;
    const bool paused = current_status_ == Status::PAUSED;
    const bool convertible = !closing_ && (current_status_ == Status::PROCESSING || paused);

    process_buttons_.pause->SetLabel(!paused ? "Pause" : "Resume");

    const auto checked_count = QueueSelection::checked_rows(queue_).size();
    process_buttons_.process->Enable(!processing && checked_count != 0);
    process_buttons_.pause->Enable(convertible);
    process_buttons_.cancel->Enable(convertible);
    database_update_->Enable(!processing && !out_settings_cbs_.offline_mode->GetValue());
    database_details_->Enable(!processing);
    
    add_files_->Enable(!processing);
    add_directory_->Enable(!processing);
    remove_selected_->Enable(!processing && file_list_->GetSelectedItemsCount() > 0);
    clear_queue_->Enable(!processing && !queue_.empty());
    export_game_list_->Enable(!processing && checked_count != 0);
    check_all_->Enable(!processing && checked_count < queue_.size());
    uncheck_all_->Enable(!processing && checked_count != 0);
    file_list_->Enable(!processing);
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