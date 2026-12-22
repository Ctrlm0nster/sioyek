#include "ui.h"
#include "input.h"
#include <qboxlayout.h>
#include <QGridLayout>
#include <QPainter>
#include <qfiledialog.h>

#include <QItemSelectionModel>
#include <QLabel>
#include <QMouseEvent>
#include <QTapGesture>
#include <main_widget.h>

#include "touchui/TouchSlider.h"
#include "touchui/TouchConfigMenu.h"
#include "touchui/TouchSettings.h"

extern std::wstring DEFAULT_OPEN_FILE_PATH;
extern float DARK_MODE_CONTRAST;
extern float BACKGROUND_COLOR[3];
extern float UI_BACKGROUND_COLOR[3];
extern bool RULER_MODE;
extern float VISUAL_MARK_NEXT_PAGE_FRACTION;
extern float VISUAL_MARK_NEXT_PAGE_THRESHOLD;
extern float HIGHLIGHT_COLORS[26 * 3];
extern float TTS_RATE;
extern float MENU_SCREEN_WDITH_RATIO;
extern bool SHOW_MOST_RECENT_COMMANDS_FIRST;

std::wstring select_command_file_name(std::string command_name, std::optional<QString> root_dir) {
    if (command_name == "open_document" || command_name == "open_document_in_directory") {
        return select_document_file_name(root_dir);
    }
    else if (command_name == "source_config") {
        return select_any_file_name(root_dir);
    }
    else {
        return select_any_file_name(root_dir);
    }
}

std::wstring select_command_folder_name(std::optional<QString> root_dir) {
    QString dir_name = QFileDialog::getExistingDirectory(nullptr, "Select Folder", root_dir.value_or(QString()));
    return dir_name.toStdWString();
}

std::wstring select_document_file_name(std::optional<QString> root_dir) {
    if (DEFAULT_OPEN_FILE_PATH.size() == 0) {

        QString file_name = QFileDialog::getOpenFileName(nullptr, "Select Document", root_dir.value_or(""), "Documents (*.pdf *.epub *.cbz)");
        return file_name.toStdWString();
    }
    else {

        QFileDialog fd = QFileDialog(nullptr, "Select Document", root_dir.value_or(""), "Documents (*.pdf *.epub *.cbz)");
        fd.setDirectory(QString::fromStdWString(DEFAULT_OPEN_FILE_PATH));
        if (fd.exec()) {

            QString file_name = fd.selectedFiles().first();
            return file_name.toStdWString();
        }
        else {
            return L"";
        }
    }

}

std::wstring select_json_file_name(std::optional<QString> root_dir) {
    QString file_name = QFileDialog::getSaveFileName(nullptr, "Select Document", root_dir.value_or(""), "Documents (*.json )");
    return file_name.toStdWString();
}

std::wstring select_any_file_name(std::optional<QString> root_dir) {
    QString file_name = QFileDialog::getSaveFileName(nullptr, "Select File", root_dir.value_or(""), "Any (*)");
    return file_name.toStdWString();
}

std::wstring select_new_json_file_name(std::optional<QString> root_dir) {
    QString file_name = QFileDialog::getSaveFileName(nullptr, "Select Document", root_dir.value_or(""), "Documents (*.json )");
    return file_name.toStdWString();
}

std::wstring select_new_pdf_file_name(std::optional<QString> root_dir) {
    QString file_name = QFileDialog::getSaveFileName(nullptr, "Select Document", root_dir.value_or(""), "Documents (*.pdf )");
    return file_name.toStdWString();
}


std::vector<ConfigFileChangeListener*> ConfigFileChangeListener::registered_listeners;

ConfigFileChangeListener::ConfigFileChangeListener() {
    registered_listeners.push_back(this);
}

ConfigFileChangeListener::~ConfigFileChangeListener() {
    registered_listeners.erase(std::find(registered_listeners.begin(), registered_listeners.end(), this));
}

void ConfigFileChangeListener::notify_config_file_changed(ConfigManager* new_config_manager) {
    for (auto* it : ConfigFileChangeListener::registered_listeners) {
        it->on_config_file_changed(new_config_manager);
    }
}

bool HierarchialSortFilterProxyModel::filterAcceptsRow(int source_row, const QModelIndex& source_parent) const
{
    // custom behaviour :
    if (filterRegularExpression().pattern().size() == 0)
    {
        // get source-model index for current row
        QModelIndex source_index = sourceModel()->index(source_row, this->filterKeyColumn(), source_parent);
        if (source_index.isValid())
        {
            // check current index itself :
            QString key = sourceModel()->data(source_index, filterRole()).toString();

            bool parent_contains = key.contains(filterRegularExpression());

            if (parent_contains) return true;

            // if any of children matches the filter, then current index matches the filter as well
            int i, nb = sourceModel()->rowCount(source_index);
            for (i = 0; i < nb; ++i)
            {
                if (filterAcceptsRow(i, source_index))
                {
                    return true;
                }
            }
            return false;
        }
    }
    // parent call for initial behaviour
    return QSortFilterProxyModel::filterAcceptsRow(source_row, source_parent);
}

AndroidSelector::AndroidSelector(QWidget* parent) : QWidget(parent) {
    //     layout = new QVBoxLayout();

    main_widget = dynamic_cast<MainWidget*>(parent);
    int current_colorscheme_index = main_widget->get_current_colorscheme_index();
    bool horizontal_locked = main_widget->horizontal_scroll_locked;
    bool fullscreen = main_widget->isFullScreen();
    bool ruler = main_widget->is_visual_mark_mode();
    bool speaking = main_widget->is_reading;
    bool portaling = main_widget->is_pending_link_source_filled();
    bool fit_mode = main_widget->last_smart_fit_page.has_value();

    main_menu = new TouchMainMenu(fit_mode, portaling, fullscreen, ruler, speaking, horizontal_locked, current_colorscheme_index, this);


    //    set_rect_config_button = new QPushButton("Rect Config", this);
    //    goto_page_button = new QPushButton("Goto Page", this);
    //    fullscreen_button = new QPushButton("Fullscreen", this);
    //    select_text_button = new QPushButton("Select Text", this);
    //    open_document_button = new QPushButton("Open New Document", this);
    //    open_prev_document_button = new QPushButton("Open Previous Document", this);
    //    command_button = new QPushButton("Command", this);
    //    visual_mode_button = new QPushButton("Visual Mark Mode", this);
    //    search_button = new QPushButton("Search", this);
    //    set_background_color = new QPushButton("Background Color", this);
    //    set_dark_mode_contrast = new QPushButton("Dark Mode Contrast", this);
    //    set_ruler_mode = new QPushButton("Ruler Mode", this);
    //    restore_default_config_button = new QPushButton("Restore Default Config", this);
    //    toggle_dark_mode_button = new QPushButton("Toggle Dark Mode", this);
    //    ruler_mode_bounds_config_button = new QPushButton("Configure Ruler Mode", this);
    //    test_rectangle_select_ui = new QPushButton("Rectangle Select", this);

    //    layout->addWidget(set_rect_config_button);
    //    layout->addWidget(goto_page_button);
    //    layout->addWidget(fullscreen_button);
    //    layout->addWidget(select_text_button);
    //    layout->addWidget(open_document_button);
    //    layout->addWidget(open_prev_document_button);
    //    layout->addWidget(command_button);
    //    layout->addWidget(visual_mode_button);
    //    layout->addWidget(search_button);
    //    layout->addWidget(set_background_color);
    //    layout->addWidget(set_dark_mode_contrast);
    //    layout->addWidget(set_ruler_mode);
    //    layout->addWidget(restore_default_config_button);
    //    layout->addWidget(toggle_dark_mode_button);
    //    layout->addWidget(ruler_mode_bounds_config_button);
    //    layout->addWidget(test_rectangle_select_ui);


    QObject::connect(main_menu, &TouchMainMenu::fullscreenClicked, [&]() {
        //main_widget->current_widget = {};
        assert(main_widget->current_widget_stack.back() == this);
        main_widget->pop_current_widget();
        //deleteLater();
        main_widget->toggle_fullscreen();
        });

    QObject::connect(main_menu, &TouchMainMenu::selectTextClicked, [&]() {
        //main_widget->current_widget = {};
        //deleteLater();
        assert(main_widget->current_widget_stack.back() == this);
        main_widget->pop_current_widget();
        main_widget->handle_mobile_selection();
        main_widget->invalidate_render();
        });

    QObject::connect(main_menu, &TouchMainMenu::openNewDocClicked, [&]() {
        //main_widget->current_widget = {};
        //deleteLater();
        assert(main_widget->current_widget_stack.back() == this);
        main_widget->pop_current_widget();
        main_widget->run_command_with_name("open_document");
        });

    QObject::connect(main_menu, &TouchMainMenu::openPrevDocClicked, [&]() {
        main_widget->run_command_with_name("open_prev_doc", true);
        });

    QObject::connect(main_menu, &TouchMainMenu::highlightsClicked, [&]() {
        main_widget->run_command_with_name("goto_highlight", true);
        });

    QObject::connect(main_menu, &TouchMainMenu::tocClicked, [&]() {
        main_widget->run_command_with_name("goto_toc", true);
        });

    QObject::connect(main_menu, &TouchMainMenu::bookmarksClicked, [&]() {
        main_widget->run_command_with_name("goto_bookmark", true);
        });

    QObject::connect(main_menu, &TouchMainMenu::hintClicked, [&]() {
        //main_widget->run_command_with_name("toggle_rect_hints", true);

        main_widget->toggle_scratchpad_mode();
        main_widget->pop_current_widget();

        main_widget->invalidate_render();

        });

    QObject::connect(main_menu, &TouchMainMenu::commandsClicked, [&]() {
        main_widget->run_command_with_name("command", true);
        });

    QObject::connect(main_menu, &TouchMainMenu::drawingModeClicked, [&]() {
        main_widget->run_command_with_name("toggle_freehand_drawing_mode", true);
        });

    QObject::connect(main_menu, &TouchMainMenu::settingsClicked, [&]() {
        //TouchConfigMenu* config_menu = new TouchConfigMenu(main_widget);
        main_widget->show_touch_settings_menu();

        //TouchSettings* config_menu = new TouchSettings(main_widget);
        //assert(main_widget->current_widget_stack.back() == this);
        //main_widget->pop_current_widget();

        //main_widget->set_current_widget(config_menu);
        //main_widget->show_current_widget();

        });

    QObject::connect(main_menu, &TouchMainMenu::rulerModeClicked, [&]() {
        main_widget->android_handle_visual_mode();
        //main_widget->current_widget = {};
        //deleteLater();
        assert(main_widget->current_widget_stack.back() == this);
        //main_widget->pop_current_widget();
        main_widget->invalidate_render();
        });

    QObject::connect(main_menu, &TouchMainMenu::searchClicked, [&]() {
        main_widget->run_command_with_name("search", true);
        });

    QObject::connect(main_menu, &TouchMainMenu::addBookmarkClicked, [&]() {
        main_widget->run_command_with_name("add_bookmark", true);
        });

    QObject::connect(main_menu, &TouchMainMenu::portalClicked, [&]() {
        main_widget->run_command_with_name("portal", true);
        });

    QObject::connect(main_menu, &TouchMainMenu::deletePortalClicked, [&]() {
        main_widget->run_command_with_name("delete_portal", true);
        });

    QObject::connect(main_menu, &TouchMainMenu::globalBookmarksClicked, [&]() {
        main_widget->run_command_with_name("goto_bookmark_g", true);
        });

    QObject::connect(main_menu, &TouchMainMenu::globalHighlightsClicked, [&]() {
        main_widget->run_command_with_name("goto_highlight_g", true);
        });

    QObject::connect(main_menu, &TouchMainMenu::ttsClicked, [&]() {
        main_widget->run_command_with_name("start_reading", true);
        });

    QObject::connect(main_menu, &TouchMainMenu::horizontalLockClicked, [&]() {
        main_widget->run_command_with_name("toggle_horizontal_scroll_lock");
        });

    //    QObject::connect(set_background_color, &QPushButton::pressed, [&](){

    //        auto command = main_widget->command_manager->get_command_with_name("setconfig_background_color");
    //        main_widget->current_widget = {};
    //        deleteLater();
    //        main_widget->handle_command_types(std::move(command), 0);
    //    });

    //    QObject::connect(set_rect_config_button, &QPushButton::pressed, [&](){

    //        auto command = main_widget->command_manager->get_command_with_name("setconfig_portrait_back_ui_rect");
    //        main_widget->current_widget = {};
    //        deleteLater();
    //        main_widget->handle_command_types(std::move(command), 0);
    //    });

    //    QObject::connect(set_dark_mode_contrast, &QPushButton::pressed, [&](){

    //        main_widget->current_widget = {};
    //        deleteLater();

    //        main_widget->current_widget = new FloatConfigUI(main_widget, &DARK_MODE_CONTRAST, 0.0f, 1.0f);
    //        main_widget->current_widget->show();
    //    });

    //    QObject::connect(set_ruler_mode, &QPushButton::pressed, [&](){

    //        auto command = main_widget->command_manager->get_command_with_name("setconfig_ruler_mode");
    //        main_widget->current_widget = {};
    //        deleteLater();
    //        main_widget->handle_command_types(std::move(command), 0);

    //    });

    //    QObject::connect(restore_default_config_button, &QPushButton::pressed, [&](){

    //        main_widget->current_widget = {};
    //        deleteLater();
    //        main_widget->restore_default_config();

    //    });

    QObject::connect(main_menu, &TouchMainMenu::darkColorschemeClicked, [&]() {
        main_widget->set_dark_mode();
        //main_widget->current_widget = {};
        //deleteLater();
        assert(main_widget->current_widget_stack.back() == this);
        //main_widget->pop_current_widget();
        main_widget->invalidate_render();
        });

    QObject::connect(main_menu, &TouchMainMenu::lightColorschemeClicked, [&]() {
        main_widget->set_light_mode();
        //main_widget->current_widget = {};
        //deleteLater();
        assert(main_widget->current_widget_stack.back() == this);
        //main_widget->pop_current_widget();
        main_widget->invalidate_render();
        });

    QObject::connect(main_menu, &TouchMainMenu::customColorschemeClicked, [&]() {
        main_widget->set_custom_color_mode();
        //main_widget->current_widget = {};
        //deleteLater();
        assert(main_widget->current_widget_stack.back() == this);
        //main_widget->pop_current_widget();
        main_widget->invalidate_render();
        });

    QObject::connect(main_menu, &TouchMainMenu::downloadPaperClicked, [&]() {
        main_widget->pop_current_widget();
        main_widget->download_paper_under_cursor(true);
        main_widget->invalidate_render();
        });


    QObject::connect(main_menu, &TouchMainMenu::fitToPageWidthClicked, [&]() {

        if (main_widget->last_smart_fit_page) {
            main_widget->last_smart_fit_page = {};
            //main_widget->pop_current_widget();
            main_widget->invalidate_render();
        }
        else {
            //main_widget->main_document_view->fit_to_page_width(true);
            main_widget->handle_fit_to_page_width(true);
            int current_page = main_widget->get_current_page_number();
            main_widget->last_smart_fit_page = current_page;

            //main_widget->pop_current_widget();
            main_widget->invalidate_render();
        }
        });
    //    QObject::connect(ruler_mode_bounds_config_button, &QPushButton::pressed, [&](){
    ////        auto command = main_widget->command_manager->get_command_with_name("toggle_dark_mode");
    //        main_widget->current_widget = nullptr;
    //        deleteLater();
    //        RangeConfigUI* config_ui = new RangeConfigUI(main_widget, &VISUAL_MARK_NEXT_PAGE_FRACTION, &VISUAL_MARK_NEXT_PAGE_THRESHOLD);
    //        main_widget->current_widget = config_ui;
    //        main_widget->current_widget->show();
    ////        main_widget->handle_command_types(std::move(command), 0);
    //    });

    QObject::connect(main_menu, &TouchMainMenu::gotoPageClicked, [&]() {
        //main_widget->current_widget = nullptr;
        //deleteLater();
        assert(main_widget->current_widget_stack.back() == this);
        main_widget->pop_current_widget();
        PageSelectorUI* page_ui = new PageSelectorUI(main_widget,
            main_widget->get_current_page_number(),
            main_widget->current_document_page_count());

        main_widget->set_current_widget(page_ui);
        main_widget->show_current_widget();
        //main_widget->current_widget = page_ui;
        //main_widget->current_widget->show();
        });

    //    QObject::connect(test_rectangle_select_ui, &QPushButton::pressed, [&](){
    ////        auto command = main_widget->command_manager->get_command_with_name("toggle_dark_mode");
    ////        main_widget->current_widget = {};
    //        RectangleConfigUI* configui = new RectangleConfigUI(main_widget, &testrect);
    //        main_widget->current_widget = configui;
    //        configui->show();

    //        deleteLater();
    ////        main_widget->handle_command_types(std::move(command), 0);
    //    });

    //     layout->insertStretch(-1, 1);

    //     this->setLayout(layout);
}

void AndroidSelector::resizeEvent(QResizeEvent* resize_event) {
    QWidget::resizeEvent(resize_event);
    int parent_width = parentWidget()->width();
    int parent_height = parentWidget()->height();

    //float parent_width_in_centimeters = static_cast<float>(parent_width) / logicalDpiX() * 2.54f;
    //float parent_height_in_centimeters = static_cast<float>(parent_height) / logicalDpiY() * 2.54f;
    int ten_cm = static_cast<int>(12 * logicalDpiX() / 2.54f);

    int w = static_cast<int>(parent_width * 0.9f);
    int h = parent_height;

    w = std::min(w, ten_cm);
    h = std::min(h, ten_cm);

    main_menu->resize(w, h);
    setFixedSize(w, h);

    //    list_view->setFixedSize(parent_width * 0.9f, parent_height);
    move((parent_width - w) / 2, (parent_height - h) / 2);

}

//TextSelectionButtons::TextSelectionButtons(MainWidget* parent) : QWidget(parent) {

//    QHBoxLayout* layout = new QHBoxLayout();

//    main_widget = parent;
//    copy_button = new QPushButton("Copy");
//    search_in_scholar_button = new QPushButton("Search Scholar");
//    search_in_google_button = new QPushButton("Search Google");
//    highlight_button = new QPushButton("Highlight");

//    QObject::connect(copy_button, &QPushButton::clicked, [&](){
//        copy_to_clipboard(main_widget->selected_text);
//    });

//    QObject::connect(search_in_scholar_button, &QPushButton::clicked, [&](){
//        search_custom_engine(main_widget->selected_text, L"https://scholar.google.com/scholar?&q=");
//    });

//    QObject::connect(search_in_google_button, &QPushButton::clicked, [&](){
//        search_custom_engine(main_widget->selected_text, L"https://www.google.com/search?q=");
//    });

//    QObject::connect(highlight_button, &QPushButton::clicked, [&](){
//        main_widget->handle_touch_highlight();
//    });

//    layout->addWidget(copy_button);
//    layout->addWidget(search_in_scholar_button);
//    layout->addWidget(search_in_google_button);
//    layout->addWidget(highlight_button);

//    this->setLayout(layout);
//}

//void TextSelectionButtons::resizeEvent(QResizeEvent* resize_event) {
//    QWidget::resizeEvent(resize_event);
//    int parent_width = parentWidget()->width();
//    int parent_height = parentWidget()->height();

//    setFixedSize(parent_width, parent_height / 5);
////    list_view->setFixedSize(parent_width * 0.9f, parent_height);
//    move(0, 0);

//}

TouchTextSelectionButtons::TouchTextSelectionButtons(MainWidget* parent) : QWidget(parent) {
    main_widget = parent;
    buttons_ui = new TouchCopyOptions(this);
    this->setAttribute(Qt::WA_NoMousePropagation);

    QObject::connect(buttons_ui, &TouchCopyOptions::copyClicked, [&]() {
        copy_to_clipboard(main_widget->get_selected_text());
        main_widget->clear_selection_indicators();
        });

    QObject::connect(buttons_ui, &TouchCopyOptions::searchClicked, [&]() {
        main_widget->perform_search(main_widget->get_selected_text(), false);
        main_widget->show_search_buttons();
        main_widget->clear_selection_indicators();
        });

    QObject::connect(buttons_ui, &TouchCopyOptions::scholarClicked, [&]() {
        search_custom_engine(main_widget->get_selected_text(), L"https://scholar.google.com/scholar?&q=");
        main_widget->clear_selection_indicators();
        });

    QObject::connect(buttons_ui, &TouchCopyOptions::googleClicked, [&]() {
        search_custom_engine(main_widget->get_selected_text(), L"https://www.google.com/search?q=");
        main_widget->clear_selection_indicators();
        });

    QObject::connect(buttons_ui, &TouchCopyOptions::highlightClicked, [&]() {
        main_widget->handle_touch_highlight();
        main_widget->clear_selection_indicators();
        });

    QObject::connect(buttons_ui, &TouchCopyOptions::downloadClicked, [&]() {
        main_widget->download_selected_text();
        main_widget->clear_selection_indicators();
        });

    QObject::connect(buttons_ui, &TouchCopyOptions::smartJumpClicked, [&]() {
        main_widget->smart_jump_to_selected_text();
        main_widget->clear_selection_indicators();
        });
}

DrawControlsUI::DrawControlsUI(MainWidget* parent) : QWidget(parent) {
    main_widget = parent;
    controls_ui = new TouchDrawControls(parent->freehand_thickness, parent->get_current_freehand_type(), this);
    this->setAttribute(Qt::WA_NoMousePropagation);

    QObject::connect(controls_ui, &TouchDrawControls::exitDrawModePressed, [&]() {
        main_widget->exit_freehand_drawing_mode();
        });

    QObject::connect(controls_ui, &TouchDrawControls::changeColorPressed, [&](int color_index) {
        main_widget->current_freehand_type = 'a' + color_index;
        });

    QObject::connect(controls_ui, &TouchDrawControls::enablePenDrawModePressed, [&]() {
        main_widget->set_pen_drawing_mode(true);
        });

    QObject::connect(controls_ui, &TouchDrawControls::screenshotPressed, [&]() {
        if (main_widget->is_scratchpad_mode()) {
            main_widget->run_command_with_name("copy_drawings_from_scratchpad");
        }
        else {
            main_widget->run_command_with_name("copy_screenshot_to_scratchpad");
        }
        });

    QObject::connect(controls_ui, &TouchDrawControls::saveScratchpadPressed, [&]() {
        main_widget->run_command_with_name("save_scratchpad");
        main_widget->invalidate_render();
        });

    QObject::connect(controls_ui, &TouchDrawControls::loadScratchpadPressed, [&]() {
        main_widget->run_command_with_name("load_scratchpad");
        main_widget->invalidate_render();
        });

    QObject::connect(controls_ui, &TouchDrawControls::movePressed, [&]() {
        main_widget->run_command_with_name("select_freehand_drawings");
        main_widget->invalidate_render();
        });

    QObject::connect(controls_ui, &TouchDrawControls::toggleScratchpadPressed, [&]() {
        main_widget->run_command_with_name("toggle_scratchpad_mode");
        main_widget->invalidate_render();
        });

    QObject::connect(controls_ui, &TouchDrawControls::disablePenDrawModePressed, [&]() {
        main_widget->set_hand_drawing_mode(true);
        });

    QObject::connect(controls_ui, &TouchDrawControls::eraserPressed, [&]() {
        main_widget->run_command_with_name("delete_freehand_drawings");
        });

    QObject::connect(controls_ui, &TouchDrawControls::penSizeChanged, [&](qreal val) {
        main_widget->set_freehand_thickness(val);
        });


}
void DrawControlsUI::resizeEvent(QResizeEvent* resize_event) {
    QWidget::resizeEvent(resize_event);

    int pwidth = parentWidget()->width();
    int width = parentWidget()->width() * 3 / 4;
    int height = std::max(parentWidget()->height() / 16, 50);

    controls_ui->move(0, 0);
    controls_ui->resize(width, height);
    move((pwidth - width) / 2, height);
    setFixedSize(width, height);

}

void TouchTextSelectionButtons::resizeEvent(QResizeEvent* resize_event) {
    QWidget::resizeEvent(resize_event);

    int pwidth = parentWidget()->width();
    int width = parentWidget()->width() * 3 / 4;
    int height = parentWidget()->height() / 16;

    buttons_ui->move(0, 0);
    buttons_ui->resize(width, height);
    move((pwidth - width) / 2, height);
    //    setFixedSize(0, 0);
    setFixedSize(width, height);

}

HighlightButtons::HighlightButtons(MainWidget* parent) : QWidget(parent) {
    main_widget = parent;
    //layout = new QHBoxLayout();

    //delete_highlight_button = new QPushButton("Delete");
    //buttons_widget = new 
    highlight_buttons = new TouchHighlightButtons(main_widget->get_current_selected_highlight_type(), this);

    QObject::connect(highlight_buttons, &TouchHighlightButtons::deletePressed, [&]() {
        main_widget->handle_delete_selected_highlight();
        hide();
        });

    QObject::connect(highlight_buttons, &TouchHighlightButtons::editPressed, [&]() {
        main_widget->run_command_with_name("edit_selected_highlight");
        //main_widget->handle_delete_selected_highlight();
        hide();
        });

    QObject::connect(highlight_buttons, &TouchHighlightButtons::changeColorPressed, [&](int index) {
        //float* color = &HIGHLIGHT_COLORS[3 * index];

        //main_widget->handle_delete_selected_highlight();
        if (index < 26) {
            main_widget->change_selected_highlight_type('a' + index);
        }
        else {
            main_widget->change_selected_highlight_type('A' + index - 26);
        }
        hide();
        main_widget->invalidate_render();
        //main_widget->highlight_buttons = nullptr;
        //deleteLater();
        });

    //layout->addWidget(delete_highlight_button);
    //this->setLayout(layout);
}

void HighlightButtons::resizeEvent(QResizeEvent* resize_event) {

    QWidget::resizeEvent(resize_event);

    int parent_width = parentWidget()->width();
    int parent_height = parentWidget()->height();

    int dpi = physicalDpiY();
    float parent_height_in_centimeters = static_cast<float>(parent_height) / dpi * 2.54f;

    //int w = static_cast<int>(parent_width / 5);
    int w = parent_width;
    int h = static_cast<int>(static_cast<float>(dpi) / 2.54f);
    w = std::max(w, h * 6);

    setFixedSize(w, h);
    highlight_buttons->resize(w, h);
    move((parent_width - w) / 2, parent_height / 5);
}


SearchButtons::SearchButtons(MainWidget* parent) : QWidget(parent) {
    main_widget = parent;
    //layout = new QHBoxLayout(this);

//    delete_highlight_button = new QPushButton("Delete");
//    QObject::connect(delete_highlight_button, &QPushButton::clicked, [&](){
//        main_widget->handle_delete_selected_highlight();
//        hide();
//        main_widget->highlight_buttons = nullptr;
//        deleteLater();
//    });
    //next_match_button = new QPushButton("next");
    //prev_match_button = new QPushButton("prev");
    //goto_initial_location_button = new QPushButton("initial");
    buttons_widget = new TouchSearchButtons(this);

    QObject::connect(buttons_widget, &TouchSearchButtons::nextPressed, [&]() {
        //main_widget->render_widget->goto_search_result(1);
        main_widget->run_command_with_name("next_item");
        main_widget->validate_render();
        });

    QObject::connect(buttons_widget, &TouchSearchButtons::previousPressed, [&]() {
        main_widget->run_command_with_name("previous_item");
        //main_widget->render_widget->goto_search_result(-1);
        main_widget->validate_render();
        });

    QObject::connect(buttons_widget, &TouchSearchButtons::initialPressed, [&]() {
        main_widget->goto_mark('/');
        main_widget->invalidate_render();
        });


    //layout->addWidget(next_match_button);
    //layout->addWidget(goto_initial_location_button);
    //layout->addWidget(prev_match_button);

    //this->setLayout(layout);
}

void SearchButtons::resizeEvent(QResizeEvent* resize_event) {

    QWidget::resizeEvent(resize_event);
    int parent_width = parentWidget()->width();
    int parent_height = parentWidget()->height();

    int width = 2 * parentWidget()->width() / 3;
    int height = parentWidget()->height() / 12;


    buttons_widget->resize(width, height);
    setFixedSize(width, height);
    //layout->update();
    move((parent_width - width) / 2, parent_height - 3 * height / 2);
}

ConfigUI::ConfigUI(std::string name, MainWidget* parent) : QWidget(parent) {
    main_widget = parent;
    config_name = name;
}

void ConfigUI::on_change() {
    main_widget->on_config_changed(config_name);
}

void ConfigUI::set_should_persist(bool val) {
    this->should_persist = val;
}

void ConfigUI::resizeEvent(QResizeEvent* resize_event) {
    QWidget::resizeEvent(resize_event);
    int parent_width = parentWidget()->width();
    int parent_height = parentWidget()->height();

    setFixedSize(2 * parent_width / 3, parent_height / 2);
    move(parent_width / 6, parent_height / 4);
}

Color3ConfigUI::Color3ConfigUI(std::string name, MainWidget* parent, float* config_location_) : ConfigUI(name, parent) {
    color_location = config_location_;
    color_picker = new QColorDialog(this);
    color_picker->show();

    connect(color_picker, &QColorDialog::colorSelected, [&](const QColor& color) {
        convert_qcolor_to_float3(color, color_location);
        main_widget->invalidate_render();
        on_change();

        if (should_persist) {
            main_widget->persist_config();
        }
        });

}

void Color3ConfigUI::resizeEvent(QResizeEvent* resize_event) {
    QWidget::resizeEvent(resize_event);
    int parent_width = parentWidget()->width();
    int parent_height = parentWidget()->height();

    setFixedSize(2 * parent_width / 3, parent_height / 2);
    color_picker->resize(width(), height());

    move(parent_width / 6, parent_height / 4);
}

Color4ConfigUI::Color4ConfigUI(std::string name, MainWidget* parent, float* config_location_) : ConfigUI(name, parent) {
    color_location = config_location_;
    color_picker = new QColorDialog(this);
    color_picker->show();

    connect(color_picker, &QColorDialog::colorSelected, [&](const QColor& color) {
        convert_qcolor_to_float4(color, color_location);
        main_widget->invalidate_render();
        on_change();
        if (should_persist) {
            main_widget->persist_config();
        }
        });
}

MacroConfigUI::MacroConfigUI(std::string name, MainWidget* parent, std::wstring* config_location, std::wstring initial_macro) : ConfigUI(name, parent) {

    macro_editor = new TouchMacroEditor(utf8_encode(initial_macro), this, parent);

    connect(macro_editor, &TouchMacroEditor::macroConfirmed, [&, config_location](std::string macro) {
        //convert_qcolor_to_float4(color, color_location);
        (*config_location) = utf8_decode(macro);
        on_change();
        if (should_persist) {
            main_widget->persist_config();
        }
        main_widget->pop_current_widget();
        });

    QObject::connect(macro_editor, &TouchMacroEditor::canceled, [&]() {
        main_widget->pop_current_widget();
        });


}

FloatConfigUI::FloatConfigUI(std::string name, MainWidget* parent, float* config_location, float min_value_, float max_value_) : ConfigUI(name, parent) {

    min_value = min_value_;
    max_value = max_value_;
    float_location = config_location;

    int current_value = static_cast<int>((*config_location - min_value) / (max_value - min_value) * 100);
    slider = new TouchSlider(0, 100, current_value, this);
    QObject::connect(slider, &TouchSlider::itemSelected, [&](int val) {
        float value = min_value + (static_cast<float>(val) / 100.0f) * (max_value - min_value);
        *float_location = value;
        on_change();
        main_widget->invalidate_render();
        main_widget->pop_current_widget();
        });

    QObject::connect(slider, &TouchSlider::canceled, [&]() {
        main_widget->pop_current_widget();
        });

}


IntConfigUI::IntConfigUI(std::string name, MainWidget* parent, int* config_location, int min_value_, int max_value_) : ConfigUI(name, parent) {

    min_value = min_value_;
    max_value = max_value_;
    int_location = config_location;

    int current_value = *config_location;
    slider = new TouchSlider(min_value, max_value, current_value, this);
    QObject::connect(slider, &TouchSlider::itemSelected, [&](int val) {
        *int_location = val;
        on_change();
        main_widget->invalidate_render();
        main_widget->pop_current_widget();
        });

    QObject::connect(slider, &TouchSlider::canceled, [&]() {
        main_widget->pop_current_widget();
        });

}


PageSelectorUI::PageSelectorUI(MainWidget* parent, int current, int num_pages) : ConfigUI("", parent) {

    page_selector = new TouchPageSelector(0, num_pages - 1, current, this);

    QObject::connect(page_selector, &TouchPageSelector::pageSelected, [&](int val) {
        main_widget->goto_page_with_page_number(val);
        main_widget->invalidate_render();
        });

}

void PageSelectorUI::resizeEvent(QResizeEvent* resize_event) {
    QWidget::resizeEvent(resize_event);
    int parent_width = parentWidget()->width();
    int parent_height = parentWidget()->height();

    int w = 2 * parent_width / 3;
    int h = parent_height / 6;
    page_selector->resize(w, h);

    setFixedSize(w, h);
    move((parent_width - w) / 2, parent_height - 2 * h);
}

AudioUI::AudioUI(MainWidget* parent) : ConfigUI("", parent) {

    buttons = new TouchAudioButtons(this);
    buttons->set_rate(TTS_RATE);

    QObject::connect(buttons, &TouchAudioButtons::playPressed, [&]() {
        //main_widget->main_document_view->goto_page(val);
        //main_widget->invalidate_render();
        main_widget->handle_play();
        });

    QObject::connect(buttons, &TouchAudioButtons::stopPressed, [&]() {
        //main_widget->main_document_view->goto_page(val);
        //main_widget->invalidate_render();
        main_widget->handle_stop_reading();
        });

    QObject::connect(buttons, &TouchAudioButtons::pausePressed, [&]() {
        //main_widget->main_document_view->goto_page(val);
        //main_widget->invalidate_render();
        main_widget->handle_pause();
        });


    QObject::connect(buttons, &TouchAudioButtons::rateChanged, [&](qreal rate) {
        TTS_RATE = rate;
        buttons->set_rate(TTS_RATE);
        main_widget->handle_pause();
        main_widget->handle_play();
        });
    //QObject::connect(buttons, &TouchAudioButtons::speedIncreasePressed, [&](){
    //    TTS_RATE += 0.1;
    //    if (TTS_RATE > 1.0f) {
    //        TTS_RATE = 1.0f;
    //    }
    //    buttons->set_rate(TTS_RATE);
    //});

    //QObject::connect(buttons, &TouchAudioButtons::speedDecreasePressed, [&](){
    //    TTS_RATE -= 0.1;
    //    if (TTS_RATE < -1.0f) {
    //        TTS_RATE = -1.0f;
    //    }
    //    buttons->set_rate(TTS_RATE);
    //});
}

void AudioUI::resizeEvent(QResizeEvent* resize_event) {
    QWidget::resizeEvent(resize_event);
    int parent_width = parentWidget()->width();
    int parent_height = parentWidget()->height();

    int w = parent_width;
    int h = parent_height / 6;
    buttons->resize(w, h);

    setFixedSize(w, h);
    move((parent_width - w) / 2, parent_height - h);
}



BoolConfigUI::BoolConfigUI(std::string name_, MainWidget* parent, bool* config_location, QString qname) : ConfigUI(name_, parent) {
    bool_location = config_location;

    checkbox = new TouchCheckbox(qname, *config_location, this);
    QObject::connect(checkbox, &TouchCheckbox::itemSelected, [&](bool new_state) {
        *bool_location = static_cast<bool>(new_state);
        main_widget->invalidate_render();
        on_change();
        if (should_persist) {
            main_widget->persist_config();
        }

        main_widget->pop_current_widget();
        });

    QObject::connect(checkbox, &TouchCheckbox::canceled, [&]() {
        main_widget->pop_current_widget();
        });
}

void BoolConfigUI::resizeEvent(QResizeEvent* resize_event) {
    QWidget::resizeEvent(resize_event);
    int parent_width = parentWidget()->width();
    int parent_height = parentWidget()->height();

    int five_cm = static_cast<int>(12 * logicalDpiX() / 2.54f);

    int w = 2 * parent_width / 3;
    int h = parent_height / 2;

    w = std::min(w, five_cm);
    h = std::min(h, five_cm);

    checkbox->resize(w, h);

    setFixedSize(w, h);
    move((parent_width - w) / 2, (parent_height - h) / 2);
}

void MacroConfigUI::resizeEvent(QResizeEvent* resize_event) {
    QWidget::resizeEvent(resize_event);
    int parent_width = parentWidget()->width();
    int parent_height = parentWidget()->height();

    int w = 2 * parent_width / 3;
    int h = parent_height / 2;
    macro_editor->resize(w, h);

    setFixedSize(w, h);
    move(parent_width / 6, parent_height / 4);
}

void FloatConfigUI::resizeEvent(QResizeEvent* resize_event) {
    QWidget::resizeEvent(resize_event);
    int parent_width = parentWidget()->width();
    int parent_height = parentWidget()->height();

    int w = 2 * parent_width / 3;
    int h = parent_height / 2;
    slider->resize(w, h);

    setFixedSize(w, h);
    move(parent_width / 6, parent_height / 4);
}

void IntConfigUI::resizeEvent(QResizeEvent* resize_event) {
    QWidget::resizeEvent(resize_event);
    int parent_width = parentWidget()->width();
    int parent_height = parentWidget()->height();

    int w = 2 * parent_width / 3;
    int h = parent_height / 2;
    slider->resize(w, h);

    setFixedSize(w, h);
    move(parent_width / 6, parent_height / 4);
}

//QWidget* color3_configurator_ui(MainWidget* main_widget, void* location){
//    return new Color3ConfigUI(main_widget, (float*)location);
//}

//QWidget* color4_configurator_ui(MainWidget* main_widget, void* location){
//    return new Color4ConfigUI(main_widget, (float*)location);
//}


TouchCommandSelector::TouchCommandSelector(bool is_fuzzy, const QStringList& commands, MainWidget* mw) : QWidget(mw) {
    main_widget = mw;
    QStringList touch_commands;
    for (auto com : commands) {
        if (!(com.startsWith("toggleconfig_") || com.startsWith("setconfig_") || com.startsWith("saveconfig_") || com.startsWith("deleteconfig_") || com.startsWith("setsaveconfig_"))) {
            touch_commands.push_back(com);
        }
    }
    list_view = new TouchListView(is_fuzzy, touch_commands, -1, this);

    QObject::connect(list_view, &TouchListView::itemSelected, [&](QString val, int index) {
        //main_widget->current_widget = nullptr;
        main_widget->pop_current_widget();
        main_widget->on_command_done(val.toStdString(), val.toStdString());
        //deleteLater();
        });
}

void TouchCommandSelector::resizeEvent(QResizeEvent* resize_event) {
    QWidget::resizeEvent(resize_event);

    int parent_width = parentWidget()->size().width();
    int parent_height = parentWidget()->size().height();

    resize(parent_width * 0.9f, parent_height);
    move(parent_width * 0.05f, 0);
    list_view->resize(parent_width * 0.9f, parent_height);
}


RectangleConfigUI::RectangleConfigUI(std::string name, MainWidget* parent, UIRect* config_location) : ConfigUI(name, parent) {

    rect_location = config_location;

    bool current_enabled = config_location->enabled;

    float current_left = config_location->left;
    float current_right = config_location->right;
    float current_top = config_location->top;
    float current_bottom = config_location->bottom;

    //    layout = new QVBoxLayout();

    rectangle_select_ui = new TouchRectangleSelectUI(current_enabled,
        current_left,
        current_top,
        (current_right - current_left) / 2.0f,
        (current_bottom - current_top) / 2.0f,
        this);


    //    int current_value = static_cast<int>((*config_location - min_value) / (max_value - min_value) * 100);
    //    slider = new TouchSlider(0, 100, current_value, this);
    QObject::connect(rectangle_select_ui, &TouchRectangleSelectUI::rectangleSelected, [&](bool enabled, qreal left, qreal right, qreal top, qreal bottom) {

        rect_location->enabled = enabled;
        rect_location->left = left;
        rect_location->right = right;
        rect_location->top = top;
        rect_location->bottom = bottom;

        on_change();
        if (should_persist) {
            main_widget->persist_config();
        }
        main_widget->invalidate_render();
        //main_widget->current_widget = nullptr;
        //deleteLater();
        main_widget->pop_current_widget();
        });

}

//bool RectangleConfigUI::eventFilter(QObject *obj, QEvent *event){
//    if ((obj == parentWidget()) && (event->type() == QEvent::Type::Resize)){

//        QResizeEvent* resize_event = static_cast<QResizeEvent*>(event);
//        int parent_width = resize_event->size().width();
//        int parent_height = resize_event->size().height();

//        bool res = QObject::eventFilter(obj, event);

//        qDebug() << "resizing to " << parent_width << " " << parent_height;
//        rectangle_select_ui->resize(parent_width, parent_height);
//        setFixedSize(parent_width, parent_height);

////        setFixedSize(parent_width, parent_height);
//        move(0, 0);
//        return res;
//    }
//    else{
//        return QObject::eventFilter(obj, event);
//    }
//}

void RectangleConfigUI::resizeEvent(QResizeEvent* resize_event) {
    QWidget::resizeEvent(resize_event);
    move(0, 0);
    //    rectangle_select_ui->resize(resize_event->size().width(), resize_event->size().height());
    setFixedSize(parentWidget()->size());
    rectangle_select_ui->resize(parentWidget()->size());

}

RangeConfigUI::RangeConfigUI(std::string name, MainWidget* parent, float* top_config_location, float* bottom_config_location) : ConfigUI(name, parent) {

    //    range_location = config_location;
    top_location = top_config_location;
    bottom_location = bottom_config_location;

    float current_top = -(*top_location);
    float current_bottom = -(*bottom_location) + 1;


    range_select_ui = new TouchRangeSelectUI(current_top, current_bottom, this);

    // force a resize event in order to have correct sizes
    resize(parent->width(), parent->height());


    QObject::connect(range_select_ui, &TouchRangeSelectUI::rangeSelected, [&](qreal top, qreal bottom) {

        *top_location = -top;
        *bottom_location = -bottom + 1;

        on_change();
        if (should_persist) {
            main_widget->persist_config();
        }
        main_widget->invalidate_render();
        //main_widget->current_widget = nullptr;
        //deleteLater();
        main_widget->pop_current_widget();
        });

    QObject::connect(range_select_ui, &TouchRangeSelectUI::rangeCanceled, [&]() {
        main_widget->invalidate_render();
        //main_widget->current_widget = nullptr;
        //deleteLater();
        main_widget->pop_current_widget();
        });

}

void RangeConfigUI::resizeEvent(QResizeEvent* resize_event) {
    QWidget::resizeEvent(resize_event);
    move(0, 0);
    range_select_ui->resize(resize_event->size().width(), resize_event->size().height());

}
QList<QStandardItem*> CommandSelector::get_item(std::string command_name) {

    std::string command_key = "";

    if (key_map.find(command_name) != key_map.end()) {
        const std::vector<std::string>& command_keys = key_map[command_name];
        for (size_t i = 0; i < command_keys.size(); i++) {
            const std::string& ck = command_keys[i];
            if (i > 0) {
                command_key += " | ";
            }
            command_key += ck;
        }

    }
    QStandardItem* name_item = new QStandardItem(QString::fromStdString(command_name));
    QStandardItem* key_item = new QStandardItem(QString::fromStdString(command_key));
    key_item->setTextAlignment(Qt::AlignVCenter | Qt::AlignRight);
    return (QList<QStandardItem*>() << name_item << key_item);
}

QStandardItemModel* CommandSelector::get_standard_item_model(std::vector<std::string> command_names) {

    QStandardItemModel* res = new QStandardItemModel(this);

    for (size_t i = 0; i < command_names.size(); i++) {
        res->appendRow(get_item(command_names[i]));
    }
    return res;
}

QStandardItemModel* CommandSelector::get_standard_item_model(QStringList command_names) {

    std::vector<std::string> std_command_names;

    for (int i = 0; i < command_names.size(); i++) {
        std_command_names.push_back(command_names.at(i).toStdString());
    }
    return get_standard_item_model(std_command_names);
}


QString CommandSelector::get_view_stylesheet_type_name() {
    return "QTableView";
}

void CommandSelector::on_select(const QModelIndex& index) {
    bool is_numeric = false;
    line_edit->text().toInt(&is_numeric);
    std::string query = line_edit->text().toStdString();

    // when the command text is just a number, we handle it differently by jumping to the page number
    if (is_numeric && !index.isValid()){
        main_widget->pop_current_widget();
        parentWidget()->setFocus();
        (*on_done)(line_edit->text().toStdString(), query);
        return;
    }

    QString name = standard_item_model->data(index).toString();
    //hide();
    main_widget->pop_current_widget();
    parentWidget()->setFocus();
    if (!is_numeric) {
        (*on_done)(name.toStdString(), query);
    }
    else {
        (*on_done)(line_edit->text().toStdString(), query);
    }
}

CommandSelector::~CommandSelector() {
    fzf_free_slab(slab);
}

QStringList CommandSelector::get_elements_matching_prefix(QString text) {
    QStringList res;

    for (int i = 0; i < string_elements.size(); i++) {
        QString required_prefix = prefixes[string_elements[i]];
        bool show_because_command_was_recent = SHOW_MOST_RECENT_COMMANDS_FIRST ? i < 10 : false;
        if (show_because_command_was_recent || required_prefix.size() == 0 || text.startsWith(required_prefix)) {
            res.push_back(string_elements[i]);
        }
    }
    return res;
}

CommandSelector::CommandSelector(bool is_fuzzy, std::function<void(std::string, std::string)>* on_done,
    MainWidget* parent,
    QStringList elements,
    const std::unordered_map<QString, QString>& required_prefixed,
    std::unordered_map<std::string, std::vector<std::string>> key_map
) : BaseSelectorWidget(new QTableView(), is_fuzzy, nullptr, parent),
    prefixes(required_prefixed),
    key_map(key_map),
    on_done(on_done),
    main_widget(parent)
{
    slab = fzf_make_default_slab();
    string_elements = elements;

    standard_item_model = get_standard_item_model(get_elements_matching_prefix(""));

    QTableView* table_view = dynamic_cast<QTableView*>(get_view());

    table_view->setSelectionMode(QAbstractItemView::SingleSelection);
    table_view->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_view->setModel(standard_item_model);
    table_view->setCurrentIndex(standard_item_model->index(0, 0));


    table_view->horizontalHeader()->setStretchLastSection(true);
    table_view->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table_view->horizontalHeader()->hide();
    table_view->verticalHeader()->hide();

}

bool CommandSelector::on_text_change(const QString& text) {

    std::vector<std::string> matching_element_names;
    std::vector<int> scores;
    std::string search_text_string = text.toStdString();
    std::vector<std::pair<std::string, int>> match_score_pairs;


    QString actual_text = text;

    if (actual_text.startsWith("+=")) {
        actual_text = "setsaveconfig_" + actual_text.right(actual_text.size() - 2);
        search_text_string = actual_text.toStdString();
    }

    if (actual_text.startsWith("!")) {
        actual_text = "toggleconfig_" + actual_text.right(actual_text.size() - 1);
        search_text_string = actual_text.toStdString();
    }

    if (actual_text.startsWith("=")) {
        actual_text = "setconfig_" + actual_text.right(actual_text.size() - 1);
        search_text_string = actual_text.toStdString();
    }

    if (actual_text.startsWith("+")) {
        actual_text = "saveconfig_" + actual_text.right(actual_text.size() - 1);
        search_text_string = actual_text.toStdString();
    }


    if (actual_text.startsWith("-")) {
        actual_text = "deleteconfig_" + actual_text.right(actual_text.size() - 1);
        search_text_string = actual_text.toStdString();
    }

    if (actual_text.endsWith("?")){
        actual_text = actual_text.left(actual_text.size()-1);
        search_text_string = actual_text.toStdString();
    }
    if (actual_text.startsWith("?")){
        actual_text = actual_text.right(actual_text.size()-1);
        search_text_string = actual_text.toStdString();
    }

    std::string pattern_str = actual_text.toStdString();
    fzf_pattern_t* pattern = fzf_parse_pattern(CaseSmart, false, (char*)pattern_str.c_str(), true);

    QStringList elements_matching_prefix = get_elements_matching_prefix(actual_text);

    for (int i = 0; i < elements_matching_prefix.size(); i++) {
        std::string encoded = utf8_encode(elements_matching_prefix.at(i).toStdWString());
        int score = 0;
        if (is_fuzzy) {
            //score = static_cast<int>(rapidfuzz::fuzz::partial_ratio(search_text_string, encoded));
            score = fzf_get_score(encoded.c_str(), pattern, slab);
        }
        else {
            fts::fuzzy_match(search_text_string.c_str(), encoded.c_str(), score);
        }
        match_score_pairs.push_back(std::make_pair(encoded, score));
    }
    std::sort(match_score_pairs.begin(), match_score_pairs.end(), [](std::pair<std::string, int> lhs, std::pair<std::string, int> rhs) {
        return lhs.second > rhs.second;
        });

    for (int i = 0; i < elements_matching_prefix.size(); i++) {
        if (elements_matching_prefix.at(i).startsWith(actual_text)) {
            matching_element_names.push_back(elements_matching_prefix.at(i).toStdString());
        }
    }

    //if (matching_element_names.size() == 0) {
    for (auto [command, score] : match_score_pairs) {
        if (score > 60 && (!QString::fromStdString(command).startsWith(actual_text))) {
            matching_element_names.push_back(command);
        }
    }
    //}

    fzf_free_pattern(pattern);

    QStandardItemModel* new_standard_item_model = get_standard_item_model(matching_element_names);
    dynamic_cast<QTableView*>(get_view())->setModel(new_standard_item_model);
    delete standard_item_model;
    standard_item_model = new_standard_item_model;
    dynamic_cast<QTableView*>(get_view())->setCurrentIndex(standard_item_model->index(0, 0));

    return true;
}

BaseSelectorWidget::BaseSelectorWidget(QAbstractItemView* item_view, bool fuzzy, QStandardItemModel* item_model, MainWidget* parent) : QWidget(parent) {

    bool is_tree = dynamic_cast<QTreeView*>(item_view) != nullptr;
    is_fuzzy = fuzzy;
    proxy_model = new MySortFilterProxyModel(fuzzy, is_tree);
    proxy_model->setParent(this);
    proxy_model->setFilterCaseSensitivity(Qt::CaseSensitivity::CaseInsensitive);

    if (item_model) {
        proxy_model->setSourceModel(item_model);
    }

    resize(300, 800);
    QVBoxLayout* layout = new QVBoxLayout;
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(8);
    setLayout(layout);

    line_edit = new MyLineEdit(parent);
    line_edit->setClearButtonEnabled(true);
    abstract_item_view = item_view;
    abstract_item_view->setParent(this);
    abstract_item_view->setModel(proxy_model);
    abstract_item_view->setEditTriggers(QAbstractItemView::NoEditTriggers);

    if (TOUCH_MODE) {
        QScroller::grabGesture(abstract_item_view->viewport(), QScroller::TouchGesture);
        abstract_item_view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        QObject::connect(abstract_item_view, &QListView::pressed, [&](const QModelIndex& index) {
            pressed_row = index.row();
            pressed_pos = QCursor::pos();
            });

        QObject::connect(abstract_item_view, &QListView::clicked, [&](const QModelIndex& index) {
            QPoint current_pos = QCursor::pos();
            if (index.row() == pressed_row) {
                if ((current_pos - pressed_pos).manhattanLength() < 10) {
                    on_select(index);
                }
            }
            });
    }

    QTreeView* tree_view = dynamic_cast<QTreeView*>(abstract_item_view);

    if (tree_view) {
        tree_view->expandAll();
        tree_view->setHeaderHidden(true);
        tree_view->resizeColumnToContents(0);
        tree_view->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    }
    if (proxy_model) {
        proxy_model->setRecursiveFilteringEnabled(true);
    }

    layout->addWidget(line_edit);
    layout->addWidget(abstract_item_view);

    line_edit->installEventFilter(this);
    line_edit->setFocus();

    if (!TOUCH_MODE) {
        QObject::connect(abstract_item_view, &QAbstractItemView::activated, [&](const QModelIndex& index) {
            on_select(index);
            });
    }

    QObject::connect(line_edit, &QLineEdit::textChanged, [&](const QString& text) {
        on_text_changed(text);
        });

    if (TOUCH_MODE) {
        QScroller::grabGesture(abstract_item_view, QScroller::TouchGesture);
        abstract_item_view->setHorizontalScrollMode(QAbstractItemView::ScrollMode::ScrollPerPixel);
        abstract_item_view->setVerticalScrollMode(QAbstractItemView::ScrollMode::ScrollPerPixel);
    }

    QString font_face = get_ui_font_face_name();
    if (font_face.size() > 0) {
        abstract_item_view->setFont(font_face);
        line_edit->setFont(font_face);
    }
}

void BaseSelectorWidget::on_text_changed(const QString& text) {
    if (!on_text_change(text)) {
        // generic text change handling when we don't explicitly handle text change events
        //proxy_model->setFilterFixedString(text);
        proxy_model->setFilterCustom(text);
        QTreeView* t_view = dynamic_cast<QTreeView*>(get_view());
        if (t_view) {
            t_view->expandAll();
        }
        else {
            get_view()->setCurrentIndex(get_view()->model()->index(0, 0));
        }
    }
}

QAbstractItemView* BaseSelectorWidget::get_view() {
    return abstract_item_view;
}
void BaseSelectorWidget::on_delete(const QModelIndex& source_index, const QModelIndex& selected_index) {}
void BaseSelectorWidget::on_edit(const QModelIndex& source_index, const QModelIndex& selected_index) {}

void BaseSelectorWidget::on_return_no_select(const QString& text) {
    bool is_numeric = false;
    text.toInt(&is_numeric);

    if (is_numeric){
        auto invalid_index = get_view()->model()->index(-1, 0);
        on_select(invalid_index);
    }
    else if (get_view()->model()->hasIndex(0, 0)) {
        on_select(get_view()->model()->index(0, 0));
    }
}

bool BaseSelectorWidget::on_text_change(const QString& text) {
    return false;
}

void BaseSelectorWidget::set_filter_column_index(int index) {
    proxy_model->setFilterKeyColumn(index);
}

std::optional<QModelIndex> BaseSelectorWidget::get_selected_index() {
    QModelIndexList selected_index_list = get_view()->selectionModel()->selectedIndexes();

    if (selected_index_list.size() > 0) {
        QModelIndex selected_index = selected_index_list.at(0);
        return selected_index;
    }
    return {};
}

std::wstring BaseSelectorWidget::get_selected_text() {
    return L"";
}

bool BaseSelectorWidget::eventFilter(QObject* obj, QEvent* event) {
    if (obj == line_edit) {
        if (event->type() == QEvent::KeyRelease) {
            QKeyEvent* key_event = static_cast<QKeyEvent*>(event);
            if (should_trigger_delete(key_event)) {
                handle_delete();
            }
            else if (key_event->key() == Qt::Key_Insert) {
                handle_edit();
            }
        }
        if (event->type() == QEvent::InputMethod) {
            if (TOUCH_MODE) {
                QInputMethodEvent* input_event = static_cast<QInputMethodEvent*>(event);
                QString text = input_event->preeditString();
                if (input_event->commitString().size() > 0) {
                    text = input_event->commitString();
                }
                if (text.size() > 0) {
                    on_text_changed(text);
                }
            }
        }
        if ((event->type() == QEvent::KeyPress)) {
            QKeyEvent* key_event = static_cast<QKeyEvent*>(event);
            bool is_control_pressed = key_event->modifiers().testFlag(Qt::ControlModifier) || key_event->modifiers().testFlag(Qt::MetaModifier);
            bool is_alt_pressed = key_event->modifiers().testFlag(Qt::AltModifier);

            if (TOUCH_MODE) {
                if (key_event->key() == Qt::Key_Back) {
                    return false;
                }
            }
            if (key_event->key() == Qt::Key_Down ||
                key_event->key() == Qt::Key_Up ||
                key_event->key() == Qt::Key_Left ||
                key_event->key() == Qt::Key_Right
                ) {
                if (!line_edit->hasSelectedText()){
                    bool is_tree = get_view_stylesheet_type_name() == "QTreeView";
                    if (is_tree || (key_event->key() == Qt::Key_Down) || (key_event->key() == Qt::Key_Up)){
                        QKeyEvent* newEvent = key_event->clone();
                        QCoreApplication::postEvent(get_view(), newEvent);
                        //QCoreApplication::postEvent(tree_view, key_event);
                        return true;
                    }
                }
            }
            if (key_event->key() == Qt::Key_Tab) {
                QKeyEvent* new_key_event = new QKeyEvent(key_event->type(), Qt::Key_Down, key_event->modifiers());
                QCoreApplication::postEvent(get_view(), new_key_event);
                return true;
            }
            if ((key_event->key() == Qt::Key_PageDown)) {
                QKeyEvent* new_key_event = new QKeyEvent(key_event->type(), Qt::Key_PageDown, key_event->modifiers());
                QCoreApplication::postEvent(get_view(), new_key_event);
                return true;
            }
            if ((key_event->key() == Qt::Key_PageUp)) {
                QKeyEvent* new_key_event = new QKeyEvent(key_event->type(), Qt::Key_PageUp, key_event->modifiers());
                QCoreApplication::postEvent(get_view(), new_key_event);
                return true;
            }
            if (key_event->key() == Qt::Key_Backtab) {
                QKeyEvent* new_key_event = new QKeyEvent(key_event->type(), Qt::Key_Up, key_event->modifiers());
                QCoreApplication::postEvent(get_view(), new_key_event);
                return true;
            }
            if (((key_event->key() == Qt::Key_C) && is_control_pressed)) {
                if (!line_edit->hasSelectedText()){
                    std::wstring text = get_selected_text();
                    if (text.size() > 0) {
                        copy_to_clipboard(text);
                    }
                    return true;
                }
            }
            if (key_event->key() == Qt::Key_Return || key_event->key() == Qt::Key_Enter) {
                std::optional<QModelIndex> selected_index = get_selected_index();
                if (selected_index) {
                    on_select(selected_index.value());
                }
                else {
                    on_return_no_select(line_edit->text());
                }
                return true;
            }

        }
    }
    return false;
}

void BaseSelectorWidget::simulate_end() {
    get_view()->scrollToBottom();
    int last_index = get_view()->model()->rowCount() - 1;
    get_view()->setCurrentIndex(get_view()->model()->index(last_index, 0));
}

void BaseSelectorWidget::simulate_home() {
    get_view()->scrollToTop();
    get_view()->setCurrentIndex(get_view()->model()->index(0, 0));

}
void BaseSelectorWidget::simulate_page_down() {
    QKeyEvent* new_key_event = new QKeyEvent(QEvent::Type::KeyPress, Qt::Key_PageDown, Qt::KeyboardModifier::NoModifier);
    QCoreApplication::postEvent(get_view(), new_key_event);
}
bool is_tree_view_index_last(const QModelIndex& index, QTreeView* view, bool include_chilren){
    bool index_has_children = view->model()->rowCount(index) > 0;
    if (include_chilren && index_has_children) return false;
    if (index.parent().isValid()){
        int parent_row_count = view->model()->rowCount(index.parent());
        if (index.row() == (parent_row_count - 1)){
            return is_tree_view_index_last(index.parent(), view, false);
        }
        else{
            return false;
        }
    }
    else{
        return index.row() == view->model()->rowCount() - 1;
    }
}

bool is_tree_view_index_first(const QModelIndex& index, QTreeView* view){

    if (index.parent().isValid()){
        return false;
    }
    return index.row() == 0;
}

void BaseSelectorWidget::simulate_page_up() {
    QKeyEvent* new_key_event = new QKeyEvent(QEvent::Type::KeyPress, Qt::Key_PageUp, Qt::KeyboardModifier::NoModifier);
    QCoreApplication::postEvent(get_view(), new_key_event);
}


void BaseSelectorWidget::simulate_move_down() {
    bool is_last = false;
    if (dynamic_cast<QTreeView*>(get_view())){
        QTreeView* tree_view = dynamic_cast<QTreeView*>(get_view());
        const QModelIndex& tree_index = tree_view->currentIndex();
        is_last = is_tree_view_index_last(tree_index, tree_view, true);
    }
    else{
        is_last = get_view()->currentIndex().row() == get_view()->model()->rowCount() - 1;
    }

    if (is_last){
        get_view()->setCurrentIndex(get_view()->model()->index(0, 0));
    }
    else{
        QKeyEvent* move_down_event = new QKeyEvent(QEvent::Type::KeyPress, Qt::Key_Down, Qt::KeyboardModifier::NoModifier);
        QCoreApplication::postEvent(get_view(), move_down_event);
    }
}

QModelIndex get_last_tree_index(QAbstractItemModel* model, QModelIndex parent_index){
    int row_count = model->rowCount(parent_index);
    if (row_count == 0){
        return parent_index;
    }
    else{
        QModelIndex last_child = model->index(row_count - 1, 0, parent_index);
        return get_last_tree_index(model, last_child);
    }
}

void BaseSelectorWidget::simulate_move_up() {
    bool is_first = false;
    if (dynamic_cast<QTreeView*>(get_view())){
        QTreeView* tree_view = dynamic_cast<QTreeView*>(get_view());
        const QModelIndex& tree_index = tree_view->currentIndex();
        is_first = is_tree_view_index_first(tree_index, tree_view);
    }
    else{
        is_first = get_view()->currentIndex().row() == 0;
    }

    if (is_first) {
        get_view()->setCurrentIndex(get_last_tree_index(get_view()->model(), QModelIndex()));
    }
    else{
        QKeyEvent* move_up_event = new QKeyEvent(QEvent::Type::KeyPress, Qt::Key_Up, Qt::KeyboardModifier::NoModifier);
        QCoreApplication::postEvent(get_view(), move_up_event);
    }}

void BaseSelectorWidget::simulate_move_left() {
    QKeyEvent* move_left_event = new QKeyEvent(QEvent::Type::KeyPress, Qt::Key_Left, Qt::KeyboardModifier::NoModifier);
    QCoreApplication::postEvent(get_view(), move_left_event);
}

void BaseSelectorWidget::simulate_move_right() {
    QKeyEvent* move_right_event = new QKeyEvent(QEvent::Type::KeyPress, Qt::Key_Right, Qt::KeyboardModifier::NoModifier);
    QCoreApplication::postEvent(get_view(), move_right_event);
}

QString BaseSelectorWidget::get_selected_item() {
    if (get_selected_index()) {
        return get_view()->model()->data(get_selected_index().value()).toString();
    }
    return "";
}

void BaseSelectorWidget::simulate_select() {
    std::optional<QModelIndex> selected_index = get_selected_index();
    if (selected_index) {
        on_select(selected_index.value());
    }
    else {
        on_return_no_select(line_edit->text());
    }
}

void BaseSelectorWidget::handle_delete() {
    QModelIndexList selected_index_list = get_view()->selectionModel()->selectedIndexes();
    if (selected_index_list.size() > 0) {
        QModelIndex selected_index = selected_index_list.at(0);
        if (proxy_model->hasIndex(selected_index.row(), selected_index.column())) {
            QModelIndex source_index = proxy_model->mapToSource(selected_index);
            on_delete(source_index, selected_index);
        }
    }
}

void BaseSelectorWidget::handle_edit() {
    QModelIndexList selected_index_list = get_view()->selectionModel()->selectedIndexes();
    if (selected_index_list.size() > 0) {
        QModelIndex selected_index = selected_index_list.at(0);
        if (proxy_model->hasIndex(selected_index.row(), selected_index.column())) {
            QModelIndex source_index = proxy_model->mapToSource(selected_index);
            on_edit(source_index, selected_index);
        }
    }
}



void BaseSelectorWidget::on_config_file_changed() {
    QString font_size_stylesheet = "";
    int px = (FONT_SIZE > 0) ? FONT_SIZE : 14;
    if (FONT_SIZE > 0) {
        font_size_stylesheet = QString("font-size: %1px;").arg(FONT_SIZE);
    }

    QColor bg_col(static_cast<int>(std::clamp(UI_BACKGROUND_COLOR[0], 0.0f, 1.0f) * 255),
                  static_cast<int>(std::clamp(UI_BACKGROUND_COLOR[1], 0.0f, 1.0f) * 255),
                  static_cast<int>(std::clamp(UI_BACKGROUND_COLOR[2], 0.0f, 1.0f) * 255));
    const bool dark_bg = bg_col.lightness() < 128;
    QString border_col = dark_bg ? "rgba(255, 255, 255, 0.16)" : "rgba(0, 0, 0, 0.16)";
    QString input_bg = dark_bg ? "rgba(255, 255, 255, 0.06)" : "rgba(0, 0, 0, 0.04)";
    QString hover_bg = dark_bg ? "rgba(255, 255, 255, 0.08)" : "rgba(0, 0, 0, 0.06)";

    setStyleSheet(get_ui_stylesheet(true) + font_size_stylesheet);
    if (line_edit) {
        line_edit->setStyleSheet(QString(
            "QLineEdit { background-color: %1; border: 1px solid %2; border-radius: 6px; padding: 6px 10px; font-size: %3px; }"
            "QLineEdit:focus { border-color: #7dc4ff; }"
        ).arg(input_bg, border_col, QString::number(px)));
    }
    const QString view_type = get_view_stylesheet_type_name();
    get_view()->setStyleSheet(QString(
        "%1 { border: 1px solid %2; border-radius: 6px; padding: 4px; outline: 0; font-size: %3px; }"
        "%1::item { padding: 5px 8px; border-radius: 4px; }"
        "%1::item:hover { background-color: %4; }"
        "%1::item::selected { %5 border-radius: 4px; }"
        "QScrollBar:vertical { width: 8px; background: transparent; }"
        "QScrollBar::handle:vertical { background: %2; border-radius: 4px; min-height: 24px; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; }"
    ).arg(view_type, border_col, QString::number(px), hover_bg, get_selected_stylesheet(true)));
}

void BaseSelectorWidget::resizeEvent(QResizeEvent* resize_event) {
    QWidget::resizeEvent(resize_event);
    int parent_width = parentWidget()->width();
    int parent_height = parentWidget()->height();
    setFixedSize(parent_width * MENU_SCREEN_WDITH_RATIO, parent_height);
    move(parent_width * (1 - MENU_SCREEN_WDITH_RATIO) / 2, 0);
    on_config_file_changed();
}


MyLineEdit::MyLineEdit(MainWidget* parent) : QLineEdit(parent) {
    main_widget = parent;
}

int MyLineEdit::get_next_word_position() {
    int current_position = cursorPosition();

    int whitespace_position = text().indexOf(QRegularExpression("\\s"), current_position);
    if (whitespace_position == -1) {
        return text().size();
    }
    int next_word_position = text().indexOf(QRegularExpression("\\S"), whitespace_position);

    if (next_word_position == -1) {
        return text().size();
    }
    return next_word_position;
}

int MyLineEdit::get_prev_word_position() {
    int current_position = qMax(cursorPosition() -1, 0);

    int whitespace_position = text().lastIndexOf(QRegularExpression("\\s"), current_position);
    if (whitespace_position == -1) {
        return 0;
    }
    int prev_word_position = text().lastIndexOf(QRegularExpression("\\S"), whitespace_position);

    if (prev_word_position == -1) {
        return 0;
    }

    return qMin(prev_word_position + 1, text().size());
}

void MyLineEdit::keyPressEvent(QKeyEvent* event) {

    bool is_alt_pressed = event->modifiers() & Qt::AltModifier;
    bool is_control_pressed = is_platform_control_pressed(event);
    bool is_shift_pressed = event->modifiers() & Qt::ShiftModifier;
    bool is_meta_pressed = is_platform_meta_pressed(event);
    bool is_invisible = event->text().size() == 0;
    if (is_invisible || is_alt_pressed || is_control_pressed) {
        std::unique_ptr<Command> command = main_widget->input_handler->get_menu_command(main_widget, event, is_shift_pressed, is_control_pressed, is_meta_pressed, is_alt_pressed);

        if (command && command->is_menu_command()) {
            // this command will be handled later by our command manager so we ignore it here.
            event->ignore();
            return;
        }
    }

    return QLineEdit::keyPressEvent(event);

}

AnnotationDrawerFilterModel::AnnotationDrawerFilterModel(bool fuzzy, QObject* parent)
    : MySortFilterProxyModel(fuzzy, false) {
    setParent(parent);
    setFilterCaseSensitivity(Qt::CaseInsensitive);
}

void AnnotationDrawerFilterModel::set_category_filter(CategoryMode mode, char highlight_type) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    beginFilterChange();
    category_mode = mode;
    filter_highlight_type = highlight_type;
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    category_mode = mode;
    filter_highlight_type = highlight_type;
    invalidateFilter();
#endif
}

bool AnnotationDrawerFilterModel::filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const {
    if (sourceModel() != nullptr && category_mode != CategoryAll) {
        QModelIndex idx = sourceModel()->index(sourceRow, 0, sourceParent);
        bool is_hl = idx.data(AnnotationDrawerWidget::RoleIsHighlight).toBool();
        char type_char = static_cast<char>(idx.data(AnnotationDrawerWidget::RoleTypeChar).toInt());
        if (category_mode == CategoryHighlightsOnly && !is_hl) return false;
        if (category_mode == CategoryBookmarksOnly && is_hl) return false;
        if (category_mode == CategoryHighlightType && (!is_hl || type_char != filter_highlight_type)) return false;
    }
    return MySortFilterProxyModel::filterAcceptsRow(sourceRow, sourceParent);
}

AnnotationDrawerWidget::AnnotationDrawerWidget(bool fuzzy, QWidget* parent)
    : QWidget(parent) {
    setMinimumWidth(240);

    QVBoxLayout* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(6);

    QHBoxLayout* header = new QHBoxLayout();
    header->setContentsMargins(0, 0, 0, 0);
    title_label = new QLabel("Annotations & Bookmarks", this);
    close_btn = new QPushButton("×", this);
    close_btn->setFixedSize(24, 24);
    close_btn->setToolTip("Close annotation drawer");
    header->addWidget(title_label, 1);
    header->addWidget(close_btn);
    root->addLayout(header);

    QHBoxLayout* filter_row = new QHBoxLayout();
    filter_row->setContentsMargins(0, 0, 0, 0);
    search_edit = new QLineEdit(this);
    search_edit->setPlaceholderText("Filter text or note...");
    search_edit->setClearButtonEnabled(true);
    search_edit->installEventFilter(this);

    category_combo = new QComboBox(this);
    category_combo->addItem("All", QVariant(AnnotationDrawerFilterModel::CategoryAll));
    category_combo->addItem("Highlights", QVariant(AnnotationDrawerFilterModel::CategoryHighlightsOnly));
    category_combo->addItem("Bookmarks", QVariant(AnnotationDrawerFilterModel::CategoryBookmarksOnly));
    filter_row->addWidget(search_edit, 1);
    filter_row->addWidget(category_combo);
    root->addLayout(filter_row);

    source_model = new QStandardItemModel(this);
    proxy_model = new AnnotationDrawerFilterModel(fuzzy, this);
    proxy_model->setSourceModel(source_model);

    list_view = new QListView(this);
    list_view->setModel(proxy_model);
    list_view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    list_view->setSelectionMode(QAbstractItemView::SingleSelection);
    list_view->setWordWrap(true);
    list_view->installEventFilter(this);
    root->addWidget(list_view, 1);

    QHBoxLayout* edit_row = new QHBoxLayout();
    edit_row->setContentsMargins(0, 0, 0, 0);
    note_edit = new QLineEdit(this);
    note_edit->setPlaceholderText("Edit note / bookmark text...");
    note_edit->installEventFilter(this);
    save_note_btn = new QPushButton("Save", this);
    delete_btn = new QPushButton("Delete", this);
    edit_row->addWidget(note_edit, 1);
    edit_row->addWidget(save_note_btn);
    edit_row->addWidget(delete_btn);
    root->addLayout(edit_row);

    connect(close_btn, &QPushButton::clicked, this, &AnnotationDrawerWidget::closeRequested);
    connect(search_edit, &QLineEdit::textChanged, proxy_model, &MySortFilterProxyModel::setFilterCustom);
    connect(category_combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int index) {
        if (index < 0) return;
        int mode_val = category_combo->itemData(index, Qt::UserRole).toInt();
        int type_val = category_combo->itemData(index, Qt::UserRole + 1).toInt();
        proxy_model->set_category_filter(static_cast<AnnotationDrawerFilterModel::CategoryMode>(mode_val),
                                         static_cast<char>(type_val));
    });
    connect(list_view, &QListView::clicked, this, [this](const QModelIndex& proxy_idx) {
        QModelIndex src_idx = proxy_model->mapToSource(proxy_idx);
        if (!src_idx.isValid()) return;
        update_editor_from_selection();
        float offset_y = src_idx.data(RoleOffsetY).toFloat();
        emit jumpRequested(offset_y);
    });
    connect(list_view, &QListView::activated, this, [this](const QModelIndex& proxy_idx) {
        QModelIndex src_idx = proxy_model->mapToSource(proxy_idx);
        if (!src_idx.isValid()) return;
        float offset_y = src_idx.data(RoleOffsetY).toFloat();
        emit jumpRequested(offset_y);
    });
    connect(list_view->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this](const QItemSelection&, const QItemSelection&) {
        update_editor_from_selection();
    });

    auto trigger_save = [this]() {
        auto src_idx = current_selected_source_index();
        if (!src_idx.has_value()) return;
        bool is_hl = src_idx->data(RoleIsHighlight).toBool();
        QString uuid = src_idx->data(RoleUuid).toString();
        emit saveNoteRequested(is_hl, uuid, note_edit->text());
    };
    connect(save_note_btn, &QPushButton::clicked, this, trigger_save);
    connect(note_edit, &QLineEdit::returnPressed, this, trigger_save);

    connect(delete_btn, &QPushButton::clicked, this, [this]() {
        auto src_idx = current_selected_source_index();
        if (!src_idx.has_value()) return;
        bool is_hl = src_idx->data(RoleIsHighlight).toBool();
        QString uuid = src_idx->data(RoleUuid).toString();
        emit deleteRequested(is_hl, uuid);
    });

    apply_theme_stylesheet();
    update_editor_from_selection();
}

void AnnotationDrawerWidget::apply_theme_stylesheet() {
    QString base_style = get_status_stylesheet();
    setStyleSheet(base_style);
    if (title_label) title_label->setStyleSheet(base_style);
    if (search_edit) search_edit->setStyleSheet(base_style);
    if (category_combo) category_combo->setStyleSheet(base_style);
    if (list_view) list_view->setStyleSheet(base_style);
    if (note_edit) note_edit->setStyleSheet(base_style);
    if (save_note_btn) save_note_btn->setStyleSheet(base_style);
    if (delete_btn) delete_btn->setStyleSheet(base_style);
    if (close_btn) close_btn->setStyleSheet(base_style);
}

void AnnotationDrawerWidget::set_entries(const std::vector<DrawerAnnotationEntry>& entries, const std::wstring& doc_path, size_t signature) {
    QString prev_uuid;
    if (auto cur = current_selected_source_index()) {
        prev_uuid = cur->data(RoleUuid).toString();
    }

    int prev_cat_mode = category_combo->currentData(Qt::UserRole).toInt();
    int prev_cat_type = category_combo->currentData(Qt::UserRole + 1).toInt();

    loaded_doc_path = doc_path;
    loaded_signature = signature;
    source_model->clear();

    std::vector<char> seen_types;
    int row_to_reselect = -1;
    for (size_t i = 0; i < entries.size(); ++i) {
        const auto& e = entries[i];
        QString tag = e.is_highlight ? QString("[%1]").arg(QChar(e.type_char)) : QString("[BM]");
        QString display_text = QString("p.%1 %2 %3").arg(e.page + 1).arg(tag, e.snippet);
        if (e.is_highlight && !e.note.isEmpty()) {
            display_text += QString("\n  Note: %1").arg(e.note);
        }

        QStandardItem* item = new QStandardItem(display_text);
        item->setData(e.is_highlight, RoleIsHighlight);
        item->setData(QString::fromStdString(e.uuid), RoleUuid);
        item->setData(e.offset_y, RoleOffsetY);
        item->setData(e.page, RolePage);
        item->setData(static_cast<int>(e.type_char), RoleTypeChar);
        item->setData(e.is_highlight ? e.note : e.snippet, RoleNote);
        item->setData(e.snippet, RoleSnippet);
        source_model->appendRow(item);

        if (prev_uuid.size() > 0 && item->data(RoleUuid).toString() == prev_uuid) {
            row_to_reselect = static_cast<int>(i);
        }
        if (e.is_highlight && e.type_char != 0 &&
            std::find(seen_types.begin(), seen_types.end(), e.type_char) == seen_types.end()) {
            seen_types.push_back(e.type_char);
        }
    }

    std::sort(seen_types.begin(), seen_types.end());
    category_combo->blockSignals(true);
    category_combo->clear();
    category_combo->addItem("All", QVariant(AnnotationDrawerFilterModel::CategoryAll));
    category_combo->addItem("Highlights", QVariant(AnnotationDrawerFilterModel::CategoryHighlightsOnly));
    category_combo->addItem("Bookmarks", QVariant(AnnotationDrawerFilterModel::CategoryBookmarksOnly));
    int restore_idx = 0;
    for (char tc : seen_types) {
        category_combo->addItem(QString("Type '%1'").arg(QChar(tc)), QVariant(AnnotationDrawerFilterModel::CategoryHighlightType));
        int added_idx = category_combo->count() - 1;
        category_combo->setItemData(added_idx, QVariant(static_cast<int>(tc)), Qt::UserRole + 1);
    }
    for (int idx = 0; idx < category_combo->count(); ++idx) {
        if (category_combo->itemData(idx, Qt::UserRole).toInt() == prev_cat_mode &&
            category_combo->itemData(idx, Qt::UserRole + 1).toInt() == prev_cat_type) {
            restore_idx = idx;
            break;
        }
    }
    category_combo->setCurrentIndex(restore_idx);
    category_combo->blockSignals(false);
    proxy_model->set_category_filter(
        static_cast<AnnotationDrawerFilterModel::CategoryMode>(category_combo->itemData(restore_idx, Qt::UserRole).toInt()),
        static_cast<char>(category_combo->itemData(restore_idx, Qt::UserRole + 1).toInt()));

    if (row_to_reselect >= 0) {
        QModelIndex src_idx = source_model->index(row_to_reselect, 0);
        QModelIndex proxy_idx = proxy_model->mapFromSource(src_idx);
        if (proxy_idx.isValid()) {
            list_view->setCurrentIndex(proxy_idx);
        }
    }
    update_editor_from_selection();
}

std::optional<QModelIndex> AnnotationDrawerWidget::current_selected_source_index() const {
    QModelIndex proxy_idx = list_view->currentIndex();
    if (!proxy_idx.isValid()) return {};
    QModelIndex src_idx = proxy_model->mapToSource(proxy_idx);
    if (!src_idx.isValid()) return {};
    return src_idx;
}

void AnnotationDrawerWidget::update_editor_from_selection() {
    auto src_idx = current_selected_source_index();
    bool has_sel = src_idx.has_value();
    note_edit->setEnabled(has_sel);
    save_note_btn->setEnabled(has_sel);
    delete_btn->setEnabled(has_sel);
    if (has_sel) {
        note_edit->setText(src_idx->data(RoleNote).toString());
    }
    else {
        note_edit->clear();
    }
}

bool AnnotationDrawerWidget::eventFilter(QObject* obj, QEvent* event) {
    (void)obj;
    if (event->type() == QEvent::KeyPress) {
        QKeyEvent* ke = static_cast<QKeyEvent*>(event);
        if (ke->key() == Qt::Key_Escape) {
            emit closeRequested();
            return true;
        }
    }
    return QWidget::eventFilter(obj, event);
}

extern float STATUS_BAR_COLOR[3];
extern float STATUS_BAR_TEXT_COLOR[3];
extern int STATUS_BAR_FONT_SIZE;
extern std::wstring UI_FONT_FACE_NAME;

WhichKeyWidget::WhichKeyWidget(QWidget* parent)
    : QWidget(parent) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_StyledBackground, true);
    setFocusPolicy(Qt::NoFocus);

    QVBoxLayout* root = new QVBoxLayout(this);
    root->setContentsMargins(16, 12, 16, 12);
    root->setSpacing(10);

    header_bar = new QWidget(this);
    QHBoxLayout* header_layout = new QHBoxLayout(header_bar);
    header_layout->setContentsMargins(2, 0, 2, 8);
    header_layout->setSpacing(12);

    header_left = new QLabel(header_bar);
    header_right = new QLabel(header_bar);
    header_right->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    header_layout->addWidget(header_left, 1);
    header_layout->addWidget(header_right);
    root->addWidget(header_bar);

    grid_container = new QWidget(this);
    grid_layout = new QGridLayout(grid_container);
    grid_layout->setContentsMargins(2, 2, 2, 2);
    grid_layout->setHorizontalSpacing(22);
    grid_layout->setVerticalSpacing(6);
    root->addWidget(grid_container);

    overflow_label = new QLabel(this);
    overflow_label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    overflow_label->hide();
    root->addWidget(overflow_label);

    apply_theme_stylesheet();
}

static QColor derive_which_key_bg() {
    QColor base(static_cast<int>(std::clamp(STATUS_BAR_COLOR[0], 0.0f, 1.0f) * 255),
                static_cast<int>(std::clamp(STATUS_BAR_COLOR[1], 0.0f, 1.0f) * 255),
                static_cast<int>(std::clamp(STATUS_BAR_COLOR[2], 0.0f, 1.0f) * 255));
    // Lift pitch-black default status bar to a rich charcoal card so borders and badges read crisply.
    if (base.red() < 16 && base.green() < 16 && base.blue() < 16) {
        return QColor(24, 26, 34, 248);
    }
    base.setAlpha(248);
    return base;
}

void WhichKeyWidget::paintEvent(QPaintEvent* event) {
    (void)event;
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    QColor bg_col = derive_which_key_bg();
    const bool dark_bg = bg_col.lightness() < 128;
    QColor border_col = dark_bg ? QColor(125, 196, 255, 95) : QColor(29, 95, 167, 95);
    painter.setBrush(bg_col);
    painter.setPen(QPen(border_col, 1));
    painter.drawRoundedRect(rect().adjusted(0, 0, -1, -1), 10, 10);
}

void WhichKeyWidget::apply_theme_stylesheet() {
    if (header_left) header_left->setProperty("wkRole", "headerLeft");
    if (header_right) header_right->setProperty("wkRole", "headerRight");
    if (overflow_label) overflow_label->setProperty("wkRole", "muted");

    QColor bg_col = derive_which_key_bg();
    QString bg = QString("rgba(%1, %2, %3, %4)").arg(bg_col.red()).arg(bg_col.green()).arg(bg_col.blue()).arg(bg_col.alpha());
    QString fg = get_color_qml_string(STATUS_BAR_TEXT_COLOR[0], STATUS_BAR_TEXT_COLOR[1], STATUS_BAR_TEXT_COLOR[2]);
    int pt_px = (STATUS_BAR_FONT_SIZE > 0) ? std::clamp(STATUS_BAR_FONT_SIZE, 13, 20) : 14;

    const bool dark_bg = bg_col.lightness() < 128;
    QString divider_col = dark_bg ? "rgba(255, 255, 255, 0.14)" : "rgba(0, 0, 0, 0.14)";
    QString badge_border = dark_bg ? "rgba(125, 196, 255, 0.42)" : "rgba(29, 95, 167, 0.38)";
    QString badge_bg = dark_bg ? "rgba(125, 196, 255, 0.16)" : "rgba(29, 95, 167, 0.12)";
    QString row_bg = dark_bg ? "rgba(255, 255, 255, 0.04)" : "rgba(0, 0, 0, 0.03)";
    QString accent_col = dark_bg ? "#89caff" : "#15539e";
    QString group_col = dark_bg ? "#f5c273" : "#9c5200";
    QString muted_col = dark_bg ? "rgba(255, 255, 255, 0.58)" : "rgba(0, 0, 0, 0.58)";

    QString font_family = QString::fromStdWString(UI_FONT_FACE_NAME);
    QFont base_font(font_family.isEmpty() ? QString("sans-serif") : font_family);
    base_font.setPixelSize(pt_px);
    setFont(base_font);

    setObjectName("WhichKeyRoot");
    setStyleSheet(QString(
        "#WhichKeyRoot { background-color: %1; color: %2; border: 1px solid %3; border-radius: 10px; font-size: %4px; }"
        "QWidget { background: transparent; }"
        "QWidget[wkCell='true'] { background-color: %9; border-radius: 6px; }"
        "QLabel { color: %2; background: transparent; font-size: %4px; }"
        "QLabel[wkRole='headerLeft'] { color: %5; font-weight: bold; font-size: %10px; }"
        "QLabel[wkRole='headerRight'] { color: %6; font-size: %11px; }"
        "QLabel[wkRole='keyBadge'] { background-color: %7; color: %5; border: 1px solid %3; border-radius: 5px; padding: 2px 8px; font-weight: bold; font-family: monospace; }"
        "QLabel[wkRole='arrow'] { color: %6; font-weight: bold; }"
        "QLabel[wkRole='groupDesc'] { color: %8; font-weight: bold; }"
        "QLabel[wkRole='cmdMuted'] { color: %6; font-family: monospace; font-size: %11px; }"
        "QLabel[wkRole='muted'] { color: %6; font-size: %11px; }"
    ).arg(bg, fg, badge_border, QString::number(pt_px), accent_col, muted_col, badge_bg, group_col, row_bg, QString::number(pt_px + 1), QString::number(std::max(11, pt_px - 2))));

    if (header_bar) {
        header_bar->setStyleSheet(QString("background: transparent; border-bottom: 1px solid %1;").arg(divider_col));
    }
    if (header_left) {
        header_left->setStyleSheet(QString("color: %1; background: transparent; font-weight: bold; font-size: %2px;").arg(accent_col, QString::number(pt_px + 1)));
    }
    if (header_right) {
        header_right->setStyleSheet(QString("color: %1; background: transparent; font-size: %2px;").arg(muted_col, QString::number(std::max(11, pt_px - 2))));
    }
    if (overflow_label) {
        overflow_label->setStyleSheet(QString("color: %1; background: transparent; font-size: %2px;").arg(muted_col, QString::number(std::max(11, pt_px - 2))));
    }
}

void WhichKeyWidget::clear_grid() {
    if (!grid_layout) return;
    while (QLayoutItem* item = grid_layout->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            delete w;
        }
        delete item;
    }
}

void WhichKeyWidget::set_entries(const QString& prefix_label,
                                 const QString& right_hint,
                                 const std::vector<WhichKeyEntry>& entries,
                                 int available_width,
                                 int available_height) {
    last_prefix = prefix_label;
    last_right_hint = right_hint;
    last_entries = entries;
    last_width = available_width;
    last_height = available_height;

    header_left->setText(prefix_label);
    header_right->setText(right_hint);

    clear_grid();

    if (entries.empty()) {
        overflow_label->hide();
        adjustSize();
        return;
    }

    const int safe_w = std::max(320, available_width);
    const int safe_h = std::max(160, available_height);
    int cols = std::clamp(safe_w / 340, 1, 3);
    cols = std::min<int>(cols, static_cast<int>(entries.size()));
    cols = std::max(1, cols);

    const int row_height_est = 34;
    const int max_rows = std::max(1, (safe_h - 68) / row_height_est);
    const int max_visible = std::min<int>(static_cast<int>(entries.size()), cols * max_rows);
    const int rows = std::max(1, (max_visible + cols - 1) / cols);

    const int col_text_budget = std::max(140, (safe_w - 64 - cols * 96) / cols);

    for (int idx = 0; idx < max_visible; ++idx) {
        const WhichKeyEntry& e = entries[static_cast<size_t>(idx)];
        int col = idx / rows;
        int row = idx % rows;

        QWidget* cell = new QWidget(grid_container);
        cell->setAttribute(Qt::WA_StyledBackground, true);
        cell->setProperty("wkCell", true);
        QHBoxLayout* cell_layout = new QHBoxLayout(cell);
        cell_layout->setContentsMargins(8, 5, 10, 5);
        cell_layout->setSpacing(8);

        QLabel* key_lbl = new QLabel(QString::fromStdString(e.key), cell);
        key_lbl->setAttribute(Qt::WA_StyledBackground, true);
        key_lbl->setProperty("wkRole", "keyBadge");
        key_lbl->setAlignment(Qt::AlignCenter);
        key_lbl->setMinimumWidth(32);
        key_lbl->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

        QLabel* arrow_lbl = new QLabel(QString::fromUtf8("\u2192"), cell);
        arrow_lbl->setProperty("wkRole", "arrow");
        arrow_lbl->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

        QString desc_qstr = QString::fromStdString(e.description);
        QFontMetrics fm(font());
        QString elided = fm.elidedText(desc_qstr, Qt::ElideRight, col_text_budget);
        QLabel* desc_lbl = new QLabel(elided, cell);
        desc_lbl->setProperty("wkRole", e.is_group ? "groupDesc" : "desc");
        desc_lbl->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

        cell_layout->addWidget(key_lbl);
        cell_layout->addWidget(arrow_lbl);
        cell_layout->addWidget(desc_lbl, 1);

        if (!e.is_group && !e.command_name.empty()) {
            QString cmd_qstr = QString::fromStdString(e.command_name);
            if (desc_qstr.compare(cmd_qstr, Qt::CaseInsensitive) != 0 && col_text_budget > 220) {
                QLabel* cmd_lbl = new QLabel(cmd_qstr, cell);
                cmd_lbl->setProperty("wkRole", "cmdMuted");
                cmd_lbl->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
                cell_layout->addWidget(cmd_lbl);
            }
        }
        grid_layout->addWidget(cell, row, col);
    }

    for (int c = 0; c < cols; ++c) {
        grid_layout->setColumnStretch(c, 1);
    }

    if (max_visible < static_cast<int>(entries.size())) {
        int remaining = static_cast<int>(entries.size()) - max_visible;
        overflow_label->setText(QString("... +%1 more bindings").arg(remaining));
        overflow_label->show();
    }
    else {
        overflow_label->hide();
    }

    setFixedWidth(safe_w);
    adjustSize();
    if (height() > safe_h) {
        setMaximumHeight(safe_h);
    }
    else {
        setMaximumHeight(QWIDGETSIZE_MAX);
    }
}

StatusBarWidget::StatusBarWidget(QWidget* parent)
    : QWidget(parent) {
    setAttribute(Qt::WA_StyledBackground, false);
    setMouseTracking(true);
    apply_theme_stylesheet();
}

StatusBarAction StatusBarWidget::hit_test(QPoint pos) const {
    for (auto it = hit_regions.rbegin(); it != hit_regions.rend(); ++it) {
        if (it->rect.contains(pos)) {
            return it->action;
        }
    }
    return StatusBarAction::None;
}

void StatusBarWidget::mousePressEvent(QMouseEvent* event) {
    if (!custom_mode && event) {
        StatusBarAction act = hit_test(event->pos());
        if (act != StatusBarAction::None) {
            emit segment_clicked(act, event->button());
            event->accept();
            return;
        }
    }
    QWidget::mousePressEvent(event);
}

void StatusBarWidget::mouseMoveEvent(QMouseEvent* event) {
    if (!custom_mode && event && hit_test(event->pos()) != StatusBarAction::None) {
        setCursor(Qt::PointingHandCursor);
    }
    else {
        setCursor(Qt::ArrowCursor);
    }
    QWidget::mouseMoveEvent(event);
}

void StatusBarWidget::leaveEvent(QEvent* event) {
    setCursor(Qt::ArrowCursor);
    QWidget::leaveEvent(event);
}

void StatusBarWidget::apply_theme_stylesheet() {
    int px = (STATUS_BAR_FONT_SIZE > 0) ? std::clamp(STATUS_BAR_FONT_SIZE, 10, 24) : 13;
    QString font_family = QString::fromStdWString(UI_FONT_FACE_NAME);
    bar_font = QFont(font_family.isEmpty() ? QString("monospace") : font_family);
    bar_font.setPixelSize(px);
    setFont(bar_font);
    update();
}

void StatusBarWidget::set_custom_strings(const QString& left_text, const QString& right_text) {
    if (custom_mode && left_text == last_custom_left && right_text == last_custom_right) {
        return;
    }
    custom_mode = true;
    last_custom_left = left_text;
    last_custom_right = right_text;
    update();
}

void StatusBarWidget::set_snapshot(const StatusBarSnapshot& snap) {
    if (!custom_mode && snap == last_snapshot) {
        return;
    }
    custom_mode = false;
    last_snapshot = snap;
    update();
}

void StatusBarWidget::paintEvent(QPaintEvent* event) {
    (void)event;
    const int w = width();
    const int h = height();
    if (w <= 0 || h <= 0) return;

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setFont(bar_font);
    const QFontMetrics fm(bar_font);
    QFont bold_font = bar_font;
    bold_font.setBold(true);
    const QFontMetrics bfm(bold_font);

    QColor user_bg(static_cast<int>(std::clamp(STATUS_BAR_COLOR[0], 0.0f, 1.0f) * 255),
                   static_cast<int>(std::clamp(STATUS_BAR_COLOR[1], 0.0f, 1.0f) * 255),
                   static_cast<int>(std::clamp(STATUS_BAR_COLOR[2], 0.0f, 1.0f) * 255));
    const bool is_default_black = (user_bg.red() < 16 && user_bg.green() < 16 && user_bg.blue() < 16);
    const bool dark_bg = user_bg.lightness() < 128;

    const QColor c_bg = is_default_black ? QColor("#1a1b26") : user_bg;
    const QColor c_sec_b = is_default_black ? QColor("#292e42")
        : (dark_bg ? user_bg.lighter(135) : user_bg.darker(112));
    const QColor c_fg = is_default_black ? QColor("#c0caf5")
        : QColor(static_cast<int>(std::clamp(STATUS_BAR_TEXT_COLOR[0], 0.0f, 1.0f) * 255),
                 static_cast<int>(std::clamp(STATUS_BAR_TEXT_COLOR[1], 0.0f, 1.0f) * 255),
                 static_cast<int>(std::clamp(STATUS_BAR_TEXT_COLOR[2], 0.0f, 1.0f) * 255));
    const QColor c_muted = dark_bg ? QColor("#7880a4") : QColor("#565f89");
    const QColor c_mode_fg = QColor("#15161e");

    p.fillRect(rect(), c_bg);
    hit_regions.clear();

    if (custom_mode) {
        p.setPen(c_fg);
        int right_w = 0;
        if (!last_custom_right.isEmpty()) {
            right_w = std::min(w / 2, fm.horizontalAdvance(last_custom_right) + 20);
            p.drawText(QRect(w - right_w, 0, right_w - 8, h), Qt::AlignRight | Qt::AlignVCenter, last_custom_right);
        }
        int left_avail = std::max(40, w - right_w - 16);
        QString elided_left = fm.elidedText(last_custom_left, Qt::ElideRight, left_avail);
        p.drawText(QRect(8, 0, left_avail, h), Qt::AlignLeft | Qt::AlignVCenter, elided_left);
        return;
    }

    const auto& s = last_snapshot;
    const int slant = std::clamp(h / 3, 6, 11);

    // Determine Neovim-like mode label & lualine accent color
    QString mode_text = "NORMAL";
    QColor c_accent("#7aa2f7");
    if (s.typing_mode) {
        mode_text = "TYPING";
        c_accent = QColor("#9ece6a");
    }
    else if (s.is_searching) {
        mode_text = "SEARCH";
        c_accent = QColor("#9ece6a");
    }
    else if (s.visual_mode) {
        mode_text = (s.visual_kind == 1) ? "V-WORD"
            : ((s.visual_kind == 2) ? "V-LINE" : "VISUAL");
        c_accent = QColor("#bb9af7");
    }
    else if (s.rect_select_mode || s.point_select_mode) {
        mode_text = "SELECT";
        c_accent = QColor("#e0af68");
    }
    else if (s.grid_mode) {
        mode_text = "GRID";
        c_accent = QColor("#7dcfff");
    }
    else if (s.hint_mode) {
        mode_text = "HINT";
        c_accent = QColor("#7dcfff");
    }
    else if (s.is_linking || s.is_editing_link) {
        mode_text = s.is_editing_link ? "EDIT" : "LINK";
        c_accent = QColor("#e0af68");
    }
    else if (!s.brush_tag.isEmpty()) {
        mode_text = "DRAW";
        c_accent = QColor("#f7768e");
    }
    else if (s.presentation_mode) {
        mode_text = "PRESENT";
        c_accent = QColor("#bb9af7");
    }
    else if (s.visual_scroll_mode) {
        mode_text = "RULER";
        c_accent = QColor("#e0af68");
    }
    else if (s.mouse_drag_mode) {
        mode_text = "DRAG";
        c_accent = QColor("#2ac3de");
    }
    else if (s.pending_input) {
        mode_text = "PENDING";
        c_accent = QColor("#e0af68");
    }
    else if (s.split_active) {
        mode_text = s.split_sync ? "SPLIT*" : "SPLIT";
        c_accent = QColor("#7dcfff");
    }

    auto draw_right_block = [&](int x_start, int body_w, const QColor& fill_col, const QColor& next_col) -> int {
        QPolygon poly;
        poly << QPoint(x_start, 0)
             << QPoint(x_start + body_w, 0)
             << QPoint(x_start + body_w + slant, h / 2)
             << QPoint(x_start + body_w, h)
             << QPoint(x_start, h);
        p.setPen(Qt::NoPen);
        p.setBrush(fill_col);
        p.drawPolygon(poly);
        Q_UNUSED(next_col);
        return x_start + body_w + slant;
    };

    auto draw_left_block = [&](int x_end, int body_w, const QColor& fill_col) -> int {
        int x_body_start = x_end - body_w;
        QPolygon poly;
        poly << QPoint(x_body_start, 0)
             << QPoint(x_end, 0)
             << QPoint(x_end, h)
             << QPoint(x_body_start, h)
             << QPoint(x_body_start - slant, h / 2);
        p.setPen(Qt::NoPen);
        p.setBrush(fill_col);
        p.drawPolygon(poly);
        return x_body_start - slant;
    };

    // --- Section Z (far right: page/total) & Section Y (zoom · progress % · time) ---
    QString sec_z_text = s.has_document
        ? QString("%1/%2").arg(s.current_page + 1).arg(s.num_pages)
        : QString("0/0");
    if (s.has_document && !s.page_label.isEmpty() && s.page_label != QString::number(s.current_page + 1)) {
        sec_z_text = QString("%1 [%2]/%3").arg(s.current_page + 1).arg(s.page_label).arg(s.num_pages);
    }

    QStringList y_parts;
    if (s.has_document) {
        int pct = (s.num_pages > 0) ? ((s.current_page + 1) * 100 / s.num_pages) : 0;
        y_parts << QString("%1%").arg(s.zoom_percent)
                << QString("%1%").arg(pct);
    }
    if (!s.time_text.isEmpty()) {
        y_parts << s.time_text;
    }
    QString sec_y_text = y_parts.isEmpty() ? QString("--") : y_parts.join(" \u2502 ");

    const int z_body_w = bfm.horizontalAdvance(sec_z_text) + 18;
    const int y_body_w = fm.horizontalAdvance(sec_y_text) + 18 + slant;

    // Paint Section Y first so Z overlays cleanly from the right
    int y_right_edge = w - z_body_w;
    int left_of_y = draw_left_block(y_right_edge, y_body_w, c_sec_b);
    int left_of_z = draw_left_block(w, z_body_w, c_accent);

    p.setFont(bold_font);
    p.setPen(c_mode_fg);
    p.drawText(QRect(left_of_z + slant, 0, z_body_w, h), Qt::AlignCenter, sec_z_text);

    p.setFont(bar_font);
    p.setPen(c_fg);
    p.drawText(QRect(left_of_y + slant, 0, y_body_w - slant, h), Qt::AlignCenter, sec_y_text);

    if (s.has_document) {
        hit_regions.push_back({QRect(left_of_y, 0, y_body_w + slant, h), StatusBarAction::ZoomAndProgress});
        hit_regions.push_back({QRect(left_of_z, 0, w - left_of_z, h), StatusBarAction::PageNumber});
    }

    // --- Section A (far left: Mode badge) ---
    const int a_body_w = bfm.horizontalAdvance(mode_text) + 18;
    // Compute Section B (filename / branch-style pill) width first to paint B under A cleanly
    QString b_text = s.has_document ? s.doc_name : QString("No Document");
    if (b_text.isEmpty() && s.has_document) b_text = "document";
    const int max_b_w = std::max(80, w / 4);
    b_text = fm.elidedText(b_text, Qt::ElideMiddle, max_b_w - 20);
    const int b_body_w = fm.horizontalAdvance(b_text) + 18;

    int x_after_b = draw_right_block(a_body_w, b_body_w + slant, c_sec_b, c_bg);
    draw_right_block(0, a_body_w, c_accent, c_sec_b);

    p.setFont(bold_font);
    p.setPen(c_mode_fg);
    p.drawText(QRect(0, 0, a_body_w, h), Qt::AlignCenter, mode_text);

    p.setFont(bar_font);
    p.setPen(c_fg);
    p.drawText(QRect(a_body_w + slant + 4, 0, b_body_w - 4, h), Qt::AlignCenter, b_text);

    hit_regions.push_back({QRect(0, 0, a_body_w + slant, h), StatusBarAction::Mode});
    if (s.has_document) {
        hit_regions.push_back({QRect(a_body_w + slant, 0, x_after_b - (a_body_w + slant), h), StatusBarAction::Document});
    }

    // --- Right Section X (live showcmd prefix/count + active pane + history + view flags) ---
    int x_w = 0;
    int x_right_cursor = left_of_y - 8;
    if (!s.pending_keys.isEmpty() && (x_right_cursor - x_after_b) > 80) {
        QString key_badge = s.pending_input ? (s.pending_keys + "-") : s.pending_keys;
        int kw = bfm.horizontalAdvance(key_badge) + 8;
        p.setFont(bold_font);
        p.setPen(QColor("#e0af68"));
        p.drawText(QRect(x_right_cursor - kw, 0, kw, h), Qt::AlignRight | Qt::AlignVCenter, key_badge);
        p.setFont(bar_font);
        x_w += kw + 6;
        x_right_cursor -= (kw + 6);
    }

    struct SectionXItem { QString text; StatusBarAction action; };
    std::vector<SectionXItem> x_items;
    if (s.split_active && s.split_pane_num > 0) x_items.push_back({QString("P%1").arg(s.split_pane_num), StatusBarAction::SplitPane});
    if (s.history_total > 1) x_items.push_back({QString("@%1/%2").arg(s.history_pos).arg(s.history_total), StatusBarAction::History});
    if (!s.color_mode_tag.isEmpty()) x_items.push_back({s.color_mode_tag, StatusBarAction::ColorMode});
    if (s.column_mode) x_items.push_back({QString("COL %1").arg(s.column_index + 1), StatusBarAction::ColumnMode});
    if (s.two_page_mode) x_items.push_back({"2P", StatusBarAction::TwoPage});
    if (s.smooth_scroll) x_items.push_back({"smooth", StatusBarAction::SmoothScroll});
    if (!s.brush_tag.isEmpty()) x_items.push_back({s.brush_tag, StatusBarAction::None});
    if (s.synctex_mode) x_items.push_back({"synctex", StatusBarAction::SyncTeX});
    if (s.horizontal_scroll_locked) x_items.push_back({"lock", StatusBarAction::LockScroll});
    if (s.has_close_portal) x_items.push_back({"portal", StatusBarAction::Portals});

    if (!x_items.empty() && (x_right_cursor - x_after_b) > 120) {
        const int sep_w = fm.horizontalAdvance(" \u2502 ");
        const int min_x_left = x_after_b + (x_right_cursor - x_after_b) / 2;
        int cursor = x_right_cursor;
        bool first_drawn = true;
        for (auto it = x_items.rbegin(); it != x_items.rend(); ++it) {
            int iw = fm.horizontalAdvance(it->text);
            int need = iw + (first_drawn ? 0 : sep_w);
            if (cursor - need < min_x_left) {
                break;
            }
            if (!first_drawn) {
                cursor -= sep_w;
                p.setPen(c_muted);
                p.drawText(QRect(cursor, 0, sep_w, h), Qt::AlignCenter, "\u2502");
            }
            QRect item_rect(cursor - iw, 0, iw, h);
            p.setPen(c_muted);
            p.drawText(item_rect, Qt::AlignRight | Qt::AlignVCenter, it->text);
            if (it->action != StatusBarAction::None) {
                hit_regions.push_back({item_rect.adjusted(-3, 0, 3, 0), it->action});
            }
            cursor -= iw;
            first_drawn = false;
        }
        x_w += (x_right_cursor - cursor) + 8;
    }

    // --- Center Section C (Neovim-style annotation diagnostics + chapter / search / messages) ---
    int c_start = x_after_b + 10;
    if (s.has_document && (left_of_y - x_w - c_start) > 160) {
        struct DiagItem { QString label; QColor color; StatusBarAction action; };
        std::vector<DiagItem> diags;
        if (s.num_highlights > 0) diags.push_back({QString("H:%1").arg(s.num_highlights), QColor("#9ece6a"), StatusBarAction::Highlights});
        if (s.num_bookmarks > 0) diags.push_back({QString("B:%1").arg(s.num_bookmarks), QColor("#7aa2f7"), StatusBarAction::Bookmarks});
        if (s.num_portals > 0) diags.push_back({QString("P:%1").arg(s.num_portals), QColor("#bb9af7"), StatusBarAction::Portals});

        if (!diags.empty()) {
            for (const auto& d_item : diags) {
                int dw = fm.horizontalAdvance(d_item.label);
                if (c_start + dw + 24 >= left_of_y - x_w) break;
                QRect diag_rect(c_start, 0, dw, h);
                p.setPen(dark_bg ? d_item.color : d_item.color.darker(140));
                p.drawText(diag_rect, Qt::AlignLeft | Qt::AlignVCenter, d_item.label);
                hit_regions.push_back({diag_rect.adjusted(-3, 0, 3, 0), d_item.action});
                c_start += dw + 8;
            }
            p.setPen(c_muted);
            p.drawText(QRect(c_start - 2, 0, 10, h), Qt::AlignCenter, "\u2502");
            c_start += 12;
        }
    }

    int c_avail = std::max(0, left_of_y - x_w - c_start - 10);
    if (c_avail > 24) {
        QStringList c_parts;
        if (s.is_searching) {
            QString st = QString("Match %1/%2").arg(s.search_index).arg(s.search_total);
            if (s.search_progress_pct >= 0 && s.search_progress_pct < 100) {
                st += QString(" (%1%)").arg(s.search_progress_pct);
            }
            c_parts << st;
        }
        if (s.is_indexing) c_parts << "indexing...";
        if (!s.network_tag.isEmpty()) c_parts << s.network_tag.toLower();
        if (!s.preview_tag.isEmpty()) c_parts << s.preview_tag;
        if (!s.custom_message.isEmpty()) c_parts << s.custom_message;
        if (!s.selected_highlight_note.isEmpty()) c_parts << s.selected_highlight_note;
        if (!s.context_title.isEmpty()) c_parts << s.context_title;

        QString c_text = c_parts.join("  \u203a  ");
        if (!c_text.isEmpty()) {
            QString elided_c = fm.elidedText(c_text, Qt::ElideRight, c_avail);
            p.setPen(c_muted);
            p.drawText(QRect(c_start, 0, c_avail, h), Qt::AlignLeft | Qt::AlignVCenter, elided_c);
        }
    }
}
