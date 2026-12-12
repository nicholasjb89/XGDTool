#ifndef _MAIN_FRAME_H_
#define _MAIN_FRAME_H_

#include <filesystem>
#include <memory>
#include <string>
#include <vector>
#include <thread>
#include <atomic>
#include <mutex>

#include <wx/wx.h>
#include <wx/gbsizer.h>
#include <wx/grid.h>
#include <wx/dataview.h>
#include <wx/hyperlink.h>

#include "XGD.h"
#include "InputHelper/Types.h"
#include "InputHelper/InputHelper.h"
#include "TitleHelper/TitleDatabase.h"

wxDECLARE_EVENT(wxEVT_UPDATE_CURRENT_PROGRESS, wxThreadEvent);
wxDECLARE_EVENT(wxEVT_UPDATE_TOTAL_PROGRESS, wxThreadEvent);
wxDECLARE_EVENT(wxEVT_THREAD_COMPLETED, wxThreadEvent);
wxDECLARE_EVENT(wxEVT_UPDATE_CURRENT_STAGE, wxThreadEvent);
wxDECLARE_EVENT(wxEVT_FILE_RESULT, wxThreadEvent);
wxDECLARE_EVENT(wxEVT_DATABASE_COMPLETED, wxThreadEvent);

class MainFrame : public wxFrame
{
public:
    MainFrame(const wxString& title, const wxPoint& pos, const wxSize& size);
    ~MainFrame();

    static void update_progress_bar(uint64_t current, uint64_t total);
    static void update_status_field(const std::string status);

private:
    enum class Status { IDLE, PROCESSING, PAUSED, CANCELED, UPDATING_DATABASE };

    struct Picker
    {
        wxTextCtrl* field{nullptr};
        wxButton* button{nullptr};
    };

    struct OutFormatRadioButtons
    {
        wxRadioButton* extract{nullptr};
        wxRadioButton* iso{nullptr};
        wxRadioButton* god{nullptr};
        wxRadioButton* cci{nullptr};
        wxRadioButton* cso{nullptr};
        wxRadioButton* zar{nullptr};
    };

    struct AutoFormatRadioButtons
    {
        wxRadioButton* ogxbox{nullptr};
        wxRadioButton* xbox360{nullptr};
        wxRadioButton* xemu{nullptr};
        wxRadioButton* xenia{nullptr};
    };

    struct ScrubRadioButtons
    {
        wxRadioButton* none{nullptr};
        wxRadioButton* partial{nullptr};
        wxRadioButton* full{nullptr};
    };

    struct SettingsCheckBoxes
    {
        wxCheckBox* split{nullptr};
        wxCheckBox* attach_xbe{nullptr};
        wxCheckBox* allowed_media_xbe{nullptr};
        wxCheckBox* rename_xbe{nullptr};
        wxCheckBox* offline_mode{nullptr};
    };

    struct ProcessButtons
    {
        wxButton* process{nullptr};
        wxButton* pause{nullptr};
        wxButton* cancel{nullptr};
    };

    // GUI-thread-only state. Worker cancellation is owned by InputHelper.
    Status current_status_{Status::IDLE};
    bool closing_{false};
    static thread_local MainFrame* worker_log_target_;
    std::unique_ptr<std::thread> processing_thread_{nullptr};
    std::unique_ptr<InputHelper> input_helper_{nullptr};
    struct QueueEntry {
        InputHelper::InputInfo input;
        wxString title;
        wxString metadata;
        wxString preview_error;
        wxString result;
        wxString result_details;
        std::string title_id;
        std::string media_id;
        std::string disc_number;
        std::string disc_count;
        std::filesystem::path output_path;
        std::string export_status;
        bool enabled{true};
    };
    std::vector<QueueEntry> queue_;
    std::vector<std::size_t> active_rows_; // Immutable until the worker joins.
    bool rebuilding_file_list_{false};
    std::filesystem::path output_path_;

    wxButton* add_files_{nullptr};
    wxButton* add_directory_{nullptr};
    wxButton* remove_selected_{nullptr};
    wxButton* clear_queue_{nullptr};
    wxButton* export_game_list_{nullptr};
    wxButton* check_all_{nullptr};
    wxButton* uncheck_all_{nullptr};
    wxStaticText* queue_count_{nullptr};
    Picker output_picker_;

    wxDataViewListCtrl* file_list_{nullptr};
    wxStaticText* database_status_{nullptr};
    wxButton* database_update_{nullptr};
    wxButton* database_details_{nullptr};
    wxString database_description_;

    wxTextCtrl* status_field_{nullptr};
    std::string stored_status_;

    OutFormatRadioButtons out_format_rbs_;
    AutoFormatRadioButtons auto_format_rbs_;
    ScrubRadioButtons out_scrub_rbs_;
    SettingsCheckBoxes out_settings_cbs_;
    ProcessButtons process_buttons_;

    wxGauge* current_progress_bar_{nullptr};
    wxGauge* total_progress_bar_{nullptr};

    void on_add_files(wxCommandEvent& event);
    void on_add_directory(wxCommandEvent& event);
    void on_remove_selected(wxCommandEvent& event);
    void on_clear_queue(wxCommandEvent& event);
    void on_export_game_list(wxCommandEvent& event);
    void on_queue_check(wxDataViewEvent& event);
    void set_all_checked(bool checked);
    void update_queue_count();
    void append_inputs(const std::vector<std::filesystem::path>& paths);
    void inspect_entry(QueueEntry& entry, const TitleDatabase& database);
    void reset_queue_result(QueueEntry& entry);
    void refresh_queue_titles();
    void on_pick_output_path(wxCommandEvent& event);
    void on_process_all(wxCommandEvent& event);
    void on_pause_process(wxCommandEvent& event);
    void on_cancel_process(wxCommandEvent& event);
    void on_update_current_progress(wxThreadEvent& event);
    void on_update_total_progress(wxThreadEvent& event);
    void on_thread_completed(wxThreadEvent& event);
    void on_update_current_stage(wxThreadEvent& event);
    void on_file_result(wxThreadEvent& event);
    void on_database_completed(wxThreadEvent& event);
    void on_update_database(wxCommandEvent& event);
    void on_database_details(wxCommandEvent& event);
    void refresh_database_status();
    void populate_file_list();

    void update_current_progress_bar(uint64_t progress, uint64_t total);
    void process_files();
    void update_controls_state();
    void update_button_states();
    OutputSettings parse_ui_settings();
    void stop_all_processing();
    void on_close(wxCloseEvent& event);

    void create_frame();
    wxBoxSizer* create_out_format_radio_box(wxPanel* panel);
    wxBoxSizer* create_out_scrub_radio_box(wxPanel* panel);
    wxBoxSizer* create_out_settings_check_box(wxPanel* panel);
    wxBoxSizer* create_input_picker_box(wxPanel* panel);
    wxBoxSizer* create_output_picker_box(wxPanel* panel);
    wxBoxSizer* create_info_box(wxPanel* panel);
    wxBoxSizer* create_database_box(wxPanel* panel);
    wxBoxSizer* create_process_buttons_box(wxPanel* panel);

    std::string get_file_type_string(FileType type);
    const char* auto_format_to_string(AutoFormat format);
    const char* file_type_to_string(FileType type);
    const char* scrub_type_to_string(ScrubType type);
    void log_output_settings(const OutputSettings& settings);

};

#endif // _MAIN_FRAME_H_