#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QTemporaryDir>
#include <QTimer>

#include <cassert>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include <sqlite3.h>

#include "book.h"
#include "checksum.h"
#include "config.h"
#include "coordinates.h"
#include "database.h"
#include "document.h"
#include "document_view.h"
#include "input.h"
#include "main_widget.h"
#include "path.h"
#include "pdf_renderer.h"
#include "ui.h"
#include "utils.h"
#include "vulkan_canvas.h"

#include <QImage>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <new>
#include <set>
#include <thread>

// Globals normally defined in main.cpp
std::string APPLICATION_VERSION = "3.0.0-dev";
int DATABASE_VERSION = 3;
std::wstring APPLICATION_NAME = L"sioyek";
std::string LOG_FILE_NAME = "sioyek_log.txt";
std::ofstream LOG_FILE;

Path standard_data_path;
Path default_config_path(L"");
Path default_keys_path(L"");
std::vector<Path> user_config_paths = {};
std::vector<Path> user_keys_paths = {};
Path database_file_path(L"");
Path local_database_file_path(L"");
Path global_database_file_path(L"");
Path tutorial_path(L"");

Path last_opened_file_address_path(L"");
Path auto_config_path(L"");
Path downloaded_papers_path(L"");
ScratchPad global_scratchpad;

int next_window_id = 0;
std::vector<MainWidget*> windows;
QString global_font_family;

bool DEBUG = false;

static int failures = 0;

#define CHECK(cond, msg)                                                                           \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::cerr << "[FAIL] " << __func__ << ":" << __LINE__ << ": " << (msg) << "\n";        \
            ++failures;                                                                            \
        }                                                                                          \
    } while (0)

static void test_database_bugs() {
    QTemporaryDir tmp;
    CHECK(tmp.isValid(), "Temporary directory should be valid");

    const std::wstring local_db_path = tmp.filePath("local.db").toStdWString();
    const std::wstring global_db_path = tmp.filePath("shared.db").toStdWString();

    DatabaseManager db;
    CHECK(db.open(local_db_path, global_db_path), "DatabaseManager::open should succeed");
    db.ensure_database_compatibility(local_db_path, global_db_path);
    db.ensure_schema_compatibility();

    // 1. Fresh split DB must be at DATABASE_VERSION after compatibility checks (not stuck at 0).
    CHECK(db.get_version() == DATABASE_VERSION,
          "Fresh split database should have PRAGMA user_version == DATABASE_VERSION");

    // 2. select_highlight_with_type must select 10 columns (including text_annot) matching highlight_select_callback.
    CHECK(db.insert_highlight_with_annotation("doc_hash_1", L"highlight desc", L"note text",
                                              10.0f, 20.0f, 30.0f, 40.0f, 'a', L"hl-uuid-1"),
          "insert_highlight_with_annotation should succeed");

    std::vector<Highlight> selected_hl;
    CHECK(db.select_highlight_with_type("doc_hash_1", 'a', selected_hl),
          "select_highlight_with_type should succeed");
    CHECK(selected_hl.size() == 1, "select_highlight_with_type should return 1 highlight");
    if (selected_hl.size() == 1) {
        CHECK(selected_hl[0].text_annot == L"note text",
              "select_highlight_with_type must preserve text_annot");
        CHECK(selected_hl[0].uuid == "hl-uuid-1",
              "select_highlight_with_type must preserve uuid");
    }

    // 3. SQL escaping for single quote in mark symbol, highlight type, and freetext font_face.
    CHECK(db.insert_mark("doc_hash_1", '\'', 123.0f, L"mark-quote-uuid"),
          "insert_mark with quote symbol should succeed");
    std::vector<std::pair<std::string, float>> global_marks;
    CHECK(db.select_global_mark('\'', global_marks),
          "select_global_mark with quote symbol should succeed");
    CHECK(global_marks.size() == 1, "select_global_mark should find quote mark");
    CHECK(db.update_mark("doc_hash_1", '\'', 456.0f, {}, {}),
          "update_mark with quote symbol should succeed");
    CHECK(db.delete_mark_with_symbol('\''),
          "delete_mark_with_symbol with quote symbol should succeed");

    CHECK(db.insert_highlight_with_annotation("doc_hash_1", L"highlight desc", L"note text",
                                              10.0f, 20.0f, 30.0f, 40.0f, '\'', L"hl-quote-uuid"),
          "insert_highlight_with_annotation with quote type should succeed");
    std::vector<Highlight> quote_hls;
    CHECK(db.select_highlight_with_type("doc_hash_1", '\'', quote_hls),
          "select_highlight_with_type with quote type should succeed");
    CHECK(quote_hls.size() == 1, "select_highlight_with_type should find quote-type highlight");

    BookMark freetext_bm;
    freetext_bm.description = L"freetext";
    freetext_bm.y_offset_ = 100.0f;
    freetext_bm.begin_x = 1.0f;
    freetext_bm.begin_y = 2.0f;
    freetext_bm.end_x = 3.0f;
    freetext_bm.end_y = 4.0f;
    freetext_bm.color[0] = 0.2f;
    freetext_bm.color[1] = 0.3f;
    freetext_bm.color[2] = 0.4f;
    freetext_bm.font_size = 14.0f;
    freetext_bm.font_face = L"Font'Name";
    freetext_bm.uuid = "bm-ft-1";
    CHECK(db.insert_bookmark_freetext("doc_hash_1", freetext_bm),
          "insert_bookmark_freetext with quote in font_face should succeed");

    // 4. import_json must preserve freetext bookmark fields and visible portal src_offset_x.
    QJsonObject import_root;
    QJsonArray bms_arr;
    QJsonObject bm_obj;
    bm_obj["document_checksum"] = "doc_hash_import";
    bm_obj["description"] = "imported freetext";
    bm_obj["y_offset"] = 100.0;
    bm_obj["begin_x"] = 10.0;
    bm_obj["begin_y"] = 20.0;
    bm_obj["end_x"] = 30.0;
    bm_obj["end_y"] = 40.0;
    bm_obj["color_red"] = 0.1;
    bm_obj["color_green"] = 0.2;
    bm_obj["color_blue"] = 0.3;
    bm_obj["font_size"] = 16.0;
    bm_obj["font_face"] = "Sans";
    bm_obj["uuid"] = "imp-bm-1";
    bm_obj["creation_time"] = "2026-01-01 00:00:00";
    bm_obj["modification_time"] = "2026-01-01 00:00:00";
    bms_arr.append(bm_obj);

    QJsonArray portals_arr;
    QJsonObject p_obj;
    p_obj["src_document"] = "doc_hash_import";
    p_obj["dst_document"] = "doc_hash_dst";
    p_obj["src_offset_y"] = 50.0;
    p_obj["src_offset_x"] = 25.0;
    p_obj["dst_offset_x"] = 5.0;
    p_obj["dst_offset_y"] = 6.0;
    p_obj["dst_zoom_level"] = 1.5;
    p_obj["uuid"] = "imp-portal-1";
    p_obj["creation_time"] = "2026-01-01 00:00:00";
    p_obj["modification_time"] = "2026-01-01 00:00:00";
    portals_arr.append(p_obj);

    QJsonObject doc_obj;
    doc_obj["checksum"] = "doc_hash_import";
    doc_obj["offset_x"] = 0.0;
    doc_obj["offset_y"] = 0.0;
    doc_obj["zoom_level"] = 1.0;
    doc_obj["bookmarks"] = bms_arr;
    doc_obj["portals"] = portals_arr;

    QJsonArray docs_arr;
    docs_arr.append(doc_obj);
    import_root["documents"] = docs_arr;

    QString json_path = tmp.filePath("import_test.json");
    {
        QFile jf(json_path);
        CHECK(jf.open(QIODevice::WriteOnly), "open import_test.json");
        jf.write(QJsonDocument(import_root).toJson());
    }
    CachedChecksummer import_cs({});
    db.import_json(json_path.toStdWString(), &import_cs);

    std::vector<BookMark> imported_bms;
    CHECK(db.select_bookmark("doc_hash_import", imported_bms), "select imported bookmarks");
    CHECK(imported_bms.size() == 1 && imported_bms[0].is_freetext(),
          "import_json must preserve freetext bookmark fields");

    std::vector<Portal> imported_portals;
    CHECK(db.select_links("doc_hash_import", imported_portals), "select imported portals");
    CHECK(imported_portals.size() == 1 && imported_portals[0].src_offset_x.has_value(),
          "import_json must preserve visible portal src_offset_x");
}

static void test_book_bugs() {
    // 1. Portal::get_rectangle on invisible portal (!src_offset_x.has_value()) must not throw.
    Portal invisible;
    invisible.src_offset_y = 42.0f;
    invisible.src_offset_x = {};
    bool threw = false;
    try {
        (void)invisible.get_rectangle();
    } catch (const std::bad_optional_access&) {
        threw = true;
    }
    CHECK(!threw, "Portal::get_rectangle on invisible portal must not throw std::bad_optional_access");

    // 2. BookMark::from_json without begin_y/end_y must not become freetext.
    QJsonObject bm_json;
    bm_json["y_offset"] = 123.0;
    bm_json["description"] = "plain bookmark";
    BookMark plain_bm;
    plain_bm.from_json(bm_json);
    CHECK(!plain_bm.is_freetext(),
          "BookMark::from_json without begin_y/end_y must not set is_freetext() == true");
}

static void test_document_bugs() {
    QTemporaryDir tmp;
    CHECK(tmp.isValid(), "Temporary directory should be valid");
    const std::wstring l_path = tmp.filePath("l.db").toStdWString();
    const std::wstring g_path = tmp.filePath("g.db").toStdWString();
    DatabaseManager db;
    CHECK(db.open(l_path, g_path), "DB open for Document test");
    db.ensure_database_compatibility(l_path, g_path);

    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    CHECK(ctx != nullptr, "fz_new_context should succeed");
    {
        CachedChecksummer checksummer({});
        DocumentManager dm(ctx, &db, &checksummer);
        Document* doc = dm.get_document(L"nonexistent_test_doc.pdf");
        CHECK(doc != nullptr, "DocumentManager::get_document should return a Document");

    // 1. delete_highlight on empty highlights must not crash/underflow.
    Highlight dummy_hl;
    dummy_hl.description = L"x";
    doc->delete_highlight(dummy_hl);

    // 2. delete_highlight when hl is not present in non-empty highlights must not underflow/loop OOB.
    doc->add_highlight(L"existing", {}, {0.0f, 0.0f}, {1.0f, 1.0f}, 'a');
    doc->delete_highlight(dummy_hl);
    CHECK(doc->get_highlights().size() == 1,
          "delete_highlight for non-matching hl should leave existing highlights intact");

    // 3. find_reference_page_with_reference_text & get_page_from_character_offset on empty index must not underflow.
    CHECK(doc->find_reference_page_with_reference_text(L"foo") == -1,
          "find_reference_page_with_reference_text on empty index should return -1");
    CHECK(doc->get_page_from_character_offset(10) == 0,
          "get_page_from_character_offset on empty index should not underflow");

    // 4. get_marks_json must export marks, not portals.
    doc->add_mark('m', 50.0f, {}, {});
    QJsonArray marks_arr = doc->get_marks_json();
    CHECK(marks_arr.size() == 1, "get_marks_json should export added marks (not portals)");

    // 5. get_page_size_smart on unopen/null pixmap must not crash.
    (void)doc->get_page_size_smart(false, 0, nullptr, nullptr, nullptr);

    // 6. CharacterIterator(nullptr) must not crash.
    CharacterIterator null_it(nullptr);
    CHECK(null_it == CharacterIterator(nullptr, nullptr, nullptr),
          "CharacterIterator(nullptr) must equal empty iterator");

    // 7. Out-of-bounds index guards in Document methods.
    doc->delete_highlight_with_index(-1);
    doc->delete_bookmark_with_index(-1);
    doc->update_highlight_type(-1, 'b');
        int out_idx = -1, out_page = -1;
        (void)doc->get_ith_next_line_from_absolute_y(0, 0, 1, true, &out_idx, &out_page);
    }

    fz_drop_context(ctx);
}

static void test_document_view_bugs() {
    QTemporaryDir tmp;
    DatabaseManager db;
    db.open(tmp.filePath("l.db").toStdWString(), tmp.filePath("g.db").toStdWString());
    db.create_tables();
    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    {
        CachedChecksummer checksummer({});
        DocumentManager dm(ctx, &db, &checksummer);
        DocumentView view(&db, &dm, &checksummer);

    // 1. get_page_space_y must return page_space_y (distinct from page_space_x).
    view.set_page_space_x(11.0f);
    view.set_page_space_y(27.0f);
    CHECK(std::abs(view.get_page_space_y() - 27.0f) < 1e-4f,
          "DocumentView::get_page_space_y must return page_space_y, not page_space_x");

    // 2. zoom_in_cursor when zoom_level == 0 must not produce NaN offset.
    view.set_zoom_level(0.0f, true);
    view.set_offset_x(10.0f);
    view.set_offset_y(20.0f);
    view.zoom_in_cursor({100, 100});
    CHECK(std::isfinite(view.get_offset_x()) && std::isfinite(view.get_offset_y()),
          "DocumentView::zoom_in_cursor at zoom_level=0 must not produce NaN offsets");

    // 3. window_to_normalized_window_pos with 0 view dimensions must not produce NaN/Inf.
    view.on_view_size_change(0, 0);
    NormalizedWindowPos npos = view.window_to_normalized_window_pos({10, 10});
    CHECK(std::isfinite(npos.x) && std::isfinite(npos.y),
          "window_to_normalized_window_pos with 0 view size must not produce NaN/Inf");

    // 4. document_to_virtual_pos with empty cached_virtual_rects / invalid page must not crash OOB.
    VirtualPos vpos = view.document_to_virtual_pos(DocumentPos{-1, 0.0f, 0.0f});
        CHECK(std::isfinite(vpos.x) && std::isfinite(vpos.y),
              "document_to_virtual_pos with invalid page must not crash");
    }

    fz_drop_context(ctx);
}

static void test_utils_bugs() {
    // 1. search_text_with_index: empty page_begin_indices must not underflow/crash.
    std::vector<int> empty_indices;
    auto empty_res = search_text_with_index(L"hello", empty_indices, L"hello",
                                            SearchCaseSensitivity::CaseInsensitive, 0, 0, 0);
    CHECK(empty_res.empty(), "search_text_with_index with empty page_begin_indices must return empty");

    // 2. search_text_with_index: bounded [min_page, max_page] must not emit bogus match or scan past max_page.
    std::wstring index = L"aaaa bbbb cccc";
    std::vector<int> page_begins = {0, 5, 10};
    auto bounded_res = search_text_with_index(index, page_begins, L"cccc",
                                              SearchCaseSensitivity::CaseSensitive, 0, 0, 1);
    CHECK(bounded_res.empty(),
          "search_text_with_index bounded to pages [0,1] must not return matches from page 2");

    // 3. get_path_unique_prefix on empty input must not underflow size_t.
    std::vector<std::wstring> empty_paths;
    auto prefixes = get_path_unique_prefix(empty_paths);
    CHECK(prefixes.empty(), "get_path_unique_prefix on empty input must return empty");

    // 4. get_flat_words_from_flat_chars & get_word_rect_list_from_flat_chars must include final word.
    fz_stext_char c1{}, c2{}, c3{};
    c1.c = 'h'; c1.quad = {{0, 0}, {5, 0}, {0, 10}, {5, 10}};
    c2.c = ' '; c2.quad = {{5, 0}, {10, 0}, {5, 10}, {10, 10}};
    c3.c = '!'; c3.quad = {{30, 0}, {35, 0}, {30, 10}, {35, 10}};
    std::vector<fz_stext_char*> chars = {&c1, &c2, &c3};
    std::vector<PagelessDocumentRect> word_rects;
    get_flat_words_from_flat_chars(chars, word_rects, nullptr);
    CHECK(word_rects.size() == 2,
          "get_flat_words_from_flat_chars must include the final word");

    std::vector<std::wstring> words;
    std::vector<std::vector<PagelessDocumentRect>> word_char_rects;
    get_word_rect_list_from_flat_chars(chars, words, word_char_rects);
    CHECK(words.size() == 2 && words[0] == L"h " && words[1] == L"!",
          "get_word_rect_list_from_flat_chars must include the final word");

    // 5. find_first_regex_match on invalid regex must not crash with uncaught std::regex_error.
    bool regex_threw = false;
    try {
        (void)find_first_regex_match(L"abc", L"[unclosed");
    } catch (const std::regex_error&) {
        regex_threw = true;
    }
    CHECK(!regex_threw, "find_first_regex_match must catch std::regex_error on invalid regex");

    // 6. String/path/color edge-case bounds guards.
    CHECK(get_f_key(L"<>") == 0 && get_f_key(L"f") == 0 && get_f_key(L"") == 0,
          "get_f_key must handle short/empty strings safely");
    std::vector<std::wstring> split_res;
    split_key_string(L"a", L"ab", split_res);
    CHECK(split_res.size() == 1 && split_res[0] == L"a",
          "split_key_string must handle needle longer than haystack");
    CHECK(add_redundant_dot_to_path(L"/") == L"/" && add_redundant_dot_to_path(L"").empty(),
          "add_redundant_dot_to_path must handle '/' and empty strings safely");
    float color_out[3] = {0, 0, 0};
    hexademical_to_normalized_color(L"abc", color_out, 3);
    CHECK(type_name_similarity_score(L"", L"abc") == 0,
          "type_name_similarity_score must handle empty strings safely");
    (void)bound_rects({});
}

static void test_config_and_input_bugs() {
    // 1. ConfigManager::deserialize_config on unknown key must not dereference null.
    ConfigManager cm(Path(L""), Path(L""), {});
    CHECK(!cm.deserialize_config("nonexistent_config_key_xyz", L"123"),
          "ConfigManager::deserialize_config on unknown key must return false safely");

    // 2. volume_up_command must be registered.
    CHECK(cm.get_mut_config_with_name(L"volume_up_command") != nullptr,
          "volume_up_command must be registered in ConfigManager");

    // 3. ensure_between_0_and_1 / color validator must reject 1.5 and -0.5.
    Config* bg = cm.get_mut_config_with_name(L"background_color");
    CHECK(bg != nullptr && bg->validator != nullptr, "background_color config must exist with validator");
    if (bg && bg->validator) {
        CHECK(!bg->validator(L"1.5 0.5 0.5"), "Color validator must reject 1.5");
        CHECK(!bg->validator(L"-0.5 0.5 0.5"), "Color validator must reject -0.5");
        CHECK(bg->validator(L"0.5 0.5 0.5"), "Color validator must accept 0.5 0.5 0.5");
    }

    // 4. Cyclic `source` directives in ConfigManager::deserialize_file must not stack overflow.
    QTemporaryDir tmp;
    QString cfg_a = tmp.filePath("a.config");
    QString cfg_b = tmp.filePath("b.config");
    {
        QFile fa(cfg_a);
        CHECK(fa.open(QIODevice::WriteOnly), "open a.config");
        fa.write(("source " + cfg_b + "\n").toUtf8());
    }
    {
        QFile fb(cfg_b);
        CHECK(fb.open(QIODevice::WriteOnly), "open b.config");
        fb.write(("source " + cfg_a + "\n").toUtf8());
    }
    std::vector<std::string> changed;
    cm.deserialize_file(&changed, cfg_a.toStdWString(), true);
    CHECK(true, "Cyclic source config deserialization completed without stack overflow");

    // 5. parse_menu_string must not infinite-loop on unexpected characters like '-'.
    auto menu = parse_menu_string(nullptr, "test", "next_page-prev_page");
    CHECK(menu != nullptr, "parse_menu_string must terminate on unexpected characters");
}

extern std::map<std::wstring, std::wstring> ADDITIONAL_COMMANDS;
AbsoluteRect get_rect_from_string(std::wstring str, DocumentView* dv);
AbsoluteDocumentPos get_point_from_string(std::wstring str);
std::wstring strip_garbage_from_paper_name(std::wstring paper_name);
InputParseTreeNode parse_token(std::wstring token);
bool is_text_refernce_rather_than_paper_name(std::wstring text);

static void test_batch3_bugs() {
    QTemporaryDir tmp;
    const std::wstring l_path = tmp.filePath("l3.db").toStdWString();
    const std::wstring g_path = tmp.filePath("g3.db").toStdWString();
    DatabaseManager db;
    CHECK(db.open(l_path, g_path), "DB open for batch 3");
    db.ensure_database_compatibility(l_path, g_path);

    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    {
        CachedChecksummer cs({});
        DocumentManager dm(ctx, &db, &cs);

        // 1. Document::get_page_intersecting_drawing_indices with out-of-range drawing type must not read mask OOB.
    Document* doc = dm.get_document(L"nonexistent_batch3.pdf");
    FreehandDrawing bad_type_drawing;
    bad_type_drawing.type = '!'; // outside 'a'..'z'
    bad_type_drawing.points.push_back({{10.0f, 10.0f}, 1.0f});
    doc->add_freehand_drawing(bad_type_drawing);
    bool mask[26];
    std::fill(std::begin(mask), std::end(mask), true);
    auto hit = doc->get_page_intersecting_drawing_indices(0, AbsoluteRect({0, 0}, {100, 100}), mask);
    CHECK(hit.empty(), "Out-of-range drawing type should not read mask OOB");

    // 2. DocumentView null-document safety.
    DocumentView view(&db, &dm, &cs);
    view.set_offset_y(10.0f);
    CHECK(view.get_highlight_index_in_pos({10, 10}) == -1,
          "get_highlight_index_in_pos with null document must return -1");
    view.goto_left();
    view.goto_right();
    view.goto_left_smart();
    view.goto_right_smart();

    // 3. find_closest_line_to_document_point with null page or line->first_char == nullptr.
    int line_idx = -1;
    CHECK(find_closest_line_to_document_point(nullptr, {0, 0}, &line_idx) == nullptr,
          "find_closest_line_to_document_point(nullptr) must return nullptr");
    fz_stext_line empty_line{};
    empty_line.bbox = {100, 100, 200, 200};
    empty_line.first_char = nullptr;
    fz_stext_block text_blk{};
    text_blk.type = FZ_STEXT_BLOCK_TEXT;
    text_blk.u.t.first_line = &empty_line;
    fz_stext_page fake_page{};
    fake_page.first_block = &text_blk;
    CHECK(find_closest_line_to_document_point(&fake_page, {0, 0}, &line_idx) == nullptr,
          "find_closest_line_to_document_point must skip lines with null first_char");

    // 4. get_path_extras_file_name on empty path must not throw std::bad_optional_access.
    bool opt_threw = false;
    try {
        (void)get_path_extras_file_name(L"");
    } catch (const std::bad_optional_access&) {
        opt_threw = true;
    }
    CHECK(!opt_threw, "get_path_extras_file_name(L\"\") must not throw std::bad_optional_access");

    // 5. get_rect_from_string / get_point_from_string malformed inputs must not throw or crash.
    bool str_threw = false;
    try {
        (void)get_rect_from_string(L"W", &view);
        (void)get_rect_from_string(L"1 2", &view);
        (void)get_point_from_string(L"1");
    } catch (const std::out_of_range&) {
        str_threw = true;
    }
    CHECK(!str_threw, "get_rect_from_string / get_point_from_string must handle malformed strings safely");

    // 6. ConfigManager::deserialize_file with new_command missing space must not register self-referential command.
    QString bad_cfg = tmp.filePath("bad_cmd.config");
    {
        QFile f(bad_cfg);
        CHECK(f.open(QIODevice::WriteOnly), "open bad_cmd.config");
        f.write("new_command _no_space_cmd_test\n");
    }
    ConfigManager cm(Path(L""), Path(L""), {});
    std::vector<std::string> changed;
    cm.deserialize_file(&changed, bad_cfg.toStdWString(), true);
        CHECK(ADDITIONAL_COMMANDS.find(L"_no_space_cmd_test") == ADDITIONAL_COMMANDS.end(),
              "new_command without value must not register a self-referential command");
    }

    fz_drop_context(ctx);
}

static void test_batch4_bugs() {
    // 1. DatabaseManager sqlite3_exec callbacks must handle SQL NULL columns safely.
    QTemporaryDir tmp;
    const std::wstring l_path = tmp.filePath("l4.db").toStdWString();
    const std::wstring g_path = tmp.filePath("g4.db").toStdWString();
    {
        DatabaseManager db;
        CHECK(db.open(l_path, g_path), "DB open for batch 4");
        db.ensure_database_compatibility(l_path, g_path);
    }

    sqlite3* raw_db = nullptr;
    CHECK(sqlite3_open(utf8_encode(g_path).c_str(), &raw_db) == SQLITE_OK, "raw sqlite3_open");
    char* err = nullptr;
    const char* sql =
        "INSERT INTO highlights (document_path, desc, text_annot, type, begin_x, begin_y, end_x, end_y, uuid, creation_time, modification_time) "
        "VALUES ('null_doc', NULL, NULL, NULL, 1.0, 2.0, 3.0, 4.0, NULL, NULL, NULL);"
        "INSERT INTO bookmarks (document_path, desc, offset_y, uuid, creation_time, modification_time) "
        "VALUES ('null_doc', NULL, 5.0, NULL, NULL, NULL);"
        "INSERT INTO marks (document_path, symbol, offset_y, uuid, creation_time, modification_time) "
        "VALUES ('null_doc', NULL, 6.0, NULL, NULL, NULL);";
    CHECK(sqlite3_exec(raw_db, sql, nullptr, nullptr, &err) == SQLITE_OK, "insert NULL rows");
    if (err) sqlite3_free(err);
    sqlite3_close(raw_db);

    DatabaseManager db;
    CHECK(db.open(l_path, g_path), "reopen DB for batch 4");
    std::vector<Highlight> hls;
    CHECK(db.select_highlight("null_doc", hls) && hls.size() == 1, "select_highlight with NULL columns");
    std::vector<BookMark> bms;
    CHECK(db.select_bookmark("null_doc", bms) && bms.size() == 1, "select_bookmark with NULL columns");
    std::vector<Mark> marks;
    CHECK(db.select_mark("null_doc", marks) && marks.size() == 1, "select_mark with NULL columns");

    // 2. find_regex_matches_in_stext_page with zero-length match regex must not crash/hang.
    fz_stext_char ch1{}, ch2{};
    ch1.c = 'b'; ch1.quad = {{0, 0}, {5, 0}, {0, 10}, {5, 10}};
    ch2.c = 'c'; ch2.quad = {{5, 0}, {10, 0}, {5, 10}, {10, 10}};
    std::vector<fz_stext_char*> fchars = {&ch1, &ch2};
    std::vector<std::pair<int, int>> match_ranges;
    std::vector<std::wstring> match_texts;
    find_regex_matches_in_stext_page(fchars, std::wregex(L"a*"), match_ranges, match_texts);

    // 3. strip_garbage_from_paper_name on empty / all-garbage strings must not read OOB.
    CHECK(strip_garbage_from_paper_name(L"").empty(), "strip_garbage_from_paper_name(L\"\") must be empty");
    CHECK(strip_garbage_from_paper_name(L"....").empty(), "strip_garbage_from_paper_name(L\"....\") must be empty");
}

static void test_batch5_bugs() {
    // 1. deserialize_string_array with truncated QByteArray claiming large size must not allocate/loop.
    QByteArray corrupt_bytes;
    {
        QDataStream ds(&corrupt_bytes, QIODevice::WriteOnly);
        ds << static_cast<int>(100000);
    }
    QStringList parsed = deserialize_string_array(corrupt_bytes);
    CHECK(parsed.isEmpty(), "deserialize_string_array on truncated stream must return empty list");

    // 2. Document::get_page_lines on unopened/invalid page must not read page_widths OOB.
    QTemporaryDir tmp;
    const std::wstring l_path = tmp.filePath("l5.db").toStdWString();
    const std::wstring g_path = tmp.filePath("g5.db").toStdWString();
    DatabaseManager db;
    CHECK(db.open(l_path, g_path), "DB open for batch 5");
    db.ensure_database_compatibility(l_path, g_path);
    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    {
        CachedChecksummer cs({});
        DocumentManager dm(ctx, &db, &cs);
        Document* doc = dm.get_document(L"nonexistent_batch5.pdf");
        std::vector<std::wstring> line_texts;
        auto lines = doc->get_page_lines(0, &line_texts);
        CHECK(lines.empty(), "get_page_lines on unopened doc must return empty safely");
    }

    // 3. to_lower must preserve non-ASCII wide characters instead of truncating via char.
    std::wstring non_ascii = L"ABC\u00e9";
    CHECK(to_lower(non_ascii) == L"abc\u00e9", "to_lower must preserve non-ASCII wide characters");

    // 4. ui_background_color must point to UI_BACKGROUND_COLOR, not STATUS_BAR_COLOR.
    extern float UI_BACKGROUND_COLOR[3];
    ConfigManager cm(Path(L""), Path(L""), {});
    Config* ui_bg = cm.get_mut_config_with_name(L"ui_background_color");
    CHECK(ui_bg != nullptr && ui_bg->value == UI_BACKGROUND_COLOR,
          "ui_background_color must point to UI_BACKGROUND_COLOR");

    // 5. open_document_with_file_name on missing file must return nullptr instead of aborting.
    fz_document* missing_doc = open_document_with_file_name(ctx, L"/nonexistent/path/to/missing.pdf");
    CHECK(missing_doc == nullptr, "open_document_with_file_name on missing file must return nullptr");

    fz_drop_context(ctx);
}

static void test_batch6_bugs() {
    // 1. is_string_numeric_float must validate str[0] and reject "-", ".5", "a123".
    CHECK(!is_string_numeric_float(L"a123"), "is_string_numeric_float must reject leading non-digit");
    CHECK(!is_string_numeric_float(L".5"), "is_string_numeric_float must reject leading dot");
    CHECK(!is_string_numeric_float(L"-"), "is_string_numeric_float must reject lone '-'");
    CHECK(is_string_numeric_float(L"-12.5"), "is_string_numeric_float must accept '-12.5'");

    // 2. lighten_color on black {0, 0, 0} must not divide by zero.
    float black[3] = { 0.0f, 0.0f, 0.0f };
    float lightened[3] = { -1.0f, -1.0f, -1.0f };
    lighten_color(black, lightened);
    CHECK(std::isfinite(lightened[0]) && std::isfinite(lightened[1]) && std::isfinite(lightened[2]),
          "lighten_color on black must produce finite RGB values");

    // 3. extract_paper_data_from_json_response must bounds-check [index] and handle array leaves.
    QJsonObject root_obj;
    QJsonArray arr;
    arr.append(QString("First"));
    root_obj.insert("items", arr);
    QStringList oob_res = extract_paper_data_from_json_response(QJsonValue(root_obj), { "items[99]" });
    CHECK(oob_res.isEmpty(), "extract_paper_data_from_json_response must return empty on OOB index");

    // 4. get_paper_name_from_reference_text must handle short/dotless strings without QString::left(-1).
    std::wstring ref_out = get_paper_name_from_reference_text(L".Short");
    CHECK(ref_out == L".Short", "get_paper_name_from_reference_text on '.Short' must return input unchanged");

    // 5. ConfigManager must populate default_value_string and not duplicate right_click_context_menu.
    extern bool SHOW_RIGHT_CLICK_CONTEXT_MENU;
    ConfigManager cm(Path(L""), Path(L""), {});
    Config* rc_cfg = cm.get_mut_config_with_name(L"right_click_context_menu");
    CHECK(rc_cfg != nullptr && rc_cfg->value == &SHOW_RIGHT_CLICK_CONTEXT_MENU,
          "right_click_context_menu must point to SHOW_RIGHT_CLICK_CONTEXT_MENU");
    CHECK(!rc_cfg->has_changed_from_default(),
          "Unmodified config must not report has_changed_from_default() == true");
}

static void test_cpu_hotspot_optimizations() {
    // 1. VulkanCanvas::findOverlayOpaqueBounds must handle empty, unaligned, and sparse overlays accurately.
    CHECK(VulkanCanvas::findOverlayOpaqueBounds(QImage()).isNull(),
          "findOverlayOpaqueBounds on null image must return null QRect");

    QImage img(11, 7, QImage::Format_RGBA8888_Premultiplied);
    img.fill(Qt::transparent);
    // Transparent pixel with non-zero RGB must still be treated as transparent.
    img.setPixelColor(1, 1, QColor(200, 100, 50, 0));
    CHECK(VulkanCanvas::findOverlayOpaqueBounds(img).isNull(),
          "findOverlayOpaqueBounds must ignore alpha==0 pixels");

    // Sparse asymmetric pattern crossing 64-bit word boundaries and odd tail width.
    img.setPixelColor(5, 1, QColor(255, 0, 0, 255));
    img.setPixelColor(3, 2, QColor(0, 255, 0, 128));
    img.setPixelColor(6, 3, QColor(0, 0, 255, 1));   // interior only -> still extends bottom if bottom-most
    img.setPixelColor(10, 4, QColor(255, 255, 255, 255)); // odd last column -> expands right
    img.setPixelColor(5, 5, QColor(10, 20, 30, 64)); // interior row below right-expansion
    QRect bounds = VulkanCanvas::findOverlayOpaqueBounds(img);
    CHECK(bounds == QRect(QPoint(3, 1), QPoint(10, 5)),
          "findOverlayOpaqueBounds must compute exact tight bounds across odd widths and interior rows");

    // 2. Document::query_highlight_indices_in_y_range across >2 blocks (80+ highlights), reversed bounds, long spans, and deletion.
    QTemporaryDir tmp;
    DatabaseManager db;
    db.open(tmp.filePath("hl_local.db").toStdWString(), tmp.filePath("hl_shared.db").toStdWString());
    db.create_tables();
    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    {
        CachedChecksummer cs({});
        DocumentManager dm(ctx, &db, &cs);
        Document* doc = dm.get_document(L"nonexistent_hl_index.pdf");
        for (int i = 0; i < 80; ++i) {
            float y0 = static_cast<float>(i * 20);
            float y1 = y0 + 10.0f;
            if (i % 2 == 1) {
                std::swap(y0, y1); // reversed drag
            }
            doc->add_highlight(L"h", {}, {0.0f, y0}, {10.0f, y1}, 'a');
        }
        // Add a tall multi-page spanning highlight covering y in [100, 1500].
        doc->add_highlight(L"tall", {}, {0.0f, 100.0f}, {10.0f, 1500.0f}, 'b');

        // Range [605, 635] hits highlights i=30 ([600,610]), i=31 ([620,630]), and tall highlight i=80.
        std::vector<int> hits = doc->query_highlight_indices_in_y_range(605.0f, 635.0f);
        CHECK(hits.size() == 3 && hits[0] == 30 && hits[1] == 31 && hits[2] == 80,
              "query_highlight_indices_in_y_range must return matching block + long-span highlights");

        // Deleting highlight 30 shifts 31 -> 30 and 80 -> 79 and must invalidate the y-index.
        doc->delete_highlight_with_index(30);
        std::vector<int> hits_after_del = doc->query_highlight_indices_in_y_range(605.0f, 635.0f);
        CHECK(hits_after_del.size() == 2 && hits_after_del[0] == 30 && hits_after_del[1] == 79,
              "query_highlight_indices_in_y_range must reflect highlight deletions");
    }
    fz_drop_context(ctx);

    // 3. CommandCompletionState must wake waiting threads via condition_variable without polling.
    {
        auto state = std::make_shared<CommandCompletionState>();
        std::thread notifier([state]() {
            state->finish(std::wstring(L"ok_result"));
        });
        std::unique_lock<std::mutex> lock(state->mtx);
        state->cv.wait(lock, [&]() { return state->is_done || state->cancelled; });
        CHECK(state->is_done && state->result == L"ok_result",
              "CommandCompletionState::finish must wake waiter with result");
        notifier.join();
    }
    {
        auto state = std::make_shared<CommandCompletionState>();
        std::thread canceller([state]() {
            state->cancel();
        });
        std::unique_lock<std::mutex> lock(state->mtx);
        state->cv.wait(lock, [&]() { return state->is_done || state->cancelled; });
        CHECK(state->cancelled && !state->is_done,
              "CommandCompletionState::cancel must wake waiter cleanly");
        canceller.join();
    }
}

static int collect_first_col_strings(void* out_set, int argc, char** argv, char** /*col_name*/) {
    if (argc > 0 && argv[0] && out_set) {
        static_cast<std::set<std::string>*>(out_set)->insert(argv[0]);
    }
    return 0;
}

static int collect_single_string(void* out_str, int argc, char** argv, char** /*col_name*/) {
    if (argc > 0 && argv[0] && out_str) {
        *static_cast<std::string*>(out_str) = argv[0];
    }
    return 0;
}

static void test_boost_fixes() {
    // 1. SQLite WAL mode, synchronous=NORMAL, and secondary indexes.
    {
        QTemporaryDir tmp;
        CHECK(tmp.isValid(), "Temporary directory for SQLite WAL/index test should be valid");
        const std::wstring l_path = tmp.filePath("wal_local.db").toStdWString();
        const std::wstring g_path = tmp.filePath("wal_shared.db").toStdWString();

        DatabaseManager db;
        CHECK(db.open(l_path, g_path), "DatabaseManager::open should succeed for WAL/index test");
        db.create_tables();

        std::string g_jmode, l_jmode, g_sync, l_sync;
        CHECK(db.get_pragma_value("journal_mode", g_jmode, false) && (g_jmode == "wal" || g_jmode == "WAL"),
              "global_db connection PRAGMA journal_mode must be WAL");
        CHECK(db.get_pragma_value("journal_mode", l_jmode, true) && (l_jmode == "wal" || l_jmode == "WAL"),
              "local_db connection PRAGMA journal_mode must be WAL");
        CHECK(db.get_pragma_value("synchronous", g_sync, false) && g_sync == "1",
              "global_db connection PRAGMA synchronous must be NORMAL (1)");
        CHECK(db.get_pragma_value("synchronous", l_sync, true) && l_sync == "1",
              "local_db connection PRAGMA synchronous must be NORMAL (1)");

        // Memory DB should not error and should stay in memory journal mode.
        {
            DatabaseManager mem_db;
            CHECK(mem_db.open(L":memory:", L":memory:"), "DatabaseManager::open(:memory:) should succeed");
            std::string mem_jmode;
            CHECK(mem_db.get_pragma_value("journal_mode", mem_jmode, false) && mem_jmode == "memory",
                  ":memory: DB journal_mode must remain 'memory'");
        }

        // Unopened DatabaseManager::create_tables() should be safe.
        {
            DatabaseManager unopened_db;
            unopened_db.create_tables();
        }

        auto verify_pragmas_and_indexes = [&](const std::wstring& db_path,
                                              const std::vector<std::string>& expected_indexes,
                                              const std::vector<std::pair<std::string, std::string>>& plan_checks,
                                              const char* label) {
            sqlite3* raw = nullptr;
            CHECK(sqlite3_open(utf8_encode(db_path).c_str(), &raw) == SQLITE_OK && raw != nullptr,
                  std::string("sqlite3_open for ") + label);
            if (!raw) return;

            std::string jmode;
            char* err = nullptr;
            int rc = sqlite3_exec(raw, "PRAGMA journal_mode;", collect_single_string, &jmode, &err);
            if (err) { sqlite3_free(err); err = nullptr; }
            CHECK(rc == SQLITE_OK && (jmode == "wal" || jmode == "WAL"),
                  std::string("PRAGMA journal_mode should be WAL for ") + label);

            std::set<std::string> indexes;
            rc = sqlite3_exec(raw, "SELECT name FROM sqlite_master WHERE type='index';",
                              collect_first_col_strings, &indexes, &err);
            if (err) { sqlite3_free(err); err = nullptr; }
            CHECK(rc == SQLITE_OK, std::string("sqlite_master index query should succeed for ") + label);
            for (const auto& idx_name : expected_indexes) {
                CHECK(indexes.find(idx_name) != indexes.end(),
                      std::string("Expected SQLite index missing: ") + idx_name);
            }

            for (const auto& [query_sql, expected_idx] : plan_checks) {
                std::set<std::string> plan_cols;
                std::string eqp = std::string("EXPLAIN QUERY PLAN ") + query_sql;
                auto eqp_cb = [](void* out_ptr, int argc, char** argv, char** /*col_name*/) -> int {
                    if (argc > 0 && argv[argc - 1] && out_ptr) {
                        static_cast<std::set<std::string>*>(out_ptr)->insert(argv[argc - 1]);
                    }
                    return 0;
                };
                rc = sqlite3_exec(raw, eqp.c_str(), eqp_cb, &plan_cols, &err);
                if (err) { sqlite3_free(err); err = nullptr; }
                bool used_index = false;
                for (const auto& detail : plan_cols) {
                    if (detail.find(expected_idx) != std::string::npos) {
                        used_index = true;
                    }
                }
                CHECK(rc == SQLITE_OK && used_index,
                      std::string("Query plan should use ") + expected_idx + " for " + label);
            }
            sqlite3_close(raw);
        };

        // Perform a write so WAL is materialized cleanly on disk.
        CHECK(db.insert_document_hash(L"/tmp/wal_doc.pdf", "wal_hash_1"),
              "insert_document_hash should succeed in WAL mode");
        CHECK(db.insert_highlight("wal_hash_1", L"wal hl", 1.0f, 2.0f, 3.0f, 4.0f, 'a', L"wal-hl-uuid"),
              "insert_highlight should succeed in WAL mode");

        verify_pragmas_and_indexes(g_path,
                                   {"idx_highlights_document_path", "idx_bookmarks_document_path", "idx_links_src_document"},
                                   {
                                       {"SELECT * FROM highlights WHERE document_path='wal_hash_1';", "idx_highlights_document_path"},
                                       {"SELECT * FROM bookmarks WHERE document_path='wal_hash_1';", "idx_bookmarks_document_path"},
                                       {"SELECT * FROM links WHERE src_document='wal_hash_1';", "idx_links_src_document"},
                                   },
                                   "global_db");
        verify_pragmas_and_indexes(l_path,
                                   {"idx_document_hash_hash"},
                                   {
                                       {"SELECT path FROM document_hash WHERE hash='wal_hash_1';", "idx_document_hash_hash"},
                                   },
                                   "local_db");

        // Pre-existing DB without secondary indexes should get them via ensure_database_compatibility.
        {
            const std::wstring legacy_l = tmp.filePath("legacy_l.db").toStdWString();
            const std::wstring legacy_g = tmp.filePath("legacy_g.db").toStdWString();
            sqlite3* lg = nullptr;
            CHECK(sqlite3_open(utf8_encode(legacy_g).c_str(), &lg) == SQLITE_OK, "open legacy global db");
            if (lg) {
                char* err = nullptr;
                sqlite3_exec(lg,
                             "CREATE TABLE highlights (id INTEGER PRIMARY KEY AUTOINCREMENT, document_path TEXT, desc TEXT, text_annot TEXT, type char, creation_time timestamp, modification_time timestamp, uuid TEXT, begin_x real, begin_y real, end_x real, end_y real);",
                             nullptr, nullptr, &err);
                if (err) sqlite3_free(err);
                sqlite3_close(lg);
            }
            DatabaseManager legacy_db;
            CHECK(legacy_db.open(legacy_l, legacy_g), "open legacy DB via DatabaseManager");
            legacy_db.ensure_database_compatibility(legacy_l, legacy_g);
            verify_pragmas_and_indexes(legacy_g,
                                       {"idx_highlights_document_path", "idx_bookmarks_document_path", "idx_links_src_document"},
                                       {},
                                       "legacy_global_db");
        }
    }

    // 2. InputParseTreeNode zero-initialization and is_same safety.
    {
        // Placement new over 0xAA-poisoned buffer defeats -ftrivial-auto-var-init=zero.
        alignas(InputParseTreeNode) unsigned char raw_buf_a[sizeof(InputParseTreeNode)];
        alignas(InputParseTreeNode) unsigned char raw_buf_b[sizeof(InputParseTreeNode)];
        std::memset(raw_buf_a, 0xAA, sizeof(raw_buf_a));
        std::memset(raw_buf_b, 0x55, sizeof(raw_buf_b));
        InputParseTreeNode* placed_a = new (raw_buf_a) InputParseTreeNode();
        InputParseTreeNode* placed_b = new (raw_buf_b) InputParseTreeNode();
        CHECK(placed_a->command == 0 && placed_a->defining_file_line == 0,
              "Placement-new InputParseTreeNode must initialize command and defining_file_line to 0");
        CHECK(!placed_a->shift_modifier && !placed_a->control_modifier && !placed_a->alt_modifier &&
              !placed_a->command_modifier && !placed_a->requires_text && !placed_a->requires_symbol &&
              !placed_a->is_root && !placed_a->is_final,
              "Placement-new InputParseTreeNode must initialize all boolean flags to false");
        CHECK(placed_a->is_same(placed_b), "Placement-new InputParseTreeNodes must compare equal deterministically");
        placed_a->~InputParseTreeNode();
        placed_b->~InputParseTreeNode();

        InputParseTreeNode sym_node = parse_token(L"sym");
        InputParseTreeNode txt_node = parse_token(L"txt");
        InputParseTreeNode empty_node = parse_token(L"");
        InputParseTreeNode unknown_node = parse_token(L"unknown_key_xyz");
        CHECK(sym_node.command == 0 && sym_node.defining_file_line == 0,
              "parse_token(\"sym\") must leave command/defining_file_line initialized");
        CHECK(txt_node.command == 0 && txt_node.defining_file_line == 0,
              "parse_token(\"txt\") must leave command/defining_file_line initialized");
        CHECK(empty_node.command == 0 && empty_node.defining_file_line == 0,
              "parse_token(\"\") must leave command/defining_file_line initialized");
        CHECK(unknown_node.command == 0 && unknown_node.defining_file_line == 0,
              "parse_token(\"unknown_key_xyz\") must leave command/defining_file_line initialized to 0");
        CHECK(!sym_node.is_same(&txt_node), "sym and txt nodes must not compare equal");
        CHECK(!sym_node.is_same(nullptr), "InputParseTreeNode::is_same(nullptr) must return false");

        QTemporaryDir tmp;
        QString keys_file = tmp.filePath("test_keys.config");
        {
            QFile kf(keys_file);
            CHECK(kf.open(QIODevice::WriteOnly), "open test_keys.config");
            kf.write("goto_mark <C-g>sym\n");
            kf.write("search <C-g>txt\n");
            kf.write("goto_beginning gg\n");
            kf.write("next_page >\n");
        }
        ConfigManager cm(Path(L""), Path(L""), {});
        CommandManager cmd_mgr(&cm);
        InputHandler ih(Path(keys_file.toStdWString()), {}, &cmd_mgr);
        auto mappings = ih.get_command_key_mappings();
        CHECK(mappings.find("goto_beginning") != mappings.end(),
              "InputHandler should parse keybindings with sym/txt sibling nodes cleanly");
        CHECK(mappings.find("next_page") != mappings.end(),
              "InputHandler should parse unmatched '>' keybinding safely");
        CHECK(ih.is_on_final_or_root_node(), "Initial InputHandler node should be root");
    }

    // 3. ConfigManager null-safety, iswspace safety, and thread-safe snapshot/accessors.
    {
        extern float BACKGROUND_COLOR[3];
        extern int FONT_SIZE;
        extern UIRect PORTRAIT_BACK_UI_RECT;
        extern int MAIN_WINDOW_SIZE[2];

        QTemporaryDir tmp;
        ConfigManager cm(Path(L""), Path(L""), {});
        CHECK(cm.get_config<int>(L"nonexistent_config_key_xyz") == nullptr,
              "ConfigManager::get_config on unknown key must return nullptr instead of dereferencing null");

        cm.deserialize_config("epub_css", L"   ");
        CHECK(get_epub_css_snapshot().empty(),
              "Whitespace-only epub_css config should deserialize safely to empty string");

        CHECK(cm.deserialize_config("background_color", L"  #112233"),
              "background_color '#112233' should deserialize and report changed");
        CHECK(std::abs(BACKGROUND_COLOR[0] - (17.0f / 255.0f)) < 1e-4f &&
              std::abs(BACKGROUND_COLOR[1] - (34.0f / 255.0f)) < 1e-4f &&
              std::abs(BACKGROUND_COLOR[2] - (51.0f / 255.0f)) < 1e-4f,
              "background_color '#112233' must decode RGB components accurately");

        CHECK(cm.deserialize_config("background_color", L"\u2003 0.1 0.2 0.3"),
              "Non-ASCII whitespace prefix in deserialize_config should be skipped cleanly by iswspace");
        CHECK(std::abs(BACKGROUND_COLOR[0] - 0.1f) < 1e-4f &&
              std::abs(BACKGROUND_COLOR[1] - 0.2f) < 1e-4f &&
              std::abs(BACKGROUND_COLOR[2] - 0.3f) < 1e-4f,
              "Non-ASCII whitespace-prefixed color should decode 0.1 0.2 0.3");

        CHECK(!cm.deserialize_config("background_color", L"invalid_color_value"),
              "Invalid color parse must return false");
        CHECK(std::abs(BACKGROUND_COLOR[0] - 0.1f) < 1e-4f &&
              std::abs(BACKGROUND_COLOR[1] - 0.2f) < 1e-4f &&
              std::abs(BACKGROUND_COLOR[2] - 0.3f) < 1e-4f,
              "Failed color parse must preserve previous BACKGROUND_COLOR");

        // Parse failures in generic, rect, and ivec2 deserializers must preserve previous values.
        const int prev_font = FONT_SIZE;
        CHECK(!cm.deserialize_config("font_size", L"not_an_int") && FONT_SIZE == prev_font,
              "Invalid int config must preserve previous value");
        const UIRect prev_rect = PORTRAIT_BACK_UI_RECT;
        CHECK(!cm.deserialize_config("portrait_back_ui_rect", L"1 0.5") &&
              PORTRAIT_BACK_UI_RECT.left == prev_rect.left &&
              PORTRAIT_BACK_UI_RECT.bottom == prev_rect.bottom,
              "Truncated rect config must preserve previous value");
        const int prev_win_w = MAIN_WINDOW_SIZE[0];
        const int prev_win_h = MAIN_WINDOW_SIZE[1];
        CHECK(!cm.deserialize_config("main_window_size", L"800") &&
              MAIN_WINDOW_SIZE[0] == prev_win_w && MAIN_WINDOW_SIZE[1] == prev_win_h,
              "Truncated ivec2 config must preserve previous value");

        set_epub_dimensions_thread_safe(512.0f, 768.0f);
        float w = 0.0f, h = 0.0f, fs = 0.0f;
        std::wstring css;
        get_epub_layout_params_snapshot(&w, &h, &fs, &css);
        CHECK(std::abs(w - 512.0f) < 1e-4f && std::abs(h - 768.0f) < 1e-4f,
              "get_epub_layout_params_snapshot must reflect set_epub_dimensions_thread_safe");

        QString cfg_a = tmp.filePath("reload_a.config");
        QString cfg_b = tmp.filePath("reload_b.config");
        {
            QFile fa(cfg_a);
            CHECK(fa.open(QIODevice::WriteOnly), "open reload_a.config");
            fa.write("super_fast_search 1\nepub_css body { color: black; }\n");
        }
        {
            QFile fb(cfg_b);
            CHECK(fb.open(QIODevice::WriteOnly), "open reload_b.config");
            fb.write("super_fast_search 0\nepub_css p { margin: 2px; }\n");
        }

        std::atomic<bool> stop{false};
        std::atomic<bool> saw_invalid_css{false};
        std::atomic<bool> copy_missing{false};
        std::thread reader([&]() {
            while (!stop.load(std::memory_order_acquire)) {
                BackgroundConfigSnapshot snap = get_background_config_snapshot();
                std::wstring cur_css = get_epub_css_snapshot();
                (void)get_super_fast_search_snapshot();
                auto copy_sfs = cm.get_config_value_copy<bool>(L"super_fast_search");
                if (!copy_sfs.has_value()) {
                    copy_missing.store(true, std::memory_order_release);
                }
                auto check_valid = [](const std::wstring& s) {
                    return s.empty() ||
                           s == L"body { color: black; }" ||
                           s == L"p { margin: 2px; }";
                };
                if (!check_valid(snap.epub_css) || !check_valid(cur_css)) {
                    saw_invalid_css.store(true, std::memory_order_release);
                }
            }
        });

        for (int i = 0; i < 60; ++i) {
            std::vector<std::string> changed;
            cm.deserialize_file(&changed, (i % 2 == 0 ? cfg_a : cfg_b).toStdWString(), true);
        }
        for (int i = 0; i < 20; ++i) {
            std::vector<std::string> changed;
            cm.deserialize(&changed,
                           Path((i % 2 == 0 ? cfg_a : cfg_b).toStdWString()),
                           Path(L""),
                           {});
        }
        stop.store(true, std::memory_order_release);
        reader.join();

        CHECK(!copy_missing.load(),
              "get_config_value_copy must consistently find super_fast_search during concurrent reloads");
        CHECK(!saw_invalid_css.load(),
              "Concurrent ConfigManager reload and snapshot reads must never observe torn EPUB_CSS");
        CHECK(get_epub_css_snapshot() == L"p { margin: 2px; }",
              "Final EPUB_CSS snapshot should match last reloaded config");
        CHECK(!get_super_fast_search_snapshot(),
              "Final SUPER_FAST_SEARCH snapshot should match last reloaded config");
    }

    // 4. Non-ASCII wchar_t search safety (no <cctype> UB on wide characters).
    {
        std::wstring text = L"caf\u00e9 \u2603 \u0410\u0430 ABC";
        std::vector<int> pages = {0};

        auto res_non_ascii = search_text_with_index(text, pages, L"caf\u00e9",
                                                    SearchCaseSensitivity::CaseInsensitive, 0, 0, 0);
        CHECK(res_non_ascii.size() == 1 && res_non_ascii[0].begin_index_in_page == 0,
              "search_text_with_index CaseInsensitive must handle non-ASCII wchar_t safely");

        auto res_symbol = search_text_with_index(text, pages, L"\u2603",
                                                 SearchCaseSensitivity::CaseInsensitive, 0, 0, 0);
        CHECK(res_symbol.size() == 1,
              "search_text_with_index CaseInsensitive must handle >255 Unicode chars safely");

        auto res_ascii = search_text_with_index(text, pages, L"abc",
                                                SearchCaseSensitivity::CaseInsensitive, 0, 0, 0);
        CHECK(res_ascii.size() == 1,
              "search_text_with_index CaseInsensitive must match ASCII amid non-ASCII text");

        auto res_case_sens = search_text_with_index(text, pages, L"abc",
                                                    SearchCaseSensitivity::CaseSensitive, 0, 0, 0);
        CHECK(res_case_sens.empty(),
              "search_text_with_index CaseSensitive must not match differently-cased ASCII");
    }

    // 5. truncate_string, parse_command_string, and is_text_refernce_rather_than_paper_name guards.
    {
        CHECK(truncate_string(L"abcdef", 0).empty(),
              "truncate_string with size=0 must return empty string safely");
        CHECK(truncate_string(L"abcdef", -5).empty(),
              "truncate_string with negative size must return empty string safely");
        CHECK(truncate_string(L"abcdef", 2).size() <= 2,
              "truncate_string with size=2 must not exceed requested size or throw");
        CHECK(truncate_string(L"abcdef", 5) == L"ab...",
              "truncate_string with size=5 must truncate with ellipsis");
        CHECK(truncate_string(L"abc", 5) == L"abc",
              "truncate_string shorter than limit must return input unchanged");

        std::string cmd_name;
        std::wstring cmd_data;
        parse_command_string(L"cmd(arg)", cmd_name, cmd_data);
        CHECK(cmd_name == "cmd" && cmd_data == L"arg",
              "parse_command_string should parse valid command(arg)");

        parse_command_string(L"foo)", cmd_name, cmd_data);
        CHECK(cmd_name == "foo)" && cmd_data.empty(),
              "parse_command_string must not treat missing '(' as npos < rindex");

        parse_command_string(L")(", cmd_name, cmd_data);
        CHECK(cmd_name == ")(" && cmd_data.empty(),
              "parse_command_string must handle reversed parens safely");

        parse_command_string(L"plain", cmd_name, cmd_data);
        CHECK(cmd_name == "plain" && cmd_data.empty(),
              "parse_command_string should handle command without parens");

        CHECK(!is_text_refernce_rather_than_paper_name(L""),
              "is_text_refernce_rather_than_paper_name(L\"\") must return false without OOB .back()");
        CHECK(!is_text_refernce_rather_than_paper_name(L"...."),
              "is_text_refernce_rather_than_paper_name(L\"....\") must return false without OOB .back()");
        CHECK(is_text_refernce_rather_than_paper_name(L"Smith et al. 2020"),
              "is_text_refernce_rather_than_paper_name should detect reference string");
    }
}

static void test_new_features_m1_m6() {
    QTemporaryDir tmp;
    CHECK(tmp.isValid(), "Temporary directory for M1-M6 tests should be valid");

    // 1. M1: Database migration v2 -> v3 preserves existing data and visual overrides survive update_book.
    {
        const std::wstring local_path = tmp.filePath("v2_local.db").toStdWString();
        const std::wstring global_path = tmp.filePath("v2_shared.db").toStdWString();

        sqlite3* raw_local = nullptr;
        CHECK(sqlite3_open(tmp.filePath("v2_local.db").toUtf8().constData(), &raw_local) == SQLITE_OK,
              "Create raw v2 local.db");
        sqlite3_exec(raw_local, "CREATE TABLE document_hash (path TEXT PRIMARY KEY, hash TEXT);", nullptr, nullptr, nullptr);
        sqlite3_close(raw_local);

        sqlite3* raw_global = nullptr;
        CHECK(sqlite3_open(tmp.filePath("v2_shared.db").toUtf8().constData(), &raw_global) == SQLITE_OK,
              "Create raw v2 shared.db");
        const char* v2_schema =
            "CREATE TABLE opened_books (id INTEGER PRIMARY KEY AUTOINCREMENT, path TEXT UNIQUE, zoom_level REAL, offset_x REAL, offset_y REAL, last_access_time TEXT, document_name TEXT);"
            "CREATE TABLE marks (id INTEGER PRIMARY KEY AUTOINCREMENT, document_path TEXT, symbol CHAR(1), offset_y REAL, modification_time TEXT, uuid TEXT);"
            "CREATE TABLE bookmarks (id INTEGER PRIMARY KEY AUTOINCREMENT, document_path TEXT, desc TEXT, offset_y REAL, modification_time TEXT, uuid TEXT, begin_x REAL, begin_y REAL, end_x REAL, end_y REAL, color_r REAL, color_g REAL, color_b REAL, font_size REAL, font_face TEXT);"
            "CREATE TABLE highlights (id INTEGER PRIMARY KEY AUTOINCREMENT, document_path TEXT, desc TEXT, type CHAR(1), offset_y REAL, begin_x REAL, begin_y REAL, end_x REAL, end_y REAL, modification_time TEXT, uuid TEXT, text_annot TEXT);"
            "CREATE TABLE links (id INTEGER PRIMARY KEY AUTOINCREMENT, src_document TEXT, dst_document TEXT, src_offset_y REAL, dst_offset_x REAL, dst_offset_y REAL, dst_zoom_level REAL, modification_time TEXT, uuid TEXT, src_offset_x REAL);"
            "INSERT INTO opened_books (path, zoom_level, offset_x, offset_y, last_access_time, document_name) VALUES ('hash_v2', 1.25, 10.0, 20.0, '2026-01-01', 'paper.pdf');"
            "PRAGMA user_version = 2;";
        CHECK(sqlite3_exec(raw_global, v2_schema, nullptr, nullptr, nullptr) == SQLITE_OK,
              "Populate v2 schema and user_version = 2");
        sqlite3_close(raw_global);

        DatabaseManager db;
        CHECK(db.open(local_path, global_path), "DatabaseManager::open v2 db");
        db.ensure_database_compatibility(local_path, global_path);
        db.ensure_schema_compatibility();
        CHECK(db.get_version() == 3, "Database must migrate from v2 to v3");

        DocumentVisualOverrides ov;
        ov.color_mode = "custom";
        ov.two_page_mode = true;
        ov.rotation_index = 2;
        CHECK(db.update_book_visual_overrides("hash_v2", ov), "update_book_visual_overrides should succeed");

        // Regular periodic update_book must preserve visual override columns cleanly.
        CHECK(db.update_book("hash_v2", 2.0f, 55.0f, 75.0f), "update_book should succeed");

        DocumentVisualOverrides loaded;
        CHECK(db.select_book_visual_overrides("hash_v2", loaded),
              "select_book_visual_overrides should succeed");
        CHECK(loaded.color_mode == std::optional<std::string>("custom"),
              "color_mode override must survive update_book");
        CHECK(loaded.two_page_mode == std::optional<bool>(true),
              "two_page_mode override must survive update_book");
        CHECK(loaded.rotation_index == std::optional<int>(2),
              "rotation_index override must survive update_book");

        CHECK(db.clear_book_visual_overrides("hash_v2"), "clear_book_visual_overrides should succeed");
        DocumentVisualOverrides cleared;
        bool had_cleared = db.select_book_visual_overrides("hash_v2", cleared);
        CHECK(had_cleared && !cleared.color_mode.has_value() &&
              !cleared.two_page_mode.has_value() && !cleared.rotation_index.has_value(),
              "clear_book_visual_overrides must reset override columns to NULL");
    }

    // 2. M1: DOI / arXiv citation identifier extraction and BibTeX serialization.
    {
        ExtractedCitation cit = extract_citation_identifiers(
            L"Proceedings Example\nDOI: https://doi.org/10.1145/3290605.3300233.\nPreprint at arXiv:2301.07041v2.");
        CHECK(cit.doi == "10.1145/3290605.3300233", "DOI extraction should strip trailing punctuation");
        CHECK(cit.arxiv_id == "2301.07041v2", "arXiv identifier extraction should preserve version");

        cit.title = L"Research Viewer Architecture";
        cit.author = L"Ada Lovelace";
        cit.year = "2026";
        std::wstring bib = format_bibtex_entry(cit, L"fallback.pdf");
        CHECK(bib.find(L"@article{") != std::wstring::npos, "BibTeX entry should start with @article");
        CHECK(bib.find(L"doi = {10.1145/3290605.3300233}") != std::wstring::npos, "BibTeX should include DOI");
        CHECK(bib.find(L"eprint = {2301.07041v2}") != std::wstring::npos, "BibTeX should include arXiv eprint");
        CHECK(bib.find(L"title = {Research Viewer Architecture}") != std::wstring::npos, "BibTeX should include title");
    }

    // 3. M1/M2/M6: Document Markdown export, column detection, UUID bookmark lookup.
    {
        const std::wstring l_path = tmp.filePath("feat_l.db").toStdWString();
        const std::wstring g_path = tmp.filePath("feat_g.db").toStdWString();
        DatabaseManager db;
        CHECK(db.open(l_path, g_path), "DB open for M1-M6 Document tests");
        db.ensure_database_compatibility(l_path, g_path);
        fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
        CHECK(ctx != nullptr, "fz_new_context for feature tests");
        fz_register_document_handlers(ctx);
        {
            CachedChecksummer checksummer({});
            DocumentManager dm(ctx, &db, &checksummer);
            Document* d = dm.get_document(L"nonexistent_md_doc.pdf");
            std::string hl_uuid = d->add_highlight(L"Important theorem statement", {}, {10.0f, 50.0f}, {90.0f, 65.0f}, 'a');
            d->update_highlight_add_text_annotation(hl_uuid, L"Check proof step");
            std::string bm_uuid = d->add_bookmark(L"Key section note", 120.0f);
            CHECK(d->find_bookmark_index_with_uuid(bm_uuid) == 0,
                  "find_bookmark_index_with_uuid should locate inserted bookmark");

            std::wstring md = d->export_annotations_markdown();
            CHECK(md.find(L"Important theorem statement") != std::wstring::npos,
                  "Markdown export should include highlight snippet");
            CHECK(md.find(L"Check proof step") != std::wstring::npos,
                  "Markdown export should include highlight note");
            CHECK(md.find(L"Key section note") != std::wstring::npos,
                  "Markdown export should include bookmark description");

            DocumentView view(&db, &dm, &checksummer);
            view.toggle_column_reading_mode();
            CHECK(view.is_column_reading_mode(), "toggle_column_reading_mode should enable column mode");
            view.next_column();
            view.prev_column();
            view.fit_to_column(0, 0, true);
            CHECK(std::isfinite(view.get_zoom_level()) && std::isfinite(view.get_offset_x()) && std::isfinite(view.get_offset_y()),
                  "Column navigation on empty/unopened doc must remain finite");

            // Check multi-column detection on tutorial.pdf if present in build resources or repo root.
            std::wstring tutorial_path;
            for (const QString& candidate : {QString("resources/tutorial.pdf"), QString("tutorial.pdf"), QString("../../tutorial.pdf")}) {
                if (QFile::exists(candidate)) {
                    tutorial_path = QFileInfo(candidate).absoluteFilePath().toStdWString();
                    break;
                }
            }
            if (!tutorial_path.empty()) {
                Document* tut = dm.get_document(tutorial_path);
                CHECK(tut->open(true), "tutorial.pdf should open synchronously for column test");
                auto cols = tut->get_page_columns(0);
                CHECK(!cols.empty() && cols[0].x1 > cols[0].x0,
                      "Document::get_page_columns(0) on tutorial.pdf should return non-empty valid ColumnSpan");
                view.open_document(tutorial_path);
                view.on_view_size_change(1000, 800);
                view.fit_to_column(0, 0, true);
                CHECK(view.get_zoom_level() > 0.0f && std::isfinite(view.get_offset_x()),
                      "fit_to_column on tutorial.pdf must compute valid zoom and x offset");
            }
        }
        fz_drop_context(ctx);
    }

    // 4. M3: CLI parser accepts --get-state option cleanly.
    {
        std::unique_ptr<QCommandLineParser> parser(get_command_line_parser());
        CHECK(parser->parse({"sioyek", "--get-state"}),
              "Command line parser should accept --get-state");
        CHECK(parser->isSet("get-state"),
              "Command line parser should mark get-state as set");
    }

    // 5. M1-M6 CommandManager registrations exist.
    {
        ConfigManager cm(Path(L""), Path(L""), {});
        CommandManager cmds(&cm);
        const char* expected_cmds[] = {
            "export_markdown_notes",
            "copy_markdown_notes",
            "copy_bibtex",
            "open_detected_doi",
            "clear_document_visual_overrides",
            "toggle_column_mode",
            "next_column",
            "prev_column",
            "fit_to_column_width",
            "split_vertical",
            "split_horizontal",
            "close_split",
            "switch_split_pane",
            "toggle_split_sync",
            "swap_split_panes",
            "toggle_thumbnail_grid",
            "toggle_annotation_drawer",
            "toggle_command_hints"
        };
        for (const char* cname : expected_cmds) {
            CHECK(cmds.get_command_with_name(nullptr, cname) != nullptr,
                  (std::string("Command should be registered: ") + cname).c_str());
        }

        // Verify shipped default keys.config parses cleanly and registers the new default shortcuts.
        std::wstring default_keys_path;
        for (const QString& candidate : {QString("resources/keys.config"), QString("pdf_viewer/keys.config"), QString("../../pdf_viewer/keys.config")}) {
            if (QFile::exists(candidate)) {
                default_keys_path = QFileInfo(candidate).absoluteFilePath().toStdWString();
                break;
            }
        }
        CHECK(!default_keys_path.empty(), "Default keys.config should be locatable for keybinding verification");
        if (!default_keys_path.empty()) {
            InputHandler default_ih(Path(default_keys_path), {}, &cmds);
            auto default_map = default_ih.get_command_key_mappings();
            CHECK(default_map.find("split_vertical") != default_map.end(), "keys.config must bind split_vertical");
            CHECK(default_map.find("toggle_column_mode") != default_map.end(), "keys.config must bind toggle_column_mode");
            CHECK(default_map.find("toggle_thumbnail_grid") != default_map.end(), "keys.config must bind toggle_thumbnail_grid");
            CHECK(default_map.find("toggle_annotation_drawer") != default_map.end(), "keys.config must bind toggle_annotation_drawer");
            CHECK(default_map.find("copy_markdown_notes") != default_map.end(), "keys.config must bind copy_markdown_notes");
            CHECK(default_map.find("copy_bibtex") != default_map.end(), "keys.config must bind copy_bibtex");

            // Verify which-key prefix tree entries on 'w' and 'g' prefixes.
            int num_rep = 0;
            QKeyEvent w_press(QEvent::KeyPress, Qt::Key_W, Qt::NoModifier, "w");
            auto cmd_w1 = default_ih.handle_key(nullptr, &w_press, false, false, false, false, &num_rep);
            CHECK(cmd_w1 == nullptr && !default_ih.is_on_final_or_root_node(),
                  "Pressing 'w' prefix should stay in intermediate node");
            CHECK(default_ih.get_current_prefix_string() == "w",
                  "Current prefix string after pressing 'w' must be 'w'");
            auto w_entries = default_ih.get_which_key_entries();
            CHECK(w_entries.size() == 6, "w prefix should list all 6 split commands");
            bool found_w_switch = false;
            for (const auto& we : w_entries) {
                if (we.key == "w" && we.command_name == "switch_split_pane" && !we.description.empty() && !we.is_group) {
                    found_w_switch = true;
                }
            }
            CHECK(found_w_switch, "Which-key entries under 'w' must include 'w' -> switch_split_pane with description");

            QKeyEvent w_press2(QEvent::KeyPress, Qt::Key_W, Qt::NoModifier, "w");
            auto cmd_w2 = default_ih.handle_key(nullptr, &w_press2, false, false, false, false, &num_rep);
            CHECK(cmd_w2 != nullptr && cmd_w2->get_name() == "switch_split_pane",
                  "Pressing 'ww' must dispatch switch_split_pane");
            CHECK(default_ih.is_on_final_or_root_node() && default_ih.get_current_prefix_string().empty(),
                  "Completing 'ww' must reset prefix sequence");

            QKeyEvent g_press(QEvent::KeyPress, Qt::Key_G, Qt::NoModifier, "g");
            (void)default_ih.handle_key(nullptr, &g_press, false, false, false, false, &num_rep);
            auto g_entries = default_ih.get_which_key_entries();
            bool found_gn_group = false;
            for (const auto& ge : g_entries) {
                if (ge.key == "n" && ge.is_group && ge.group_count >= 1) {
                    found_gn_group = true;
                }
            }
            CHECK(found_gn_group, "Which-key entries under 'g' must show 'n' as nested +prefix group");
            default_ih.reset_prefix();
            CHECK(default_ih.is_on_final_or_root_node() && default_ih.get_current_prefix_string().empty(),
                  "reset_prefix must return InputHandler to root");
        }
    }

    // 6. M6: AnnotationDrawerFilterModel category + text filtering.
    {
        QStandardItemModel model;
        auto add_row = [&](bool is_hl, char type_char, const QString& text) {
            QStandardItem* it = new QStandardItem(text);
            it->setData(is_hl, AnnotationDrawerWidget::RoleIsHighlight);
            it->setData(static_cast<int>(type_char), AnnotationDrawerWidget::RoleTypeChar);
            model.appendRow(it);
        };
        add_row(true, 'a', "p.1 [a] Vulkan render graph");
        add_row(true, 'b', "p.2 [b] Memory allocator details");
        add_row(false, 0, "p.3 [BM] Vulkan conclusion bookmark");

        AnnotationDrawerFilterModel filter(false);
        filter.setSourceModel(&model);
        CHECK(filter.rowCount() == 3, "CategoryAll with empty text should show 3 rows");

        filter.set_category_filter(AnnotationDrawerFilterModel::CategoryHighlightsOnly);
        CHECK(filter.rowCount() == 2, "CategoryHighlightsOnly should exclude bookmarks");

        filter.set_category_filter(AnnotationDrawerFilterModel::CategoryBookmarksOnly);
        CHECK(filter.rowCount() == 1, "CategoryBookmarksOnly should show only bookmarks");

        filter.set_category_filter(AnnotationDrawerFilterModel::CategoryHighlightType, 'b');
        CHECK(filter.rowCount() == 1, "CategoryHighlightType 'b' should show only type b");

        filter.set_category_filter(AnnotationDrawerFilterModel::CategoryAll);
        filter.setFilterCustom("Vulkan");
        CHECK(filter.rowCount() == 2, "Combined text filter 'Vulkan' should match highlight + bookmark");
    }

    // 7. Segmented statusbar height and snapshot equality invariants.
    {
        CHECK(get_status_bar_height() >= 24, "Default status bar height should fit lualine segments cleanly");
        StatusBarSnapshot s1;
        s1.has_document = true;
        s1.current_page = 3;
        s1.num_pages = 12;
        s1.zoom_percent = 125;
        s1.split_active = true;
        s1.split_pane_num = 1;
        s1.time_text = "23:45";
        s1.num_highlights = 4;
        s1.num_bookmarks = 2;
        s1.num_portals = 1;
        StatusBarSnapshot s2 = s1;
        CHECK(s1 == s2, "StatusBarSnapshot equality should skip redundant redraws");
        s2.split_sync = true;
        CHECK(!(s1 == s2), "StatusBarSnapshot equality must detect split_sync transitions");
        s2 = s1;
        s2.time_text = "23:46";
        CHECK(!(s1 == s2), "StatusBarSnapshot equality must detect clock minute transitions");
        s2 = s1;
        s2.visual_mode = true;
        s2.visual_kind = 1;
        CHECK(!(s1 == s2), "StatusBarSnapshot equality must detect VISUAL/V-WORD mode transitions");
        s2 = s1;
        s2.pending_keys = "g";
        s2.pending_input = true;
        CHECK(!(s1 == s2), "StatusBarSnapshot equality must detect pending prefix key transitions");

        CHECK(StatusBarAction::Mode != StatusBarAction::PageNumber
              && StatusBarAction::Highlights != StatusBarAction::Bookmarks
              && StatusBarAction::SplitPane != StatusBarAction::History,
              "Clickable StatusBarAction enum variants must remain distinct");
    }
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);

    test_database_bugs();
    test_book_bugs();
    test_document_bugs();
    test_document_view_bugs();
    test_utils_bugs();
    test_config_and_input_bugs();
    test_batch3_bugs();
    test_batch4_bugs();
    test_batch5_bugs();
    test_batch6_bugs();
    test_cpu_hotspot_optimizations();
    test_boost_fixes();
    test_new_features_m1_m6();

    if (failures > 0) {
        if (std::fwide(stderr, 0) > 0) {
            std::wcerr << failures << L" regression check(s) FAILED\n";
        } else {
            std::cerr << failures << " regression check(s) FAILED\n";
        }
        return 1;
    }
    if (std::fwide(stdout, 0) > 0) {
        std::wcout << L"PASS: all bug regression checks passed\n";
    } else {
        std::cout << "PASS: all bug regression checks passed\n";
    }
    return 0;
}
