#pragma once

#include <array>
#include <vector>
#include <string>
#include <sstream>
#include <fstream>
#include <optional>
#include <variant>
#include <functional>
#include <unordered_map>
#include <mutex>
#include <shared_mutex>
#include <qwidget.h>
#include <qabstractitemmodel.h>

#include "path.h"
#include "coordinates.h"

//#include <main_widget.h>



enum ConfigType {
    Int,
    Float,
    Color3,
    Color4,
    Bool,
    String,
    FilePath,
    FolderPath,
    IVec2,
    FVec2,
    EnableRectangle,
    Range,
    Macro
};

struct UIRange {
    float top;
    float bottom;
};

struct UIRect {
    bool enabled;
    float left;
    float right;
    float top;
    float bottom;


    bool contains(NormalizedWindowPos window_pos);
    QRect to_window(int window_width, int window_height);
};

struct FloatExtras {
    float min_val;
    float max_val;
};

struct IntExtras {
    int min_val;
    int max_val;
};

struct EmptyExtras {
};

struct AdditionalKeymapData {
    std::wstring file_name;
    int line_number;
    std::wstring keymap_string;
};
//union ConfigExtras {
//	struct Rest {
//
//	} rest;
//};

struct Config {

    std::wstring name;
    ConfigType config_type;
    void* value = nullptr;
    std::function<void(void*, std::wstringstream&)> serialize = nullptr;
    std::function<void*(std::wstringstream&, void* res, bool* changed)> deserialize = nullptr;
    std::function<bool(const std::wstring& value)> validator = nullptr;
    std::variant<FloatExtras, IntExtras, EmptyExtras> extras = EmptyExtras{};
    std::wstring default_value_string;
    bool is_auto = false;

    //    QWidget* (*configurator_ui)(MainWidget* main_widget, void* location);

    void* get_value();
    void save_value_into_default();
    void load_default();
    std::wstring get_type_string() const;
    std::wstring get_current_string();
    bool has_changed_from_default();
    bool is_empty_string();

};

struct BackgroundConfigSnapshot {
    bool super_fast_search = true;
    bool create_table_of_contents_if_not_exists = true;
    int max_created_table_of_contents_size = 5000;
    float epub_width = 400.0f;
    float epub_height = 700.0f;
    float epub_font_size = 14.0f;
    float epub_line_spacing = 2.0f;
    std::wstring epub_css;
    bool case_sensitive_search = false;
    bool smartcase_search = false;
    float gamma = 1.0f;
    float dark_mode_contrast = 0.8f;
    float custom_color_contrast = 0.5f;
    std::array<float, 3> custom_background_color = { 0.18f, 0.204f, 0.251f };
    std::array<float, 3> custom_text_color = { 0.847f, 0.871f, 0.914f };
    bool paper_download_autodetect_paper_name = true;
    bool verbose = true;
    std::wstring shared_database_path;
    std::wstring annotations_dir_path;
    bool exact_highlight_select = false;
    bool lighten_colors_when_embedding_annotations = true;
    bool use_page_labels_in_table_of_contents = false;
};

std::shared_mutex& get_config_rw_mutex();
BackgroundConfigSnapshot get_background_config_snapshot();
std::wstring get_epub_css_snapshot();
bool get_super_fast_search_snapshot();
void get_epub_layout_params_snapshot(float* out_width, float* out_height, float* out_font_size, std::wstring* out_css);
void set_epub_dimensions_thread_safe(float width, float height);

class ConfigManager {

    std::vector<Config> configs;
    std::unordered_map<std::wstring, size_t> config_name_index;


    std::vector<Path> user_config_paths;

public:
    Config* get_mut_config_with_name(const std::wstring& config_name);

    ConfigManager(const Path& default_path, const Path& auto_path, const std::vector<Path>& user_paths);
    void serialize(const Path& path);
    void serialize_auto_configs(std::wofstream& stream);
    void restore_default();
    void clear_file(const Path& path);
    void persist_config();
    void deserialize(std::vector<std::string>* changed_config_names, const Path& default_file_path, const Path& auto_path, const std::vector<Path>& user_file_paths);
    void deserialize_file(std::vector<std::string>* changed_config_names, const Path& file_path, bool warn_if_not_exists = false, bool is_auto=false);
    template<typename T>
    const T* get_config(std::wstring name) {
        Config* conf = get_mut_config_with_name(name);
        if (conf == nullptr) return nullptr;
        void* raw_pointer = conf->get_value();

        // todo: Provide a default value for all configs, so that all the nullchecks here and in the
        // places where `get_config` is called can be removed.
        if (raw_pointer == nullptr) return nullptr;
        return (T*)raw_pointer;
    }
    template<typename T>
    std::optional<T> get_config_value_copy(const std::wstring& name) const {
        std::shared_lock<std::shared_mutex> lock(get_config_rw_mutex());
        auto it = config_name_index.find(name);
        if (it == config_name_index.end()) {
            return std::nullopt;
        }
        void* raw_pointer = configs[it->second].value;
        if (raw_pointer == nullptr) {
            return std::nullopt;
        }
        return *static_cast<const T*>(raw_pointer);
    }
    BackgroundConfigSnapshot get_background_snapshot() const;
    std::optional<Path> get_or_create_user_config_file();
    std::vector<Path> get_all_user_config_files();
    const std::vector<Config>& get_configs();
    std::vector<Config>* get_configs_ptr();
    bool deserialize_config(std::string config_name, std::wstring config_value);
    void restore_defaults_in_memory();
    std::vector<std::wstring> get_auto_config_names();
};

class ConfigModel : public QAbstractTableModel {

private:
    std::vector<Config>* configs;

public:
    explicit ConfigModel(std::vector<Config>* configs, QObject* parent = nullptr);
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
};
