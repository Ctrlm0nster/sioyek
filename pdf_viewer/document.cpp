#include "document.h"
#include <algorithm>
#include <cctype>
#include <iostream>
#include <thread>
#include <cmath>
#include "coordinates.h"
#include <qfileinfo.h>
#include <qdatetime.h>
#include <QMetaObject>
#include <map>
#include <memory>
#include <pthread.h>
#include <regex>
#include <qcryptographichash.h>
#include <qjsondocument.h>
#include "path.h"
#include <qjsonarray.h>
#include <qjsonobject.h>

#include <mupdf/pdf.h>

#include "checksum.h"
#include "database.h"
#include "utf8/checked.h"
#include "utils.h"

namespace {

// Keep MuPDF fz_try/fz_catch blocks isolated in POD-only helpers so longjmp
// cannot bypass C++ destructors and all modified locals use fz_var().

void try_drop_document(fz_context* ctx, fz_document* doc) {
    if (!doc) return;
    fz_try(ctx) {
        fz_drop_document(ctx, doc);
    }
    fz_catch(ctx) {
    }
}

void try_drop_page(fz_context* ctx, fz_page* page) {
    if (!page) return;
    fz_try(ctx) {
        fz_drop_page(ctx, page);
    }
    fz_catch(ctx) {
    }
}

int try_authenticate_password(fz_context* ctx, fz_document* doc, const char* password) {
    if (!doc || !password) return 0;
    int res = 0;
    fz_var(res);
    fz_try(ctx) {
        res = fz_authenticate_password(ctx, doc, password);
    }
    fz_catch(ctx) {
        res = 0;
    }
    return res;
}

bool try_resolve_link(fz_context* ctx, fz_document* doc, const char* uri, fz_location* out_loc) {
    if (!doc || !uri) return false;
    fz_location loc = { 0, 0 };
    bool ok = false;
    fz_var(loc);
    fz_var(ok);
    fz_try(ctx) {
        float xp = 0.0f;
        float yp = 0.0f;
        loc = fz_resolve_link(ctx, doc, uri, &xp, &yp);
        ok = true;
    }
    fz_catch(ctx) {
        ok = false;
    }
    if (ok && out_loc) {
        *out_loc = loc;
    }
    return ok;
}

bool try_read_page_dims_and_label(
    fz_context* ctx,
    fz_document* doc,
    int page_index,
    PagelessDocumentRect* out_rect,
    char* label_buf,
    int label_buf_size)
{
    if (!doc || page_index < 0) return false;
    if (label_buf && label_buf_size > 0) {
        label_buf[0] = '\0';
    }
    fz_page* page = nullptr;
    PagelessDocumentRect rect{};
    bool ok = false;
    fz_var(page);
    fz_var(rect);
    fz_var(ok);
    fz_try(ctx) {
        page = fz_load_page(ctx, doc, page_index);
        if (label_buf && label_buf_size > 0) {
            fz_page_label(ctx, page, label_buf, label_buf_size);
        }
        rect = fz_bound_page(ctx, page);
        ok = true;
    }
    fz_always(ctx) {
        fz_drop_page(ctx, page);
    }
    fz_catch(ctx) {
        ok = false;
    }
    if (ok && out_rect) {
        *out_rect = rect;
    }
    return ok;
}

fz_stext_page* try_new_stext_page(fz_context* ctx, fz_document* doc, int page_index) {
    if (!doc || page_index < 0) return nullptr;
    fz_stext_page* stext = nullptr;
    fz_var(stext);
    fz_try(ctx) {
        stext = fz_new_stext_page_from_page_number(ctx, doc, page_index, nullptr);
    }
    fz_catch(ctx) {
        stext = nullptr;
    }
    return stext;
}

bool try_lookup_metadata(fz_context* ctx, fz_document* doc, const char* key, char* buf, int buf_size) {
    if (!ctx || !doc || !key || !buf || buf_size <= 0) return false;
    buf[0] = '\0';
    int res = -1;
    fz_var(res);
    fz_try(ctx) {
        res = fz_lookup_metadata(ctx, doc, key, buf, buf_size);
    }
    fz_catch(ctx) {
        buf[0] = '\0';
        res = -1;
    }
    return res >= 0;
}

bool try_lookup_metadata_title(fz_context* ctx, fz_document* doc, char* buf, int buf_size) {
    return try_lookup_metadata(ctx, doc, FZ_META_INFO_TITLE, buf, buf_size);
}

bool try_load_page_and_pdf_page(
    fz_context* ctx,
    fz_document* doc,
    int page_index,
    fz_page** out_page,
    pdf_page** out_pdf_page)
{
    if (!doc || page_index < 0 || !out_page || !out_pdf_page) return false;
    fz_page* page = nullptr;
    pdf_page* ppage = nullptr;
    bool ok = false;
    fz_var(page);
    fz_var(ppage);
    fz_var(ok);
    fz_try(ctx) {
        page = fz_load_page(ctx, doc, page_index);
        ppage = pdf_page_from_fz_page(ctx, page);
        ok = (ppage != nullptr);
    }
    fz_catch(ctx) {
        ok = false;
    }
    if (!ok) {
        try_drop_page(ctx, page);
        *out_page = nullptr;
        *out_pdf_page = nullptr;
        return false;
    }
    *out_page = page;
    *out_pdf_page = ppage;
    return true;
}

fz_page* try_load_page(fz_context* ctx, fz_document* doc, int page_index) {
    if (!doc || page_index < 0) return nullptr;
    fz_page* page = nullptr;
    fz_var(page);
    fz_try(ctx) {
        page = fz_load_page(ctx, doc, page_index);
    }
    fz_catch(ctx) {
        page = nullptr;
    }
    return page;
}

pdf_page* try_pdf_page_from_fz_page(fz_context* ctx, fz_page* page) {
    if (!page) return nullptr;
    pdf_page* ppage = nullptr;
    fz_var(ppage);
    fz_try(ctx) {
        ppage = pdf_page_from_fz_page(ctx, page);
    }
    fz_catch(ctx) {
        ppage = nullptr;
    }
    return ppage;
}

pdf_annot* try_first_annot(fz_context* ctx, pdf_page* page) {
    if (!page) return nullptr;
    pdf_annot* annot = nullptr;
    fz_var(annot);
    fz_try(ctx) {
        annot = pdf_first_annot(ctx, page);
    }
    fz_catch(ctx) {
        annot = nullptr;
    }
    return annot;
}

pdf_annot* try_next_annot(fz_context* ctx, pdf_annot* annot) {
    if (!annot) return nullptr;
    pdf_annot* next = nullptr;
    fz_var(next);
    fz_try(ctx) {
        next = pdf_next_annot(ctx, annot);
    }
    fz_catch(ctx) {
        next = nullptr;
    }
    return next;
}

bool try_get_annot_type(fz_context* ctx, pdf_annot* annot, enum pdf_annot_type* out_type) {
    if (!annot || !out_type) return false;
    enum pdf_annot_type t = PDF_ANNOT_UNKNOWN;
    bool ok = false;
    fz_var(t);
    fz_var(ok);
    fz_try(ctx) {
        t = pdf_annot_type(ctx, annot);
        ok = true;
    }
    fz_catch(ctx) {
        ok = false;
    }
    if (ok) *out_type = t;
    return ok;
}

bool try_get_ink_annot_header(
    fz_context* ctx,
    pdf_annot* annot,
    int* out_num_strokes,
    int* out_n_channels,
    float out_color[4],
    float* out_thickness)
{
    int num_strokes = 0;
    int n_channels = 0;
    float color[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    float thickness = 0.0f;
    bool ok = false;
    fz_var(num_strokes);
    fz_var(n_channels);
    fz_var(thickness);
    fz_var(ok);
    fz_try(ctx) {
        num_strokes = pdf_annot_ink_list_count(ctx, annot);
        pdf_annot_color(ctx, annot, &n_channels, color);
        thickness = pdf_annot_border(ctx, annot);
        ok = true;
    }
    fz_catch(ctx) {
        ok = false;
    }
    if (!ok) return false;
    *out_num_strokes = num_strokes;
    *out_n_channels = n_channels;
    for (int i = 0; i < 4; i++) out_color[i] = color[i];
    *out_thickness = thickness;
    return true;
}

bool try_get_ink_stroke_count(fz_context* ctx, pdf_annot* annot, int stroke_index, int* out_count) {
    int count = 0;
    bool ok = false;
    fz_var(count);
    fz_var(ok);
    fz_try(ctx) {
        count = pdf_annot_ink_list_stroke_count(ctx, annot, stroke_index);
        ok = true;
    }
    fz_catch(ctx) {
        ok = false;
    }
    if (ok) *out_count = count;
    return ok;
}

bool try_get_ink_stroke_vertex(fz_context* ctx, pdf_annot* annot, int stroke_index, int vertex_index, fz_point* out_pt) {
    fz_point pt{};
    bool ok = false;
    fz_var(pt);
    fz_var(ok);
    fz_try(ctx) {
        pt = pdf_annot_ink_list_stroke_vertex(ctx, annot, stroke_index, vertex_index);
        ok = true;
    }
    fz_catch(ctx) {
        ok = false;
    }
    if (ok) *out_pt = pt;
    return ok;
}

bool try_get_text_annot(fz_context* ctx, pdf_annot* annot, PagelessDocumentRect* out_rect, const char** out_txt) {
    PagelessDocumentRect rect{};
    const char* txt = nullptr;
    bool ok = false;
    fz_var(rect);
    fz_var(txt);
    fz_var(ok);
    fz_try(ctx) {
        rect = pdf_bound_annot(ctx, annot);
        txt = pdf_annot_contents(ctx, annot);
        ok = true;
    }
    fz_catch(ctx) {
        ok = false;
    }
    if (!ok) return false;
    *out_rect = rect;
    *out_txt = txt;
    return true;
}

bool try_get_freetext_annot(
    fz_context* ctx,
    pdf_annot* annot,
    PagelessDocumentRect* out_rect,
    const char** out_txt,
    const char** out_font_name,
    float* out_font_size,
    int* out_n_channels,
    float out_color[4])
{
    PagelessDocumentRect rect{};
    const char* txt = nullptr;
    const char* font_name = nullptr;
    float font_size = 0.0f;
    int n_channels = 0;
    float color[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    bool ok = false;
    fz_var(rect);
    fz_var(txt);
    fz_var(font_name);
    fz_var(font_size);
    fz_var(n_channels);
    fz_var(ok);
    fz_try(ctx) {
        rect = pdf_bound_annot(ctx, annot);
        txt = pdf_annot_contents(ctx, annot);
        pdf_annot_default_appearance(ctx, annot, &font_name, &font_size, &n_channels, color);
        ok = true;
    }
    fz_catch(ctx) {
        ok = false;
    }
    if (!ok) return false;
    *out_rect = rect;
    *out_txt = txt;
    *out_font_name = font_name;
    *out_font_size = font_size;
    *out_n_channels = n_channels;
    for (int i = 0; i < 4; i++) out_color[i] = color[i];
    return true;
}

bool try_get_highlight_annot(
    fz_context* ctx,
    pdf_annot* annot,
    int* out_num_quads,
    fz_quad* out_first_quad,
    fz_quad* out_last_quad,
    const char** out_txt,
    int* out_n_channels,
    float out_color[4])
{
    int num_quads = 0;
    fz_quad first_q{};
    fz_quad last_q{};
    const char* txt = nullptr;
    int n_channels = -1;
    float color[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    bool ok = false;
    fz_var(num_quads);
    fz_var(first_q);
    fz_var(last_q);
    fz_var(txt);
    fz_var(n_channels);
    fz_var(ok);
    fz_try(ctx) {
        num_quads = pdf_annot_quad_point_count(ctx, annot);
        if (num_quads > 0) {
            first_q = pdf_annot_quad_point(ctx, annot, 0);
            last_q = pdf_annot_quad_point(ctx, annot, num_quads - 1);
            txt = pdf_annot_contents(ctx, annot);
            pdf_annot_color(ctx, annot, &n_channels, color);
        }
        ok = true;
    }
    fz_catch(ctx) {
        ok = false;
    }
    if (!ok) return false;
    *out_num_quads = num_quads;
    *out_first_quad = first_q;
    *out_last_quad = last_q;
    *out_txt = txt;
    *out_n_channels = n_channels;
    for (int i = 0; i < 4; i++) out_color[i] = color[i];
    return true;
}

fz_output* try_new_output_with_path(fz_context* ctx, const char* path) {
    fz_output* out = nullptr;
    fz_var(out);
    fz_try(ctx) {
        out = fz_new_output_with_path(ctx, path, 0);
    }
    fz_catch(ctx) {
        out = nullptr;
    }
    return out;
}

void try_close_and_drop_output(fz_context* ctx, fz_output* out) {
    if (!out) return;
    fz_try(ctx) {
        fz_close_output(ctx, out);
    }
    fz_always(ctx) {
        fz_drop_output(ctx, out);
    }
    fz_catch(ctx) {
    }
}

pdf_annot* try_create_highlight_annot(
    fz_context* ctx,
    pdf_page* page,
    enum pdf_annot_type annot_type,
    const float* color,
    const char* contents,
    const fz_quad* quads,
    int num_quads)
{
    pdf_annot* annot = nullptr;
    bool ok = false;
    fz_var(annot);
    fz_var(ok);
    fz_try(ctx) {
        annot = pdf_create_annot(ctx, page, annot_type);
        pdf_set_annot_color(ctx, annot, 3, color);
        if (contents && contents[0] != '\0') {
            pdf_set_annot_contents(ctx, annot, contents);
        }
        pdf_set_annot_quad_points(ctx, annot, num_quads, quads);
        pdf_update_annot(ctx, annot);
        ok = true;
    }
    fz_catch(ctx) {
        ok = false;
    }
    if (!ok && annot) {
        fz_try(ctx) {
            pdf_delete_annot(ctx, page, annot);
            pdf_drop_annot(ctx, annot);
        }
        fz_catch(ctx) {
        }
        annot = nullptr;
    }
    return annot;
}

pdf_annot* try_create_bookmark_annot(
    fz_context* ctx,
    pdf_page* page,
    enum pdf_annot_type annot_type,
    bool has_color,
    const float* color,
    bool is_freetext,
    const char* font_face,
    float font_size,
    const float* bm_color,
    fz_rect annot_rect,
    const char* contents)
{
    pdf_annot* annot = nullptr;
    bool ok = false;
    fz_var(annot);
    fz_var(ok);
    fz_try(ctx) {
        annot = pdf_create_annot(ctx, page, annot_type);
        if (has_color && color) {
            pdf_set_annot_color(ctx, annot, 3, color);
        }
        if (is_freetext) {
            pdf_set_annot_default_appearance(ctx, annot, font_face, font_size, 3, bm_color);
        }
        pdf_set_annot_rect(ctx, annot, annot_rect);
        pdf_set_annot_contents(ctx, annot, contents ? contents : "");
        pdf_update_annot(ctx, annot);
        ok = true;
    }
    fz_catch(ctx) {
        ok = false;
    }
    if (!ok && annot) {
        fz_try(ctx) {
            pdf_delete_annot(ctx, page, annot);
            pdf_drop_annot(ctx, annot);
        }
        fz_catch(ctx) {
        }
        annot = nullptr;
    }
    return annot;
}

pdf_annot* try_create_drawing_annot(
    fz_context* ctx,
    pdf_page* page,
    float thickness,
    const fz_point* points,
    int num_points,
    bool has_color,
    const float* color)
{
    pdf_annot* annot = nullptr;
    bool ok = false;
    fz_var(annot);
    fz_var(ok);
    fz_try(ctx) {
        annot = pdf_create_annot(ctx, page, PDF_ANNOT_INK);
        int count[1] = { num_points };
        pdf_set_annot_border(ctx, annot, thickness);
        pdf_set_annot_ink_list(ctx, annot, 1, count, points);
        if (has_color && color) {
            pdf_set_annot_color(ctx, annot, 3, color);
        }
        pdf_update_annot(ctx, annot);
        ok = true;
    }
    fz_catch(ctx) {
        ok = false;
    }
    if (!ok && annot) {
        fz_try(ctx) {
            pdf_delete_annot(ctx, page, annot);
            pdf_drop_annot(ctx, annot);
        }
        fz_catch(ctx) {
        }
        annot = nullptr;
    }
    return annot;
}

bool try_write_pdf_document(fz_context* ctx, pdf_document* pdf_doc, fz_output* output_file, pdf_write_options* pwo) {
    bool ok = false;
    fz_var(ok);
    fz_try(ctx) {
        pdf_write_document(ctx, pdf_doc, output_file, pwo);
        ok = true;
    }
    fz_catch(ctx) {
        ok = false;
    }
    return ok;
}

void try_delete_and_drop_annot(fz_context* ctx, pdf_page* page, pdf_annot* annot) {
    if (!annot) return;
    fz_try(ctx) {
        if (page) {
            pdf_delete_annot(ctx, page, annot);
        }
        pdf_drop_annot(ctx, annot);
    }
    fz_catch(ctx) {
    }
}

int try_count_pages(fz_context* ctx, fz_document* doc) {
    if (!doc) return -1;
    int pages = -1;
    fz_var(pages);
    fz_try(ctx) {
        pages = fz_count_pages(ctx, doc);
    }
    fz_catch(ctx) {
        pages = -1;
    }
    return pages;
}

int try_count_chapters(fz_context* ctx, fz_document* doc) {
    if (!doc) return 0;
    int num_chapters = 0;
    fz_var(num_chapters);
    fz_try(ctx) {
        num_chapters = fz_count_chapters(ctx, doc);
    }
    fz_catch(ctx) {
        num_chapters = 0;
    }
    return num_chapters;
}

int try_count_chapter_pages(fz_context* ctx, fz_document* doc, int chapter) {
    if (!doc) return 0;
    int num_pages = 0;
    fz_var(num_pages);
    fz_try(ctx) {
        num_pages = fz_count_chapter_pages(ctx, doc, chapter);
    }
    fz_catch(ctx) {
        num_pages = 0;
    }
    return num_pages;
}

void try_drop_outline(fz_context* ctx, fz_outline* outline) {
    if (!outline) return;
    fz_try(ctx) {
        fz_drop_outline(ctx, outline);
    }
    fz_catch(ctx) {
    }
}

fz_link* try_load_page_links(fz_context* ctx, fz_document* doc, int page_number, bool* out_ok) {
    fz_link* res = nullptr;
    fz_page* page = nullptr;
    bool ok = false;
    fz_var(res);
    fz_var(page);
    fz_var(ok);
    fz_try(ctx) {
        page = fz_load_page(ctx, doc, page_number);
        res = fz_load_links(ctx, page);
        ok = true;
    }
    fz_always(ctx) {
        fz_drop_page(ctx, page);
    }
    fz_catch(ctx) {
        res = nullptr;
        ok = false;
    }
    if (out_ok) *out_ok = ok;
    return res;
}

fz_stext_page* try_new_stext_page_preserve_images(fz_context* ctx, fz_document* doc, int page_number) {
    if (!doc || page_number < 0) return nullptr;
    fz_stext_page* stext_page = nullptr;
    fz_var(stext_page);
    fz_try(ctx) {
        fz_stext_options options{};
        options.flags = FZ_STEXT_PRESERVE_IMAGES;
        options.scale = 0.0f;
        stext_page = fz_new_stext_page_from_page_number(ctx, doc, page_number, &options);
    }
    fz_catch(ctx) {
        stext_page = nullptr;
    }
    return stext_page;
}

fz_pixmap* try_new_small_pixmap(fz_context* ctx, fz_document* doc, int page, float scale) {
    if (!doc || page < 0) return nullptr;
    fz_matrix ctm = fz_scale(scale, scale);
    fz_pixmap* res = nullptr;
    fz_var(res);
    fz_try(ctx) {
        res = fz_new_pixmap_from_page_number(ctx, doc, page, ctm, fz_device_rgb(ctx), 0);
    }
    fz_catch(ctx) {
        res = nullptr;
    }
    return res;
}

bool try_get_page_rect(fz_context* ctx, fz_document* doc, int page_number, PagelessDocumentRect* out_rect) {
    if (!doc || page_number < 0 || !out_rect) return false;
    fz_page* page = nullptr;
    PagelessDocumentRect rect{};
    bool ok = false;
    fz_var(page);
    fz_var(rect);
    fz_var(ok);
    fz_try(ctx) {
        page = fz_load_page(ctx, doc, page_number);
        rect = fz_bound_page(ctx, page);
        ok = true;
    }
    fz_always(ctx) {
        fz_drop_page(ctx, page);
    }
    fz_catch(ctx) {
        ok = false;
    }
    if (ok) *out_rect = rect;
    return ok;
}

bool try_make_bookmark(fz_context* ctx, fz_document* doc, int page, fz_bookmark* out_bm) {
    if (!doc || !out_bm) return false;
    fz_bookmark bm = 0;
    bool ok = false;
    fz_var(bm);
    fz_var(ok);
    fz_try(ctx) {
        bm = fz_make_bookmark(ctx, doc, fz_location_from_page_number(ctx, doc, page));
        ok = true;
    }
    fz_catch(ctx) {
        ok = false;
    }
    if (ok) *out_bm = bm;
    return ok;
}

bool try_reflow_layout(fz_context* ctx, fz_document* doc, const char* css_ptr, float width, float height, float font_size) {
    bool ok = false;
    fz_var(ok);
    fz_try(ctx) {
        if (css_ptr) {
            fz_set_user_css(ctx, css_ptr);
        }
        if (doc) {
            fz_layout_document(ctx, doc, width, height, font_size);
        }
        ok = true;
    }
    fz_catch(ctx) {
        ok = false;
    }
    return ok;
}

int try_lookup_bookmark_page(fz_context* ctx, fz_document* doc, fz_bookmark bm, int fallback_page) {
    if (!doc) return fallback_page;
    int new_page = fallback_page;
    fz_var(new_page);
    fz_try(ctx) {
        fz_location loc = fz_lookup_bookmark(ctx, doc, bm);
        new_page = fz_page_number_from_location(ctx, doc, loc);
    }
    fz_catch(ctx) {
        new_page = fallback_page;
    }
    return new_page;
}

bool try_check_password_state(fz_context* ctx, fz_document* doc, const char* password, bool* out_needs_pwd, bool* out_pwd_correct) {
    if (!doc) return false;
    bool needs_pwd = false;
    bool pwd_correct = false;
    bool ok = false;
    fz_var(needs_pwd);
    fz_var(pwd_correct);
    fz_var(ok);
    fz_try(ctx) {
        needs_pwd = fz_needs_password(ctx, doc) != 0;
        if (password && password[0] != '\0') {
            int auth_res = fz_authenticate_password(ctx, doc, password);
            if (auth_res > 0) {
                pwd_correct = true;
            }
        }
        ok = true;
    }
    fz_catch(ctx) {
        ok = false;
    }
    if (out_needs_pwd) *out_needs_pwd = needs_pwd;
    if (out_pwd_correct) *out_pwd_correct = pwd_correct;
    return ok;
}

bool try_is_document_reflowable(fz_context* ctx, fz_document* doc) {
    if (!doc) return false;
    bool reflowable = false;
    fz_var(reflowable);
    fz_try(ctx) {
        reflowable = fz_is_document_reflowable(ctx, doc) != 0;
    }
    fz_catch(ctx) {
        reflowable = false;
    }
    return reflowable;
}

struct EncodedOutlineNode {
    std::string title_utf8;
    int page = -1;
    float x = 0.0f;
    float y = 0.0f;
    std::vector<EncodedOutlineNode> children;
};

EncodedOutlineNode encode_toc_node(const TocNode* node) {
    EncodedOutlineNode encoded;
    encoded.title_utf8 = utf8_encode(node->title);
    encoded.page = node->page;
    encoded.x = node->x;
    encoded.y = node->y;
    encoded.children.reserve(node->children.size());
    for (const TocNode* child : node->children) {
        if (child) {
            encoded.children.push_back(encode_toc_node(child));
        }
    }
    return encoded;
}

} // namespace

extern bool SHOULD_RENDER_PDF_ANNOTATIONS;

const int WINDOW_SIZE = 10;

extern float SMALL_PIXMAP_SCALE;
extern float HIGHLIGHT_COLORS[26 * 3];
extern std::wstring TEXT_HIGHLIGHT_URL;
extern bool TEXT_SUMMARY_HIGHLIGHT_SHOULD_REFINE;
extern bool TEXT_SUMMARY_HIGHLIGHT_SHOULD_FILL;
extern int TEXT_SUMMARY_CONTEXT_SIZE;
extern bool USE_HEURISTIC_IF_TEXT_SUMMARY_NOT_AVAILABLE;
extern bool ENABLE_EXPERIMENTAL_FEATURES;
extern bool CREATE_TABLE_OF_CONTENTS_IF_NOT_EXISTS;
extern int MAX_CREATED_TABLE_OF_CONTENTS_SIZE;
extern bool FORCE_CUSTOM_LINE_ALGORITHM;
extern bool SUPER_FAST_SEARCH;
extern float EPUB_WIDTH;
extern float EPUB_HEIGHT;
extern QString EPUB_TEMPLATE;
extern float EPUB_FONT_SIZE;
extern std::wstring EPUB_CSS;
extern float EPUB_LINE_SPACING;
extern Path standard_data_path;
extern bool VERBOSE;
extern float FREETEXT_BOOKMARK_COLOR[3];
extern float FREETEXT_BOOKMARK_FONT_SIZE;
extern std::wstring SHARED_DATABASE_PATH;
extern bool DEBUG;
extern bool EXACT_HIGHLIGHT_SELECT;
extern std::wstring ANNOTATIONS_DIR_PATH;
extern bool LIGHTEN_COLORS_WHEN_EMBEDDING_ANNOTATIONS;
extern bool USE_PAGE_LABELS_IN_TABLE_OF_CONTENTS;

int Document::get_mark_index(char symbol) {
    for (size_t i = 0; i < marks.size(); i++) {
        if (marks[i].symbol == symbol) {
            return i;
        }
    }
    return -1;
}

CharacterIterator::CharacterIterator(fz_stext_page* page) {
    block = page ? page->first_block : nullptr;
    while (block != nullptr && ((block->type == FZ_STEXT_BLOCK_IMAGE) || (block->u.t.first_line == nullptr) || (block->u.t.first_line->first_char == nullptr))) {
        block = block->next;
    }
    if (block != nullptr) {
        line = block->u.t.first_line;
        chr = line->first_char;
    }
    else {
        line = nullptr;
        chr = nullptr;
    }
}

CharacterIterator::CharacterIterator(fz_stext_block* b, fz_stext_line* l, fz_stext_char* c) {
    block = b;
    line = l;
    chr = c;
}

CharacterIterator& CharacterIterator::operator++() {
    if (chr && chr->next != nullptr) {
        chr = chr->next;
        return *this;
    }
    while (line && line->next != nullptr) {
        line = line->next;
        if (line->first_char != nullptr) {
            chr = line->first_char;
            return *this;
        }
    }
    while (block && block->next != nullptr) {
        block = block->next;
        while (block != nullptr && (block->type == FZ_STEXT_BLOCK_IMAGE)) block = block->next;
        if (block == nullptr) {
            line = nullptr;
            chr = nullptr;
            return *this;
        }
        line = block->u.t.first_line;
        while (line != nullptr && line->first_char == nullptr) {
            line = line->next;
        }
        if (line != nullptr) {
            chr = line->first_char;
            return *this;
        }
    }

    block = nullptr;
    line = nullptr;
    chr = nullptr;

    return *this;
}

CharacterIterator CharacterIterator::operator++(int) {
    CharacterIterator tmp = *this;
    ++(*this);
    return tmp;
}

bool CharacterIterator::operator==(const CharacterIterator& other) const {
    return chr == other.chr;
}

bool CharacterIterator::operator!=(const CharacterIterator& other) const {
    return chr != other.chr;
}

std::tuple<fz_stext_block*, fz_stext_line*, fz_stext_char*> CharacterIterator::operator*() const {
    return std::make_tuple(block, line, chr);
}


PageIterator::PageIterator(fz_stext_page* page) : page(page) {

}

CharacterIterator PageIterator::begin() const {
    return CharacterIterator(page);
}

CharacterIterator PageIterator::end() const {
    return CharacterIterator(nullptr, nullptr, nullptr);
}

void Document::load_document_metadata_from_db() {

    marks.clear();
    bookmarks.clear();
    highlights.clear();
    invalidate_highlight_y_index();
    portals.clear();
    portals.clear();

    std::optional<std::string> checksum_ = get_checksum_fast();
    if (checksum_) {
        std::string checksum = checksum_.value();
        db_manager->select_mark(checksum, marks);
        db_manager->select_bookmark(checksum, bookmarks);
        db_manager->select_highlight(checksum, highlights);
        invalidate_highlight_y_index();
        db_manager->select_links(checksum, portals);
        should_reload_annotations = false;
    }
    else {
        std::string checksum = get_checksum();
        if ((checksummer->num_docs_with_checksum(checksum) > 1) || annotations_file_exists()) {
            if (marks.size() == 0 && bookmarks.size() == 0 && highlights.size() == 0 && portals.size() == 0) {
                db_manager->select_mark(checksum, marks);
                db_manager->select_bookmark(checksum, bookmarks);
                db_manager->select_highlight(checksum, highlights);
                invalidate_highlight_y_index();
                db_manager->select_links(checksum, portals);
            }
            // we already have a document with the same hash so there might be
            // annotations that are not loaded
            should_reload_annotations = true;
        }
        db_manager->insert_document_hash(get_path(), checksum);
    }
}


std::string Document::add_bookmark(const std::wstring& desc, float y_offset) {
    BookMark bookmark;
    bookmark.y_offset_ = y_offset;
    bookmark.description = desc;
    bookmark.uuid = new_uuid_utf8();
    bookmark.update_creation_time();
    bookmarks.push_back(bookmark);
    db_manager->insert_bookmark(get_checksum(), desc, y_offset, utf8_decode(bookmark.uuid));
    is_annotations_dirty = true;
    return bookmark.uuid;
}

std::string Document::add_marked_bookmark(const std::wstring& desc, AbsoluteDocumentPos pos) {
    BookMark bookmark;
    bookmark.description = desc;
    bookmark.y_offset_ = pos.y;
    bookmark.begin_x = pos.x;
    bookmark.begin_y = pos.y;
    bookmark.uuid = new_uuid_utf8();
    bookmark.update_creation_time();

    if (db_manager->insert_bookmark_marked(get_checksum(), desc, pos.x, pos.y, utf8_decode(bookmark.uuid))) {
        bookmarks.push_back(bookmark);
        is_annotations_dirty = true;
    }
    return bookmark.uuid;
}

int Document::add_incomplete_bookmark(BookMark incomplete_bookmark){
    incomplete_bookmark.uuid = new_uuid_utf8();
    bookmarks.push_back(incomplete_bookmark);
    return bookmarks.size() - 1;
}

std::string Document::add_pending_bookmark(int index, const std::wstring& desc) {
    if (index < 0 || static_cast<size_t>(index) >= bookmarks.size()) {
        return {};
    }
    BookMark& bookmark = bookmarks[index];
    bookmark.description = desc;
    bookmark.font_size = FREETEXT_BOOKMARK_FONT_SIZE;
    bookmark.update_creation_time();
    std::string uuid = bookmark.uuid;

    if (!db_manager->insert_bookmark_freetext(get_checksum(), bookmark)) {
        undo_pending_bookmark(index);
    }
    else {
        is_annotations_dirty = true;
    }
    return uuid;
}

void Document::undo_pending_bookmark(int index) {
    if (index >= 0 && index < bookmarks.size()) {
        bookmarks.erase(bookmarks.begin() + index);
    }
}

void Document::add_freetext_bookmark_with_color(const std::wstring& desc, AbsoluteRect absrect, float* color, float font_size) {
    BookMark bookmark;
    bookmark.description = desc;
    bookmark.y_offset_ = absrect.y0;

    bookmark.begin_x = absrect.x0;
    bookmark.begin_y = absrect.y0;
    bookmark.end_x = absrect.x1;
    bookmark.end_y = absrect.y1;

    bookmark.color[0] = color[0];
    bookmark.color[1] = color[1];
    bookmark.color[2] = color[2];
    bookmark.font_size = font_size < 0 ? FREETEXT_BOOKMARK_FONT_SIZE : font_size;
    bookmark.uuid = new_uuid_utf8();
    bookmark.update_creation_time();

    if (db_manager->insert_bookmark_freetext(get_checksum(), bookmark)) {
        bookmarks.push_back(bookmark);
        is_annotations_dirty = true;
    }
}
void Document::add_freetext_bookmark(const std::wstring& desc, AbsoluteRect absrect) {
    add_freetext_bookmark_with_color(desc, absrect, FREETEXT_BOOKMARK_COLOR);
}

void Document::fill_index_highlight_rects(int highlight_index, fz_context* thread_context, fz_document* thread_document) {

    if (highlight_index < 0 || static_cast<size_t>(highlight_index) >= highlights.size()) {
        return;
    }
    if (thread_context == nullptr) thread_context = context;
    if (thread_document == nullptr) thread_document = doc;

    const Highlight highlight = highlights[highlight_index];
    std::deque<AbsoluteRect> highlight_rects;
    std::vector<AbsoluteRect> merged_rects;
    std::wstring highlight_text;
    get_text_selection(thread_context, highlight.selection_begin, highlight.selection_end, !EXACT_HIGHLIGHT_SELECT, highlight_rects, highlight_text, thread_document);
    merge_selected_character_rects(highlight_rects, merged_rects, highlights[highlight_index].type != '_');
    highlights[highlight_index].highlight_rects = std::move(merged_rects);
}

void Document::fill_highlight_rects(fz_context* ctx, fz_document* doc_) {
    // Fill the `highlight_rects` attribute of all highlights with a vector of merged highlight rects of
    // individual characters in the highlighted area (we merge the rects of characters in a single line
    // which makes the result look nicer)

    for (size_t i = 0; i < highlights.size(); i++) {
        fill_index_highlight_rects(i, ctx, doc_);
    }
}


std::string Document::add_highlight(const std::wstring& annot, AbsoluteDocumentPos selection_begin, AbsoluteDocumentPos selection_end, char type) {
    std::deque<AbsoluteRect> selected_characters;
    std::vector<AbsoluteRect> merged_rects;
    std::wstring selected_text;
    get_text_selection(selection_begin, selection_end, true, selected_characters, selected_text);

    if ((type != '_') && (!((type <= 'z' && type >= 'a') || (type <= 'Z' && type >= 'A')))) {
        type = 'a';
    }

    merge_selected_character_rects<AbsoluteRect>(selected_characters, merged_rects);
    Highlight highlight;
    highlight.description = selected_text;
    highlight.text_annot = annot;
    highlight.selection_begin = selection_begin;
    highlight.selection_end = selection_end;
    highlight.type = type;
    highlight.highlight_rects = merged_rects;
    highlight.uuid = new_uuid_utf8();
    highlight.update_creation_time();

    if (db_manager->insert_highlight_with_annotation(
        get_checksum(),
        selected_text,
        annot,
        selection_begin.x,
        selection_begin.y,
        selection_end.x,
        selection_end.y,
        highlight.type,
        utf8_decode(highlight.uuid))) {
        highlights.push_back(highlight);
        invalidate_highlight_y_index();
        is_annotations_dirty = true;
    }

    return highlight.uuid;
}

std::string Document::add_highlight(const std::wstring& desc,
    const std::vector<AbsoluteRect>& highlight_rects,
    AbsoluteDocumentPos selection_begin,
    AbsoluteDocumentPos selection_end,
    char type)
{
    //if (type > 'z' || type < 'a') {
    if ((type != '_') && (!((type <= 'z' && type >= 'a') || (type <= 'Z' && type >= 'A')))) {
        type = 'a';
    }

    Highlight highlight;
    highlight.description = desc;
    highlight.selection_begin = selection_begin;
    highlight.selection_end = selection_end;
    highlight.type = type;
    highlight.highlight_rects = highlight_rects;
    highlight.uuid = new_uuid_utf8();
    highlight.update_creation_time();

    highlights.push_back(highlight);
    invalidate_highlight_y_index();
    db_manager->insert_highlight(
        get_checksum(),
        desc,
        selection_begin.x,
        selection_begin.y,
        selection_end.x,
        selection_end.y,
        highlight.type,
        utf8_decode(highlight.uuid));
    is_annotations_dirty = true;
    return highlight.uuid;
}

bool Document::get_is_indexing() {
    return is_indexing;
}

int Document::add_portal(Portal portal, bool insert_into_database) {
    portal.uuid = new_uuid_utf8();
    portal.update_creation_time();
    portals.push_back(portal);
    int index = portals.size() - 1;
    if (insert_into_database) {
        if (portal.is_visible()) {
            bool res = db_manager->insert_visible_portal(
                get_checksum(),
                portal.dst.document_checksum,
                portal.dst.book_state.offset_x,
                portal.dst.book_state.offset_y,
                portal.dst.book_state.zoom_level,
                portal.src_offset_x.value(),
                portal.src_offset_y,
                utf8_decode(portal.uuid));
        }
        else {
            db_manager->insert_portal(
                get_checksum(),
                portal.dst.document_checksum,
                portal.dst.book_state.offset_x,
                portal.dst.book_state.offset_y,
                portal.dst.book_state.zoom_level,
                portal.src_offset_y,
                utf8_decode(portal.uuid));
        }
        is_annotations_dirty = true;
    }
    return index;
}


std::wstring Document::get_path() {

    return file_name;
}

std::string Document::get_checksum() {

    return checksummer->get_checksum(get_path());
}

std::optional<std::string> Document::get_checksum_fast() {

    return checksummer->get_checksum_fast(get_path());
}

int Document::find_closest_bookmark_index(const std::vector<BookMark>& sorted_bookmarks, float to_offset_y) const {

    int min_index = argminf<BookMark>(sorted_bookmarks, [to_offset_y](BookMark bm) {
        return abs(bm.get_y_offset() - to_offset_y);
        });

    return min_index;
}

int Document::find_closest_portal_index(const std::vector<Portal>& sorted_portals, float to_offset_y) const {

    int min_index = argminf<Portal>(sorted_portals, [to_offset_y](Portal portal) {
        return abs(portal.src_offset_y - to_offset_y);
        });

    return min_index;
}

int Document::find_closest_highlight_index(const std::vector<Highlight>& sorted_highlights, float to_offset_y) const {

    int min_index = argminf<Highlight>(sorted_highlights, [to_offset_y](Highlight hl) {
        return abs(hl.selection_begin.y - to_offset_y);
        });

    return min_index;
}

void Document::delete_closest_bookmark(float to_y_offset) {
    int closest_index = find_closest_bookmark_index(bookmarks, to_y_offset);
    if (closest_index > -1) {
        db_manager->delete_bookmark(bookmarks[closest_index].uuid);
        is_annotations_dirty = true;
        bookmarks.erase(bookmarks.begin() + closest_index);
    }
}

void Document::delete_bookmark(int index) {

    if ((index != -1) && (index < bookmarks.size())) {
        if (db_manager->delete_bookmark(bookmarks[index].uuid)) {
            bookmarks.erase(bookmarks.begin() + index);
            is_annotations_dirty = true;
        }
    }
}

void Document::delete_highlight_with_index(int index) {
    if (index < 0 || static_cast<size_t>(index) >= highlights.size()) return;
    Highlight highlight_to_delete = highlights[index];

    db_manager->delete_highlight(highlight_to_delete.uuid);
    highlights.erase(highlights.begin() + index);
    invalidate_highlight_y_index();
    is_annotations_dirty = true;
}

void Document::delete_bookmark_with_index(int index) {
    if (index < 0 || static_cast<size_t>(index) >= bookmarks.size()) return;
    BookMark bookmark_to_delete = bookmarks[index];

    db_manager->delete_bookmark(bookmark_to_delete.uuid);
    bookmarks.erase(bookmarks.begin() + index);
    is_annotations_dirty = true;
}

void Document::delete_highlight(Highlight hl) {
    for (size_t i = highlights.size(); i-- > 0;) {
        if (highlights[i] == hl) {
            delete_highlight_with_index(static_cast<int>(i));
            return;
        }
    }
}

std::optional<Portal> Document::find_closest_portal(float to_offset_y, int* index) {
    int min_index = argminf<Portal>(portals, [to_offset_y](Portal l) {
        return abs(l.src_offset_y - to_offset_y);
        });

    if (min_index >= 0) {
        if (index) *index = min_index;
        return portals[min_index];
    }
    return {};
}

bool Document::update_portal(Portal new_portal) {
    for (auto& portal : portals) {
        if (portal.src_offset_y == new_portal.src_offset_y) {
            portal.dst.book_state = new_portal.dst.book_state;
            return true;
        }
    }
    return false;
}

void Document::delete_closest_portal(float to_offset_y) {
    int closest_index = -1;
    if (find_closest_portal(to_offset_y, &closest_index)) {
        db_manager->delete_portal(portals[closest_index].uuid);
        portals.erase(portals.begin() + closest_index);
        is_annotations_dirty = true;
    }
}

int Document::get_portal_index_with_uuid(const std::string& uuid) {
    for (int i = 0; i < portals.size(); i++) {
        if (portals[i].uuid == uuid) {
            return i;
        }
    }
    return -1;
}

void Document::delete_portal_with_uuid(const std::string& uuid) {
    int index = get_portal_index_with_uuid(uuid);
    if (index > -1) {
        db_manager->delete_portal(uuid);
        portals.erase(portals.begin() + index);
    }
}

std::vector<BookMark>& Document::get_bookmarks() {
    return bookmarks;
}

std::vector<BookMark> Document::get_sorted_bookmarks() const {
    std::vector<BookMark> res = bookmarks;
    std::sort(res.begin(), res.end(), [](const BookMark& lhs, const BookMark& rhs) {return lhs.get_y_offset() < rhs.get_y_offset(); });
    return res;
}

std::vector<Portal> Document::get_sorted_portals() const {
    std::vector<Portal> res = portals;
    std::sort(res.begin(), res.end(), [](const Portal& lhs, const Portal& rhs) {return lhs.src_offset_y < rhs.src_offset_y; });
    return res;
}

const std::vector<Highlight>& Document::get_highlights() const {
    return highlights;
}

void Document::invalidate_highlight_y_index() const {
    highlight_y_index_dirty = true;
}

void Document::rebuild_highlight_y_index() const {
    constexpr size_t kBlockSize = 32;
    highlight_y_index.clear();
    highlight_y_index.reserve(highlights.size());
    for (size_t i = 0; i < highlights.size(); ++i) {
        const auto [min_y, max_y] = std::minmax(highlights[i].selection_begin.y, highlights[i].selection_end.y);
        highlight_y_index.push_back({min_y, max_y, static_cast<int>(i)});
    }
    std::sort(highlight_y_index.begin(), highlight_y_index.end(),
              [](const HighlightYEntry& a, const HighlightYEntry& b) {
                  if (a.min_y != b.min_y) return a.min_y < b.min_y;
                  return a.index < b.index;
              });
    const size_t num_blocks = (highlight_y_index.size() + kBlockSize - 1) / kBlockSize;
    highlight_block_max_y.assign(num_blocks, -std::numeric_limits<float>::infinity());
    for (size_t b = 0; b < num_blocks; ++b) {
        const size_t begin = b * kBlockSize;
        const size_t end = std::min(highlight_y_index.size(), begin + kBlockSize);
        float max_end_y = highlight_y_index[begin].max_y;
        for (size_t j = begin + 1; j < end; ++j) {
            max_end_y = std::max(max_end_y, highlight_y_index[j].max_y);
        }
        highlight_block_max_y[b] = max_end_y;
    }
    highlight_y_index_dirty = false;
}

std::vector<int> Document::query_highlight_indices_in_y_range(float min_y, float max_y) const {
    constexpr size_t kBlockSize = 32;
    if (highlight_y_index_dirty || highlight_y_index.size() != highlights.size()) {
        rebuild_highlight_y_index();
    }
    std::vector<int> res;
    if (highlight_y_index.empty()) {
        return res;
    }
    const auto upper = std::upper_bound(
        highlight_y_index.begin(),
        highlight_y_index.end(),
        max_y,
        [](float target_y, const HighlightYEntry& entry) { return target_y < entry.min_y; });
    const size_t limit = static_cast<size_t>(upper - highlight_y_index.begin());
    const size_t num_blocks = (limit + kBlockSize - 1) / kBlockSize;
    for (size_t b = 0; b < num_blocks; ++b) {
        if (highlight_block_max_y[b] < min_y) {
            continue;
        }
        const size_t begin = b * kBlockSize;
        const size_t end = std::min(limit, begin + kBlockSize);
        for (size_t j = begin; j < end; ++j) {
            const HighlightYEntry& entry = highlight_y_index[j];
            if (entry.max_y >= min_y && entry.min_y <= max_y) {
                res.push_back(entry.index);
            }
        }
    }
    std::sort(res.begin(), res.end());
    return res;
}

const std::vector<Highlight> Document::get_highlights_of_type(char type) const {
    std::vector<Highlight> res;

    for (auto hl : highlights) {
        if (hl.type == type) {
            res.push_back(hl);
        }
    }
    return res;
}

const std::vector<Highlight> Document::get_highlights_sorted(char type) const {
    std::vector<Highlight> res;

    if (type == 0) {
        res = highlights;
    }
    else {
        res = get_highlights_of_type(type);
    }

    std::sort(res.begin(), res.end(), [](const Highlight& hl1, const Highlight& hl2) {
        return hl1.selection_begin.y < hl2.selection_begin.y;
        });

    return res;
}


void Document::add_mark(char symbol, float y_offset, std::optional<float> x_offset, std::optional<float> zoom_level) {
    int current_mark_index = get_mark_index(symbol);
    if (current_mark_index == -1) {
        Mark m;
        m.y_offset = y_offset;
        m.symbol = symbol;
        m.update_creation_time();
        m.x_offset = x_offset;
        m.zoom_level = zoom_level;
        marks.push_back(m);
        db_manager->insert_mark(get_checksum(), symbol, y_offset, new_uuid(), x_offset, zoom_level);
        is_annotations_dirty = true;
    }
    else {
        marks[current_mark_index].y_offset = y_offset;
        marks[current_mark_index].x_offset = x_offset;
        marks[current_mark_index].zoom_level = zoom_level;
        marks[current_mark_index].update_modification_time();
        db_manager->update_mark(get_checksum(), symbol, y_offset, x_offset, zoom_level);
        is_annotations_dirty = true;
    }
}

bool Document::remove_mark(char symbol) {
    for (size_t i = 0; i < marks.size(); i++) {
        if (marks[i].symbol == symbol) {
            marks.erase(marks.begin() + i);
            return true;
        }
    }
    return false;
}

std::optional<Mark> Document::get_mark_if_exists(char symbol){
    int mark_index = get_mark_index(symbol);
    if (mark_index == -1) {
        return {};
    }
    return marks[mark_index];
}

Document::Document(fz_context* context, std::wstring file_name, DatabaseManager* db, CachedChecksummer* checksummer) :
    db_manager(db),
    context(context),
    file_name(file_name),
    checksummer(checksummer),
    doc(nullptr) {
    last_update_time = QDateTime::currentDateTime();
    should_render_annotations = SHOULD_RENDER_PDF_ANNOTATIONS;
}

void Document::count_chapter_pages(std::vector<int>& page_counts) {
    if (!doc) return;
    int num_chapters = try_count_chapters(context, doc);
    for (int i = 0; i < num_chapters; i++) {
        page_counts.push_back(try_count_chapter_pages(context, doc, i));
    }
}

void Document::count_chapter_pages_accum(std::vector<int>& accum_page_counts) {
    std::vector<int> raw_page_count;
    count_chapter_pages(raw_page_count);

    int accum = 0;

    for (size_t i = 0; i < raw_page_count.size(); i++) {
        accum_page_counts.push_back(accum);
        accum += raw_page_count[i];
    }
}

const std::vector<TocNode*>& Document::get_toc() {
    if (top_level_toc_nodes.size() > 0) {
        return top_level_toc_nodes;
    }
    else {
        apply_pending_index_results();
        return created_top_level_toc_nodes;
    }
}

bool Document::has_toc() {
    if (top_level_toc_nodes.size() > 0) {
        return true;
    }
    apply_pending_index_results();
    std::lock_guard guard(document_indexing_mutex);
    return created_top_level_toc_nodes.size() > 0;
}

const std::vector<std::wstring>& Document::get_flat_toc_names() {
    return flat_toc_names;
}

const std::vector<int>& Document::get_flat_toc_pages() {
    return flat_toc_pages;
}

float Document::get_page_height(int page_index) {
    std::lock_guard guard(page_dims_mutex);
    if ((page_index >= 0) && (page_index < page_heights.size())) {
        return page_heights[page_index];
    }
    else {
        return -1.0f;
    }
}

float Document::get_page_width(int page_index) {
    std::lock_guard guard(page_dims_mutex);
    if ((page_index >= 0) && (page_index < page_widths.size())) {
        return page_widths[page_index];
    }
    else {
        return -1.0f;
    }
}

float Document::get_page_width_median() {
    std::lock_guard guard(page_dims_mutex);
    if (page_widths.size() == 0) {
        return 500.0f;
    }

    std::vector<float> sorted_widths = page_widths;
    std::nth_element(sorted_widths.begin(), sorted_widths.begin() + sorted_widths.size() / 2, sorted_widths.end());
    return sorted_widths[sorted_widths.size() / 2];
}

float Document::get_page_size_smart(bool width, int page_index, float* left_ratio, float* right_ratio, int* normal_page_width) {

    fz_pixmap* pixmap = get_small_pixmap(page_index);
    if (!pixmap || pixmap->w <= 0 || pixmap->h <= 0) {
        if (left_ratio) *left_ratio = 0.0f;
        if (right_ratio) *right_ratio = 1.0f;
        if (normal_page_width) *normal_page_width = 0;
        return 0.0f;
    }

    // project the small pixmap into a histogram (the `width` parameter determines whether we do this
    // horizontally or vertically)
    std::vector<float> histogram;

    if (width) {
        histogram.resize(pixmap->w);
    }
    else {
        histogram.resize(pixmap->h);
    }

    float total_nonzero = 0.0f;
    for (int i = 0; i < pixmap->w; i++) {
        for (int j = 0; j < pixmap->h; j++) {
            int index = 3 * pixmap->w * j + 3 * i;

            int r = pixmap->samples[index];
            int g = pixmap->samples[index + 1];
            int b = pixmap->samples[index + 2];

            float brightness = static_cast<float>(r + g + b) / 3.0f;
            if (brightness < 250) {
                if (width) {
                    histogram[i] += 1;
                }
                else {
                    histogram[j] += 1;
                }
                total_nonzero += 1;
            }
        }
    }

    float average_nonzero = total_nonzero / histogram.size();
    float nonzero_threshold = average_nonzero / 3.0f;

    int start_index = 0;
    int end_index = histogram.size() - 1;

    // find the first index in both directions where the histogram is nonzero
    while ((start_index < end_index) && (histogram[start_index++] < nonzero_threshold));
    while ((start_index < end_index) && (histogram[end_index--] < nonzero_threshold));


    int border = 10;
    start_index = std::max<int>(start_index - border, 0);
    end_index = std::min<int>(end_index + border, histogram.size() - 1);

    *left_ratio = static_cast<float>(start_index) / histogram.size();
    *right_ratio = static_cast<float>(end_index) / histogram.size();

    float standard_size = 0.0f;
    {
        std::lock_guard guard(page_dims_mutex);
        if (page_index >= 0) {
            if (width && static_cast<size_t>(page_index) < page_widths.size()) {
                standard_size = page_widths[page_index];
            }
            else if (!width && static_cast<size_t>(page_index) < page_heights.size()) {
                standard_size = page_heights[page_index];
            }
        }
    }

    float ratio = static_cast<float>(end_index - start_index) / histogram.size();

    *normal_page_width = standard_size;

    return ratio * standard_size;
}

float Document::get_accum_page_height(int page_index) {
    std::lock_guard guard(page_dims_mutex);
    if (page_index < 0 || (page_index >= accum_page_heights.size())) {
        return 0.0f;
    }
    return accum_page_heights[page_index];
}


fz_outline* Document::get_toc_outline() {
    if (!doc) return nullptr;
    fz_outline* res = nullptr;
    fz_var(res);
    fz_try(context) {
        res = fz_load_outline(context, doc);
    }
    fz_catch(context) {
        res = nullptr;
        //std::cerr << "Error: Could not load outline ... " << std::endl;
    }
    return res;
}

void Document::create_toc_tree(std::vector<TocNode*>& toc) {
    fz_outline* outline = get_toc_outline();
    if (outline) {
        convert_toc_tree(outline, toc);
        try_drop_outline(context, outline);
    }
}

void Document::convert_toc_tree_impl(fz_outline* root, std::vector<TocNode*>& output, const std::vector<int>& accum_chapter_pages) {
    try {
        do {
            if (root == nullptr || root->title == nullptr) {
                break;
            }

            std::unique_ptr<TocNode> current_node(new TocNode);
            current_node->title = utf8_decode(root->title);
            current_node->x = root->x;
            current_node->y = root->y;
            if (root->page.page == -1) {
                fz_location loc = { 0, 0 };
                if (try_resolve_link(context, doc, root->uri, &loc)) {
                    int chapter_page = 0;
                    if (loc.chapter >= 0 && static_cast<size_t>(loc.chapter) < accum_chapter_pages.size()) {
                        chapter_page = accum_chapter_pages[loc.chapter];
                    }
                    current_node->page = chapter_page + loc.page;
                }
                else {
                    current_node->page = -1;
                }
            }
            else {
                current_node->page = root->page.page;
            }
            convert_toc_tree_impl(root->down, current_node->children, accum_chapter_pages);

            output.push_back(current_node.release());
        } while ((root = root->next));
    }
    catch (utf8::exception& e) {
        std::cerr << "could not convert toc node: " << e.what() << std::endl;
    }
}

void Document::convert_toc_tree(fz_outline* root, std::vector<TocNode*>& output) {
    // convert an fz_outline structure to a tree of TocNodes
    if (root == nullptr) return;
    std::vector<int> accum_chapter_pages;
    count_chapter_pages_accum(accum_chapter_pages);
    convert_toc_tree_impl(root, output, accum_chapter_pages);
}

PdfLink Document::merge_links(const std::vector<PdfLink>& links_to_merge) {
    PdfLink merged_link;
    if (links_to_merge.empty() || links_to_merge[0].rects.empty()) {
        return merged_link;
    }
    merged_link.uri = links_to_merge[0].uri;
    merged_link.source_page = links_to_merge[0].source_page;
    std::vector<PagelessDocumentRect> rects;
    PagelessDocumentRect current_rect = links_to_merge[0].rects[0];
    for (size_t i = 1; i < links_to_merge.size(); i++) {
        if (links_to_merge[i].rects.empty()) continue;
        PagelessDocumentRect new_rect = links_to_merge[i].rects[0];
        float height = std::abs(current_rect.y1 - current_rect.y0);
        if (std::abs(current_rect.y1 - new_rect.y1) < height / 5) {
            current_rect.x0 = std::min(current_rect.x0, new_rect.x0);
            current_rect.x1 = std::max(current_rect.x1, new_rect.x1);
        }
        else {
            rects.push_back(current_rect);
            current_rect = new_rect;
        }
    }
    rects.push_back(current_rect);
    merged_link.rects = std::move(rects);
    return merged_link;
}

const std::vector<PdfLink>& Document::get_page_merged_pdf_links(int page_number) {
    auto existing_it = cached_merged_pdf_links.find(page_number);
    if (existing_it != cached_merged_pdf_links.end()) {
        return existing_it->second;
    }

    std::vector<PdfLink> res;
    std::vector<PdfLink> links_to_merge;

    fz_link* current_link = get_page_links(page_number);

    auto should_add_link = [&]() {
        if (links_to_merge.size() == 0) {
            return false;
        }
        const char* cur_uri = current_link->uri ? current_link->uri : "";
        if (links_to_merge.back().uri == cur_uri) {
            if (links_to_merge.back().rects.size() > 0) {
                if (std::abs(links_to_merge.back().rects[0].y1 - current_link->rect.y1) > 2 * links_to_merge.back().rects[0].height()) {
                    return true;
                }
            }
            return false;
        }
        else {
            return true;
        }
    };

    while (current_link) {
        if (should_add_link()) {
            res.push_back(merge_links(links_to_merge));
            links_to_merge.clear();
        }
        links_to_merge.push_back(pdf_link_from_fz_link(page_number, current_link));

        current_link = current_link->next;
    }

    if (links_to_merge.size() > 0) {
        res.push_back(merge_links(links_to_merge));
    }

    return cached_merged_pdf_links.emplace(page_number, std::move(res)).first->second;
}

fz_link* Document::get_page_links(int page_number) {
    auto existing_it = cached_page_links.find(page_number);
    if (existing_it != cached_page_links.end()) {
        return existing_it->second;
    }
    if (!doc || page_number < 0) {
        return nullptr;
    }

    bool ok = false;
    fz_link* res = try_load_page_links(context, doc, page_number, &ok);
    if (ok) {
        cached_page_links[page_number] = res;
    }
    else {
        LOG(std::cerr << "Error: Could not load links" << std::endl);
    }
    return res;
}

QDateTime Document::get_last_edit_time() {
    QFileInfo info(QString::fromStdWString(get_path()));
    return info.lastModified();
}

unsigned int Document::get_milies_since_last_document_update_time() {
    QDateTime now = QDateTime::currentDateTime();
    return last_update_time.msecsTo(now);

}

unsigned int Document::get_milies_since_last_edit_time() {
    QDateTime last_modified_time = get_last_edit_time();
    QDateTime now = QDateTime::currentDateTime();
    return last_modified_time.msecsTo(now);
}

void Document::stop_background_threads() {
    is_document_indexing_required = false;
    is_page_dimensions_loading_required = false;
    if (document_indexing_thread.has_value() && document_indexing_thread->joinable()) {
        document_indexing_thread->join();
        document_indexing_thread.reset();
    }
    if (page_dimensions_loading_thread.has_value() && page_dimensions_loading_thread->joinable()) {
        page_dimensions_loading_thread->join();
        page_dimensions_loading_thread.reset();
    }
    if (drawing_load_thread.has_value() && drawing_load_thread->joinable()) {
        drawing_load_thread->join();
        drawing_load_thread.reset();
    }
}

Document::~Document() {
    stop_background_threads();
    for (auto* node : created_top_level_toc_nodes)
        clear_toc_node(node);
    created_top_level_toc_nodes.clear();
    for (auto* node : pending_created_top_level_toc_nodes)
        clear_toc_node(node);
    pending_created_top_level_toc_nodes.clear();

    // Caches may exist even when no document is currently open.
    clear_document_caches();
    try_drop_document(context, doc);
    doc = nullptr;
}
void Document::reload(std::string password) {
    stop_background_threads();

    if (password.empty() && password_was_correct && !correct_password.empty()) {
        password = correct_password;
    }
    else {
        password_was_correct = false;
    }

    try_drop_document(context, doc);
    doc = nullptr;
    clear_document_caches();

    open(false, password);
}

bool Document::open(bool force_load_dimensions, std::string password, bool temp) {
    load_extras();

    last_update_time = QDateTime::currentDateTime();
    if (doc == nullptr) {
        fz_document* opened_doc = open_document_with_file_name(context, file_name);
        bool needs_pwd = false;
        bool pwd_correct = false;
        if (opened_doc) {
            if (!try_check_password_state(context, opened_doc, password.c_str(), &needs_pwd, &pwd_correct)) {
                try_drop_document(context, opened_doc);
                opened_doc = nullptr;
            }
        }
        if (!opened_doc) {
            LOG(std::wcerr << "could not open " << file_name << std::endl);
        }

        doc = opened_doc;
        document_needs_password = needs_pwd;
        if (pwd_correct) {
            password_was_correct = true;
            correct_password = password;
        }

        if ((doc != nullptr) && (!temp)) {
            //load_document_metadata_from_db();
            load_document_caches(force_load_dimensions);
            return true;
        }

        return false;
    }
    else {
        //std::cerr << "warning! calling open() on an open document" << std::endl;
        return true;
    }
}


//const vector<float>& get_page_heights();
//const vector<float>& get_page_widths();
//const vector<float>& get_accum_page_heights();

void Document::get_visible_pages(float doc_y_range_begin, float doc_y_range_end, std::vector<int>& visible_pages) {

    std::lock_guard guard(page_dims_mutex);

    if (page_heights.empty()) {
        return;
    }

    if (doc_y_range_begin > doc_y_range_end) {
        std::swap(doc_y_range_begin, doc_y_range_end);
    }

    const size_t n = page_heights.size();
    if (accum_page_heights.size() != n) {
        float page_begin = 0.0f;
        for (size_t i = 0; i < n; i++) {
            float page_end = page_begin + page_heights[i];
            if (range_intersects(doc_y_range_begin, doc_y_range_end, page_begin, page_end)) {
                visible_pages.push_back(static_cast<int>(i));
            }
            page_begin = page_end;
        }
        return;
    }

    auto it = std::lower_bound(accum_page_heights.begin(), accum_page_heights.end(), doc_y_range_begin);
    size_t idx = static_cast<size_t>(it - accum_page_heights.begin());
    size_t start_idx = (idx > 0) ? (idx - 1) : 0;

    for (size_t i = start_idx; i < n; i++) {
        float page_begin = accum_page_heights[i];
        if (page_begin > doc_y_range_end) {
            break;
        }
        float page_end = page_begin + page_heights[i];
        if (range_intersects(doc_y_range_begin, doc_y_range_end, page_begin, page_end)) {
            visible_pages.push_back(static_cast<int>(i));
        }
    }
}

void Document::apply_pending_highlight_rects() {
    if (!has_pending_highlight_rects.load(std::memory_order_acquire)) {
        return;
    }

    std::vector<std::pair<std::string, std::vector<AbsoluteRect>>> computed;
    bool complete = false;
    {
        std::lock_guard guard(pending_highlight_rects_mutex);
        if (!has_pending_highlight_rects.load(std::memory_order_relaxed)) {
            return;
        }
        computed = std::move(pending_highlight_rects);
        pending_highlight_rects.clear();
        complete = pending_highlights_complete;
        pending_highlights_complete = false;
        has_pending_highlight_rects.store(false, std::memory_order_release);
    }

    if (!computed.empty() && !highlights.empty()) {
        std::unordered_map<std::string, std::vector<AbsoluteRect>> by_uuid;
        by_uuid.reserve(computed.size());
        for (auto& [uuid, rects] : computed) {
            by_uuid.emplace(std::move(uuid), std::move(rects));
        }
        for (auto& hl : highlights) {
            if (hl.highlight_rects.empty()) {
                auto it = by_uuid.find(hl.uuid);
                if (it != by_uuid.end()) {
                    hl.highlight_rects = it->second;
                }
            }
        }
    }

    if (complete) {
        are_highlights_loaded.store(true, std::memory_order_release);
    }
}

void Document::load_page_dimensions(bool force_load_now) {
    if (page_dimensions_loading_thread && page_dimensions_loading_thread->joinable()) {
        is_page_dimensions_loading_required = false;
        page_dimensions_loading_thread->join();
        page_dimensions_loading_thread.reset();
    }
    is_page_dimensions_loading_required = true;
    are_highlights_loaded = false;
    {
        std::lock_guard guard(pending_highlight_rects_mutex);
        pending_highlight_rects.clear();
        pending_highlights_complete = false;
        has_pending_highlight_rects.store(false, std::memory_order_release);
    }

    int n = num_pages();
    {
        std::lock_guard guard(page_dims_mutex);
        page_heights.clear();
        accum_page_heights.clear();
        page_widths.clear();
        page_labels.clear();

        // initially assume all pages have the same dimensions, correct these heights
        // when the background thread is done
        if (n > 0 && doc != nullptr) {
            PagelessDocumentRect bounds{};
            if (try_read_page_dims_and_label(context, doc, n / 2, &bounds, nullptr, 0)) {
                float acc_height = 0.0f;
                int height = bounds.y1 - bounds.y0;
                int width = bounds.x1 - bounds.x0;

                page_heights.reserve(n);
                accum_page_heights.reserve(n);
                page_widths.reserve(n);
                for (int i = 0; i < n; i++) {
                    page_heights.push_back(height);
                    accum_page_heights.push_back(acc_height);
                    page_widths.push_back(width);
                    acc_height += height;
                }
            }
            else {
                std::wcout << L"Error: could not load sample page dimensions\n";
            }
        }
    }

    load_document_metadata_from_db();

    std::vector<Highlight> highlights_snapshot = highlights;
    bool needs_pwd = document_needs_password;
    std::string pwd = correct_password;

    auto load_page_dimensions_function = [this, n, highlights_snapshot = std::move(highlights_snapshot), needs_pwd, pwd](bool is_async) {
        std::vector<float> accum_page_heights_;
        std::vector<float> page_heights_;
        std::vector<float> page_widths_;
        std::vector<std::wstring> page_labels_;
        const int N = 20;
        char label_buffer[N];

        // clone the main context for use in the background thread
        fz_context* context_ = fz_clone_context(context);
        fz_document* doc_ = open_document_with_file_name(context_, file_name);
        bool load_failed = (doc_ == nullptr);

        if (doc_ && needs_pwd && !pwd.empty()) {
            try_authenticate_password(context_, doc_, pwd.c_str());
        }

        if (!load_failed && n > 0) {
            accum_page_heights_.reserve(n);
            page_heights_.reserve(n);
            page_widths_.reserve(n);
            page_labels_.reserve(n);

            float acc_height_ = 0.0f;
            for (int i = 0; i < n; i++) {
                if (!is_page_dimensions_loading_required.load()) {
                    break;
                }
                PagelessDocumentRect page_rect{};
                if (!try_read_page_dims_and_label(context_, doc_, i, &page_rect, label_buffer, N)) {
                    load_failed = true;
                    break;
                }
                page_labels_.push_back(utf8_decode(label_buffer));
                if (page_labels_.back().size() == 0) {
                    page_labels_.back() = std::to_wstring(i + 1);
                }

                float page_height = page_rect.y1 - page_rect.y0;
                float page_width = page_rect.x1 - page_rect.x0;

                accum_page_heights_.push_back(acc_height_);
                page_heights_.push_back(page_height);
                page_widths_.push_back(page_width);
                acc_height_ += page_height;
            }
        }

        if (load_failed) {
            std::wcout << L"Error: could not load page dimensions\n";
        }
        else if (is_page_dimensions_loading_required.load()) {
            {
                std::lock_guard guard(page_dims_mutex);
                page_heights = std::move(page_heights_);
                accum_page_heights = std::move(accum_page_heights_);
                page_widths = std::move(page_widths_);
                page_labels = std::move(page_labels_);
            }
            emit load_progress();
        }

        std::vector<std::pair<std::string, std::vector<AbsoluteRect>>> computed_rects;
        if (!load_failed && doc_ && is_page_dimensions_loading_required.load()) {
            computed_rects.reserve(highlights_snapshot.size());
            for (const auto& hl : highlights_snapshot) {
                if (!is_page_dimensions_loading_required.load()) {
                    break;
                }
                std::deque<AbsoluteRect> char_rects;
                std::vector<AbsoluteRect> merged_rects;
                std::wstring hl_text;
                get_text_selection(context_, hl.selection_begin, hl.selection_end, !EXACT_HIGHLIGHT_SELECT, char_rects, hl_text, doc_);
                merge_selected_character_rects(char_rects, merged_rects, hl.type != '_');
                computed_rects.emplace_back(hl.uuid, std::move(merged_rects));
            }
            if (is_page_dimensions_loading_required.load()) {
                std::wstring paper_name = detect_paper_name(context_, doc_);
                std::lock_guard guard(paper_name_mutex);
                detected_paper_name = std::move(paper_name);
            }
        }

        try_drop_document(context_, doc_);
        fz_drop_context(context_);

        if (is_page_dimensions_loading_required.load()) {
            {
                std::lock_guard guard(pending_highlight_rects_mutex);
                pending_highlight_rects = std::move(computed_rects);
                pending_highlights_complete = true;
                has_pending_highlight_rects.store(true, std::memory_order_release);
            }
            if (is_async) {
                QMetaObject::invokeMethod(this, [this]() { apply_pending_highlight_rects(); }, Qt::QueuedConnection);
            }
            emit load_progress();
        }
    };

    if (force_load_now) {
        load_page_dimensions_function(false);
        apply_pending_highlight_rects();
    }
    else {
        page_dimensions_loading_thread = std::thread([load_page_dimensions_function]() {
            pthread_setname_np(pthread_self(), "sioyek-layout");
            load_page_dimensions_function(true);
        });
    }
    load_drawings_async();
}


AbsoluteRect Document::get_page_absolute_rect(int page) {
    std::lock_guard guard(page_dims_mutex);

    AbsoluteRect res({0, 0, 1, 1});

    if (page < 0 || static_cast<size_t>(page) >= page_widths.size() ||
        static_cast<size_t>(page) >= accum_page_heights.size() ||
        static_cast<size_t>(page) >= page_heights.size()) {
        return res;
    }

    res.x0 = -page_widths[page] / 2;
    res.x1 = page_widths[page] / 2;

    res.y0 = accum_page_heights[page];
    res.y1 = accum_page_heights[page] + page_heights[page];
    return res;
}

int Document::num_pages() {
    if (cached_num_pages.has_value()) {
        return cached_num_pages.value();
    }
    if (!doc) {
        return -1;
    }

    int pages = try_count_pages(context, doc);
    if (pages >= 0) {
        cached_num_pages = pages;
    }
    else {
        LOG(std::cerr << "could not count pages" << std::endl);
    }
    return pages;
}

DocumentManager::DocumentManager(fz_context* mupdf_context, DatabaseManager* db, CachedChecksummer* checksummer) :
    mupdf_context(mupdf_context),
    db_manager(db),
    checksummer(checksummer)
{
    //get_prev_path_hash_pairs(database, const std::string& path, std::vector<std::pair<std::wstring, std::wstring>>& out_pairs);
}


Document* DocumentManager::get_document(const std::wstring& path) {
    if (cached_documents.find(path) != cached_documents.end()) {
        return cached_documents.at(path);
    }
    Document* new_doc = new Document(mupdf_context, path, db_manager, checksummer);
    cached_documents[path] = new_doc;
    return new_doc;
}

const std::unordered_map<std::wstring, Document*>& DocumentManager::get_cached_documents() {
    return cached_documents;
}

void DocumentManager::delete_global_mark(char symbol) {
    for (auto [path, doc] : cached_documents) {
        doc->remove_mark(symbol);
    }
}


fz_stext_page* Document::get_stext_with_page_number(int page_number) {
    return get_stext_with_page_number(context, page_number);
}

fz_stext_page* Document::get_stext_with_page_number(fz_context* ctx, int page_number, fz_document* doc_) {
    // shouldn't cache when the request is coming from the worker thread
    // as the stext pages generated in the other thread is not usable in
    // main thread's context
    bool nocache = false;
    if (doc_ == nullptr) {
        doc_ = doc;
    }
    else {
        if (doc_ != doc) {
            nocache = true;
        }
    }

    const int MAX_CACHED_STEXT_PAGES = 10;

    if (!nocache) {
        for (size_t i = 0; i < cached_stext_pages.size(); i++) {
            if (cached_stext_pages[i].first == page_number) {
                fz_stext_page* hit = cached_stext_pages[i].second;
                if (i + 1 < cached_stext_pages.size()) {
                    auto entry = cached_stext_pages[i];
                    cached_stext_pages.erase(cached_stext_pages.begin() + i);
                    cached_stext_pages.push_back(entry);
                }
                return hit;
            }
        }
    }

    if (!doc_ || page_number < 0) {
        return nullptr;
    }

    fz_stext_page* stext_page = try_new_stext_page_preserve_images(ctx, doc_, page_number);
    if (!stext_page) {
        return nullptr;
    }

    if (stext_page != nullptr) {

        if (!nocache) {
            if (cached_stext_pages.size() == MAX_CACHED_STEXT_PAGES) {
                fz_drop_stext_page(ctx, cached_stext_pages[0].second);
                cached_stext_pages.erase(cached_stext_pages.begin());
            }
            cached_stext_pages.push_back(std::make_pair(page_number, stext_page));
        }
        return stext_page;
    }

    return nullptr;
}

int Document::get_page_offset() {
    return page_offset;
}

void Document::set_page_offset(int new_offset) {
    page_offset = new_offset;
}

DocumentRect Document::absolute_to_page_rect(AbsoluteRect abs_rect) {
    DocumentPos top_left = abs_rect.top_left().to_document(this);
    DocumentPos bottom_right = abs_rect.bottom_right().to_document(this);
    return DocumentRect(top_left, bottom_right, top_left.page);
}

DocumentPos Document::absolute_to_page_pos(AbsoluteDocumentPos absp) {

    std::lock_guard guard(page_dims_mutex);
    if (accum_page_heights.size() == 0) {
        return { 0, 0.0f, 0.0f };
    }

    int i = (std::lower_bound(
        accum_page_heights.begin(),
        accum_page_heights.end(), absp.y) - accum_page_heights.begin()) - 1;
    i = std::max(0, i);

    if (i < accum_page_heights.size()) {
        float acc_page_heights_i = accum_page_heights[i];
        float page_width = page_widths[i];
        float remaining_y = absp.y - acc_page_heights_i;

        return { i, page_width / 2 + absp.x, remaining_y };
    }
    else {
        return { -1, 0.0f, 0.0f };
    }
}

DocumentPos Document::absolute_to_page_pos_uncentered(AbsoluteDocumentPos absolute_pos) {
    return absolute_to_page_pos(absolute_pos);
}

QStandardItemModel* Document::get_toc_model() {
    if (!cached_toc_model) {
        if (USE_PAGE_LABELS_IN_TABLE_OF_CONTENTS) {
            std::vector<std::wstring> labels;
            {
                std::lock_guard guard(page_dims_mutex);
                labels = page_labels;
            }
            cached_toc_model = get_model_from_toc(get_toc(), labels);
        }
        else {
            cached_toc_model = get_model_from_toc(get_toc(), {});
        }
    }
    return cached_toc_model;
}


int Document::get_offset_page_number(float y_offset) {
    std::lock_guard guard(page_dims_mutex);

    if (accum_page_heights.size() == 0) {
        return -1;
    }

    auto it = std::lower_bound(accum_page_heights.begin(), accum_page_heights.end(), y_offset);

    // std::lower_bound returns an iterator pointing to the first element of the vector not less than y_offset,
    // but we are looking for the last element of vector that is less than y_offset
    if (it > accum_page_heights.begin()) {
        it--;
    }

    return (it - accum_page_heights.begin());
}

void Document::apply_pending_index_results() {
    if (!has_pending_index_results.load(std::memory_order_acquire)) {
        return;
    }

    std::lock_guard guard(document_indexing_mutex);
    if (!has_pending_index_results.load(std::memory_order_relaxed)) {
        return;
    }
    if (has_pending_super_fast_index) {
        super_fast_search_index = std::move(pending_super_fast_search_index);
        super_fast_page_begin_indices = std::move(pending_super_fast_page_begin_indices);
        pending_super_fast_search_index.clear();
        pending_super_fast_page_begin_indices.clear();
        super_fast_search_index_ready.store(true, std::memory_order_release);
        has_pending_super_fast_index = false;
    }
    if (has_pending_created_toc) {
        for (auto* node : created_top_level_toc_nodes) {
            clear_toc_node(node);
        }
        created_top_level_toc_nodes = std::move(pending_created_top_level_toc_nodes);
        pending_created_top_level_toc_nodes.clear();
        has_pending_created_toc = false;
    }
    has_pending_index_results.store(false, std::memory_order_release);
}

void Document::index_document() {
    int n = num_pages();

    if (this->document_indexing_thread.has_value()) {
        stop_indexing();
        if (this->document_indexing_thread->joinable()) {
            this->document_indexing_thread.value().join();
        }
        this->document_indexing_thread.reset();
    }

    is_document_indexing_required = true;
    is_indexing = true;
    bool needs_pwd = document_needs_password;
    std::string pwd = correct_password;
    bool should_create_toc = CREATE_TABLE_OF_CONTENTS_IF_NOT_EXISTS && top_level_toc_nodes.empty();

    this->document_indexing_thread = std::thread([this, n, needs_pwd, pwd, should_create_toc]() {
        pthread_setname_np(pthread_self(), "sioyek-index");
        std::vector<IndexedData> local_generic_data;
        std::map<std::wstring, IndexedData> local_reference_data;
        std::map<std::wstring, std::vector<IndexedData>> local_equation_data;

        std::wstring local_super_fast_search_index;
        std::vector<int> local_page_begin_indices;

        std::vector<TocNode*> toc_stack;
        std::vector<TocNode*> top_level_nodes;
        int num_added_toc_entries = 0;

        fz_context* context_ = fz_clone_context(context);
        fz_document* doc_ = open_document_with_file_name(context_, file_name);

        if (doc_ && needs_pwd && !pwd.empty()) {
            try_authenticate_password(context_, doc_, pwd.c_str());
        }

        if (!doc_ && n > 0) {
            std::wcout << L"There was an error in indexing thread.\n";
        }
        else if (doc_) {
            for (int i = 0; i < n; i++) {
                // when we close a document before its indexing is finished, we should stop indexing as soon as posible
                if (!is_document_indexing_required) {
                    break;
                }

                // we don't use get_stext_with_page_number here on purpose because it would lead to many unnecessary allocations
                fz_stext_page* stext_page = try_new_stext_page(context_, doc_, i);
                if (!stext_page) {
                    continue;
                }

                std::vector<fz_stext_char*> flat_chars;
                get_flat_chars_from_stext_page(stext_page, flat_chars);

                if (SUPER_FAST_SEARCH) {
                    flat_char_prism2(flat_chars, i, local_super_fast_search_index, local_page_begin_indices);
                }

                index_references(stext_page, i, local_reference_data);
                index_equations(flat_chars, i, local_equation_data);
                index_generic(flat_chars, i, local_generic_data);

                // if the document doesn't have table of contents, try to create one
                if (should_create_toc) {
                    if (num_added_toc_entries < MAX_CREATED_TABLE_OF_CONTENTS_SIZE) {
                        num_added_toc_entries += add_stext_page_to_created_toc(stext_page, i, toc_stack, top_level_nodes);
                    }
                }

                fz_drop_stext_page(context_, stext_page);
            }
        }

        try_drop_document(context_, doc_);
        fz_drop_context(context_);

        if (!is_document_indexing_required) {
            for (auto* node : top_level_nodes) {
                clear_toc_node(node);
            }
            is_indexing = false;
            return;
        }

        {
            std::lock_guard guard(document_indexing_mutex);

            reference_indices = std::move(local_reference_data);
            equation_indices = std::move(local_equation_data);
            generic_indices = std::move(local_generic_data);

            if (SUPER_FAST_SEARCH) {
                pending_super_fast_search_index = std::move(local_super_fast_search_index);
                pending_super_fast_page_begin_indices = std::move(local_page_begin_indices);
                has_pending_super_fast_index = true;
            }

            for (auto* node : pending_created_top_level_toc_nodes) {
                clear_toc_node(node);
            }
            pending_created_top_level_toc_nodes = std::move(top_level_nodes);
            has_pending_created_toc = true;
            has_pending_index_results.store(true, std::memory_order_release);
        }

        is_indexing = false;
        if (is_document_indexing_required) {
            QMetaObject::invokeMethod(this, [this]() { apply_pending_index_results(); }, Qt::QueuedConnection);
            emit load_progress();
        }
    });
    //thread.detach();
}

void Document::stop_indexing() {
    is_document_indexing_required = false;
}



std::vector<IndexedData> Document::find_reference_with_string(std::wstring reference_name, int page_number) {
    if (reference_name.size() > 1 && reference_name[0] == '[') {
        reference_name = reference_name.substr(1, reference_name.size() - 2);
    }

    std::lock_guard guard(document_indexing_mutex);
    auto it = reference_indices.find(reference_name);
    if (it != reference_indices.end()) {
        return { it->second };
    }

    return {};
}

std::vector<IndexedData> Document::find_equation_with_string(std::wstring equation_name, int page_number) {
    if (equation_name.size() > 1 && (equation_name[0] == '(' || equation_name[0] == '[')) {
        equation_name = equation_name.substr(1, equation_name.size() - 2);
    }

    std::lock_guard guard(document_indexing_mutex);
    auto it = equation_indices.find(equation_name);
    if (it != equation_indices.end()) {
        const std::vector<IndexedData>& equations = it->second;
        int min_distance = 10000;
        std::optional<IndexedData> res = {};

        for (const auto& index : equations) {
            int distance = std::abs(index.page - page_number);

            if (distance < min_distance) {
                min_distance = distance;
                res = index;
            }
        }

        if (res) {
            return { res.value() };
        }
    }

    return {};
}

std::vector<IndexedData> Document::find_generic_with_string(std::wstring equation_name, int page_number) {
    QString qtext = QString::fromStdWString(equation_name);

    std::vector<IndexedData> res;

    QStringList parts = qtext.split(' ');
    if (parts.size() == 2) {
        std::wstring type = parts.at(0).toStdWString();
        std::wstring ref = parts.at(1).toStdWString();

        std::vector<DocumentPos> positions = find_generic_locations(type, ref);
        for (auto pos : positions) {
            IndexedData index;
            index.page = pos.page;
            index.text = equation_name;
            index.y_offset = pos.y;
            res.push_back(index);
        }
    }
    return res;
}


std::optional<std::wstring> Document::get_equation_text_at_position(
    const std::vector<fz_stext_char*>& flat_chars,
    PagelessDocumentPos position,
    std::pair<int,
    int>* out_range) {


    std::wregex regex(L"\\([0-9]+(\\.[0-9]+)*\\)");
    std::optional<std::wstring> match = get_regex_match_at_position(regex, flat_chars, position, out_range);

    if (match) {
        return match.value().substr(1, match.value().size() - 2);
    }
    else {
        return {};
    }
}

std::optional<std::wstring> Document::get_regex_match_at_position(const std::wregex& regex, const std::vector<fz_stext_char*>& flat_chars, PagelessDocumentPos pos, std::pair<int, int>* out_range) {
    std::vector<std::pair<int, int>> match_ranges;
    std::vector<std::wstring> match_texts;

    find_regex_matches_in_stext_page(flat_chars, regex, match_ranges, match_texts);

    for (size_t i = 0; i < match_ranges.size(); i++) {
        auto [start_index, end_index] = match_ranges[i];
        for (int index = start_index; index <= end_index; index++) {
            if (rect_from_quad(flat_chars[index]->quad).contains(pos)) {
                if (out_range) {
                    *out_range = std::make_pair(start_index, end_index);
                }

                return match_texts[i];
            }
        }
    }
    return {};
}

std::vector<DocumentPos> Document::find_generic_locations(const std::wstring& type, const std::wstring& name) {
    std::vector<std::pair<int, DocumentPos>> pos_scores;

    {
        std::lock_guard guard(document_indexing_mutex);
        for (size_t i = 0; i < generic_indices.size(); i++) {
            std::vector<std::wstring> parts = split_whitespace(generic_indices[i].text);

            if (parts.size() == 2) {
                const std::wstring& current_type = parts[0];
                const std::wstring& current_name = parts[1];

                if (current_name == name) {
                    int score = type_name_similarity_score(current_type, type);
                    DocumentPos pos{ generic_indices[i].page, 0, generic_indices[i].y_offset };
                    pos_scores.push_back(std::make_pair(score, pos));
                }
            }
        }
    }

    auto  by_score = [](std::pair<int, DocumentPos> const& a, std::pair<int, DocumentPos> const& b) {
        return a.first < b.first;
    };

    std::sort(pos_scores.begin(), pos_scores.end(), by_score);

    std::vector<DocumentPos> res;
    res.reserve(pos_scores.size());
    for (int i = static_cast<int>(pos_scores.size()) - 1; i >= 0; i--) {
        res.push_back(pos_scores[i].second);
    }
    return res;
}

bool Document::can_use_highlights() {
    if (has_pending_highlight_rects.load(std::memory_order_acquire)) {
        apply_pending_highlight_rects();
    }
    return are_highlights_loaded.load(std::memory_order_acquire);
}

std::optional<std::pair<std::wstring, std::wstring>> Document::get_generic_link_name_at_position(
    const std::vector<fz_stext_char*>& flat_chars,
    PagelessDocumentPos position,
    std::pair<int,
    int>* out_range) {

    std::wregex regex(L"[a-zA-Z]{3,}(\\.){0,1}[ \t]+[0-9]+(\\.[0-9]+)*");
    std::optional<std::wstring> match_string = get_regex_match_at_position(regex, flat_chars, position, out_range);
    if (match_string) {
        std::vector<std::wstring> parts = split_whitespace(match_string.value());
        if (parts.size() != 2) {
            return {};
        }
        else {
            std::wstring type = parts[0];
            std::wstring name = parts[1];
            return std::make_pair(type, name);
        }
    }

    else {
        return {};
    }

    return {};
}

std::optional<std::wstring> Document::get_reference_text_at_position(const std::vector<fz_stext_char*>& flat_chars, PagelessDocumentPos position, std::pair<int, int>* out_range) {

    char start_char = '[';
    char end_char = ']';
    char delim = ',';

    bool reached = false; // true when we reach selected character
    bool started = false; // true when we reach [
    bool done = false; // true when whe reach a delimeter after the click location
    //	for example suppose we click here in  [124,253,432]
    //                                              ^      
    // then `done` will be true when we reach the second comma

    std::wstring selected_text = L"";

    int index = -1;
    int begin_index = -1;
    int end_index = -1;

    for (auto ch : flat_chars) {
        index++;

        if (rect_from_quad(ch->quad).contains(position)) {
            if (started) {
                reached = true;
            }
        }
        if (ch->c == start_char) {
            started = true;
            continue;
        }

        if (started && reached && (ch->c == delim)) {
            done = true;
            continue;
        }
        if (started && reached && (ch->c == end_char)) {
            if (out_range) {
                *out_range = std::make_pair(begin_index, end_index);
            }
            return selected_text;
        }
        if (started && (!reached) && (ch->c == end_char)) {
            started = false;
            selected_text.clear();
            begin_index = index;
        }

        if (started && (!done)) {
            if (ch->c != ' ') {
                if (selected_text.size() == 0) {
                    begin_index = index;
                }
                selected_text.push_back(ch->c);
                end_index = index;
            }
        }

        if ((started) && (!reached) && (ch->c == delim)) {
            selected_text.clear();
            begin_index = index;
        }

    }

    return {};
}

void get_matches(std::wstring haystack, const std::wregex& reg, std::vector<std::pair<int, int>>& indices) {
    for (std::wsregex_iterator it(haystack.cbegin(), haystack.cend(), reg), end; it != end; ++it) {
        const std::wsmatch& match = *it;
        int start_index = static_cast<int>(match.position());
        int end_index = start_index + static_cast<int>(match.length());
        indices.push_back(std::make_pair(start_index, end_index));
    }
}

std::optional<std::wstring> Document::get_text_at_position(const std::vector<fz_stext_char*>& flat_chars, PagelessDocumentPos position){

    std::wstring selected_string;
    bool reached = false;

    for (auto ch : flat_chars) {
        if (iswspace(ch->c) || (ch->next == nullptr)) {
            if (reached) {
                return selected_string;
            }
            selected_string.clear();
        }
        else {
            selected_string.push_back(ch->c);
        }
        if (rect_from_quad(ch->quad).contains(position)) {
            reached = true;
        }
    }


    return {};
}

std::wstring clean_bib_string_quotations(std::wstring bib_string){
    size_t start_index = bib_string.find(L"“");
    size_t end_index = bib_string.find(L"”");
    if ((start_index != std::wstring::npos) && (end_index != std::wstring::npos) && (end_index > start_index)) {
        if ((end_index - start_index) > bib_string.size() / 2) {
            return bib_string.substr(start_index + 1, end_index - start_index - 1);
        }
    }
    return bib_string;
}

std::optional<std::wstring> Document::get_paper_name_at_position(const std::vector<fz_stext_char*>& flat_chars, PagelessDocumentPos position) {
    std::wstring selected_string = L"";
    bool reached = false;

    for (auto ch : flat_chars) {
        if (ch->c == '.') {
            if (!reached) {
                selected_string = L"";
            }
            else {
                return clean_bib_string_quotations(selected_string);
            }
        }

        if (rect_from_quad(ch->quad).contains(position)) {
            reached = true;
        }
        if ((ch->c == '-') && (ch->next == nullptr)) continue;

        if (ch->c != '.') {
            selected_string.push_back(ch->c);
        }
        if (ch->next == nullptr) {
            selected_string.push_back(' ');
        }

    }

    return {};
}

fz_pixmap* Document::get_small_pixmap(int page) {
    for (auto [cached_page, pixmap] : cached_small_pixmaps) {
        if (cached_page == page) {
            return pixmap;
        }
    }
    if (!doc || page < 0) return nullptr;

    fz_pixmap* res = try_new_small_pixmap(context, doc, page, SMALL_PIXMAP_SCALE);
    if (!res) return nullptr;
    cached_small_pixmaps.push_back(std::make_pair(page, res));
    unsigned int SMALL_PIXMAP_CACHE_SIZE = 5;

    if (cached_small_pixmaps.size() > SMALL_PIXMAP_CACHE_SIZE) {
        fz_drop_pixmap(context, cached_small_pixmaps[0].second);
        cached_small_pixmaps.erase(cached_small_pixmaps.begin());
    }

    return res;
}

void Document::get_text_selection(AbsoluteDocumentPos selection_begin,
    AbsoluteDocumentPos selection_end,
    bool is_word_selection, // when in word select mode, we select entire words even if the range only partially includes the word
    std::deque<AbsoluteRect>& selected_characters,
    std::wstring& selected_text) {
    get_text_selection(context, selection_begin, selection_end, is_word_selection, selected_characters, selected_text);
}

std::wstring Document::get_raw_text_selection(AbsoluteDocumentPos selection_begin, AbsoluteDocumentPos selection_end) {
    DocumentPos page_pos1 = absolute_to_page_pos_uncentered(selection_begin);
    DocumentPos page_pos2 = absolute_to_page_pos_uncentered(selection_end);

    fz_stext_page* page = get_stext_with_page_number(page_pos1.page);
    fz_stext_char* closest_char_to_begin = nullptr;
    float closest_char_to_begin_distance = 1000000;
    fz_stext_char* closest_char_to_end = nullptr;
    float closest_char_to_end_distance = 1000000;

    for (auto [block, line, chr] : PageIterator(page)) {
        fz_rect rect = fz_rect_from_quad(chr->quad);
        float center_x = (rect.x0 + rect.x1) / 2;
        float center_y = (rect.y0 + rect.y1) / 2;
        DocumentPos docpos = DocumentPos{ page_pos1.page, center_x, center_y };
        float begin_distance = std::abs(docpos.x - page_pos1.x) + std::abs(docpos.y - page_pos1.y);
        float end_distance = std::abs(docpos.x - page_pos2.x) + std::abs(docpos.y - page_pos2.y);
        if (begin_distance < closest_char_to_begin_distance) {
            closest_char_to_begin = chr;
            closest_char_to_begin_distance = begin_distance;
        }

        if (end_distance < closest_char_to_end_distance) {
            closest_char_to_end = chr;
            closest_char_to_end_distance = end_distance;
        }
    }

    std::wstring result;
    bool reached_begin = false;
    for (auto [block, line, chr] : PageIterator(page)) {
        if (chr == closest_char_to_end) break;
        if (chr == closest_char_to_begin) {
            reached_begin = true;
        }
        if (reached_begin) {
            result.push_back(chr->c);
            if (chr->next == nullptr) {
                result.push_back('\n');
            }
        }
    }
    return result;

}

void Document::get_line_selection(AbsoluteDocumentPos selection_begin,
    AbsoluteDocumentPos selection_end,
    std::deque<AbsoluteRect>& selected_characters,
    std::wstring& selected_text) {

    selected_characters.clear();
    selected_text.clear();

    DocumentPos begin_doc_pos = selection_begin.to_document(this);
    DocumentPos end_doc_pos = selection_end.to_document(this);

    bool begun = false;

    fz_point begin_fz_point = { begin_doc_pos.x, begin_doc_pos.y };
    fz_point end_fz_point = { end_doc_pos.x, end_doc_pos.y };

    fz_stext_page* begin_page = get_stext_with_page_number(begin_doc_pos.page);
    fz_stext_page* end_page = get_stext_with_page_number(end_doc_pos.page);

    int begin_index, end_index;
    fz_stext_line* closest_line_to_begin = find_closest_line_to_document_point(begin_page, begin_fz_point, &begin_index);
    fz_stext_line* closest_line_to_end = find_closest_line_to_document_point(end_page, end_fz_point, &end_index);

    if ((begin_doc_pos.page == end_doc_pos.page && begin_index > end_index)) {
        std::swap(closest_line_to_begin, closest_line_to_end);
    }
    else if (begin_doc_pos.page > end_doc_pos.page) {
        std::swap(closest_line_to_begin, closest_line_to_end);
        std::swap(begin_doc_pos, end_doc_pos);
    }

    for (int page_number = begin_doc_pos.page; page_number <= end_doc_pos.page; page_number++) {


        fz_stext_page* stext_page = get_stext_with_page_number(page_number);

        if (closest_line_to_begin == nullptr || closest_line_to_end == nullptr) return;
        if (!stext_page) continue;

        float page_half_width = 0.0f;
        float page_accum_y = 0.0f;
        {
            std::lock_guard guard(page_dims_mutex);
            if (page_number >= 0 && static_cast<size_t>(page_number) < accum_page_heights.size()) {
                page_accum_y = accum_page_heights[page_number];
            }
            if (page_number >= 0 && static_cast<size_t>(page_number) < page_widths.size()) {
                page_half_width = page_widths[page_number] / 2;
            }
        }

        LL_ITER(block, stext_page->first_block) {
            if (block->type == FZ_STEXT_BLOCK_TEXT) {
                LL_ITER(line, block->u.t.first_line) {
                    if (line == closest_line_to_begin) {
                        begun = true;
                    }

                    if (begun) {
                        for (fz_stext_char* chr = line->first_char; chr; chr = chr->next) {
                            PagelessDocumentRect cr = rect_from_quad(chr->quad);
                            selected_characters.push_back(AbsoluteRect(fz_rect{
                                cr.x0 - page_half_width,
                                cr.y0 + page_accum_y,
                                cr.x1 - page_half_width,
                                cr.y1 + page_accum_y
                            }));
                            selected_text.push_back(chr->c);
                        }
                    }

                    if (line == closest_line_to_end) {
                        return;
                    }
                }
            }
        }

    }

}

void Document::get_text_selection(fz_context* ctx, AbsoluteDocumentPos selection_begin,
    AbsoluteDocumentPos selection_end,
    bool is_word_selection,
    std::deque<AbsoluteRect>& selected_characters,
    std::wstring& selected_text,
    fz_document* doc_) {

    selected_characters.clear();
    selected_text.clear();

    if (doc_ == nullptr) {
        doc_ = doc;
    }


    DocumentPos page_pos1 = absolute_to_page_pos_uncentered(selection_begin);
    DocumentPos page_pos2 = absolute_to_page_pos_uncentered(selection_end);

    int page_begin, page_end;
    fz_point page_point1;
    fz_point page_point2;

    page_begin = page_pos1.page;
    page_end = page_pos2.page;
    page_point1.x = page_pos1.x;
    page_point2.x = page_pos2.x;
    page_point1.y = page_pos1.y;
    page_point2.y = page_pos2.y;

    if ((page_begin == -1) || (page_end == -1)) {
        return;
    }

    if (page_end < page_begin) {
        std::swap(page_begin, page_end);
        std::swap(page_point1, page_point2);
    }

    selected_text.clear();

    bool word_selecting = false;
    bool selecting = false;
    if (is_word_selection) {
        selecting = true;
    }

    for (int i = page_begin; i <= page_end; i++) {

        // for now, let's assume there is only one page
        fz_stext_page* stext_page = get_stext_with_page_number(ctx, i, doc_);
        auto drop_text = [ctx](fz_stext_page* page) { fz_drop_stext_page(ctx, page); };
        std::unique_ptr<fz_stext_page, decltype(drop_text)> uncached_page(
            (doc_ && doc_ != this->doc) ? stext_page : nullptr, drop_text);
        if (!stext_page) continue;

        std::vector<fz_stext_char*> flat_chars;
        get_flat_chars_from_stext_page(stext_page, flat_chars);


        float page_half_width = 0.0f;
        float page_accum_y = 0.0f;
        {
            std::lock_guard guard(page_dims_mutex);
            if (i >= 0 && static_cast<size_t>(i) < accum_page_heights.size()) {
                page_accum_y = accum_page_heights[i];
            }
            if (i >= 0 && static_cast<size_t>(i) < page_widths.size()) {
                page_half_width = page_widths[i] / 2;
            }
        }
        auto char_to_absolute = [page_half_width, page_accum_y](const fz_quad& quad) {
            PagelessDocumentRect cr = rect_from_quad(quad);
            return AbsoluteRect(fz_rect{
                cr.x0 - page_half_width,
                cr.y0 + page_accum_y,
                cr.x1 - page_half_width,
                cr.y1 + page_accum_y
            });
        };

        int location_index1 = 0;
        int location_index2 = 0;
        fz_stext_char* char_begin = nullptr;
        fz_stext_char* char_end = nullptr;
        if (i == page_begin) {
            char_begin = find_closest_char_to_document_point(flat_chars, page_point1, &location_index1);
        }
        if (i == page_end) {
            char_end = find_closest_char_to_document_point(flat_chars, page_point2, &location_index2);
        }

        if (char_begin == char_end && (!is_word_selection) && (char_begin != nullptr)) {
            selected_text.push_back(char_begin->c);
            selected_characters.push_back(char_to_absolute(char_begin->quad));
            return;
        }

        if (flat_chars.size() > 0) {
            if (char_begin == nullptr) {
                char_begin = flat_chars[0];
            }
            if (char_end == nullptr) {
                char_end = flat_chars[flat_chars.size() - 1];
            }
        }

        if ((char_begin == nullptr) || (char_end == nullptr)) {
            return;
        }

        while ((char_begin->c == ' ') && (char_begin->next != nullptr)) {
            char_begin = char_begin->next;
        }

        if (char_begin && char_end) {
            // swap the locations if end happends before begin
            if (page_begin == page_end && location_index1 > location_index2) {
                std::swap(char_begin, char_end);
            }
        }


        for (auto current_char : flat_chars) {
            if (!is_word_selection) {
                if (current_char == char_begin) {
                    selecting = true;
                }
                //if (current_char == char_end) {
                //	selecting = false;
                //}
            }
            else {
                if (word_selecting == false && is_separator(char_begin, current_char)) {
                    selected_text.clear();
                    selected_characters.clear();
                    continue;
                }
                if (current_char == char_begin) {
                    word_selecting = true;
                }
                if (current_char == char_end) {
                    selecting = false;
                }
                if (word_selecting == true && is_separator(char_end, current_char) && selecting == false) {
                    word_selecting = false;
                    return;
                }
            }

            if (selecting || word_selecting) {
                if (!(current_char->c == ' ' && selected_text.size() == 0)) {
                    selected_text.push_back(current_char->c);
                    selected_characters.push_back(char_to_absolute(current_char->quad));
                }
                if (current_char->next == nullptr) {
                    if (current_char->c != '-')
                    {
                        selected_text.push_back(' ');
                        if (is_word_selection) {
                            if (!word_selecting) {
                                selected_text.clear();
                                selected_characters.clear();
                            }
                            else if (!selecting){
                                return;
                            }
                        }
                    }
                    else {
                        selected_text.pop_back();
                    }
                }

            }
            if (!is_word_selection) {
                if (current_char == char_end) {
                    selecting = false;
                }
            }
        }
    }
}

void Document::get_pdf_annotations(std::vector<BookMark>& pdf_bookmarks, std::vector<Highlight>& pdf_highlights, std::vector<FreehandDrawing>& pdf_drawings) {
    if (!doc) return;
    int n_pages = num_pages();
    for (int p = 0; p < n_pages; p++) {
        fz_page* page = nullptr;
        pdf_page* pdf_page_ptr = nullptr;
        if (!try_load_page_and_pdf_page(context, doc, p, &page, &pdf_page_ptr)) {
            continue;
        }

        pdf_annot* annot = try_first_annot(context, pdf_page_ptr);
        while (annot) {
            enum pdf_annot_type annot_type = PDF_ANNOT_UNKNOWN;
            if (!try_get_annot_type(context, annot, &annot_type)) {
                break;
            }

            if (annot_type == pdf_annot_type::PDF_ANNOT_INK) {
                int num_strokes = 0;
                int n_channels = 0;
                float color[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                float thickness = 0.0f;
                if (try_get_ink_annot_header(context, annot, &num_strokes, &n_channels, color, &thickness)) {
                    char type = get_highlight_color_type(color);
                    for (int stroke_index = 0; stroke_index < num_strokes; stroke_index++) {
                        int vertex_count = 0;
                        if (!try_get_ink_stroke_count(context, annot, stroke_index, &vertex_count)) {
                            continue;
                        }
                        FreehandDrawing drawing;
                        drawing.type = type;
                        drawing.points.reserve(vertex_count > 0 ? static_cast<size_t>(vertex_count) : 0);

                        for (int vertex_index = 0; vertex_index < vertex_count; vertex_index++) {
                            fz_point vertex{};
                            if (!try_get_ink_stroke_vertex(context, annot, stroke_index, vertex_index, &vertex)) {
                                break;
                            }
                            FreehandDrawingPoint point;
                            DocumentPos docpos;
                            docpos.page = p;
                            docpos.x = vertex.x;
                            docpos.y = vertex.y;
                            point.pos = document_to_absolute_pos(docpos);
                            point.thickness = thickness;
                            drawing.points.push_back(point);
                        }
                        pdf_drawings.push_back(std::move(drawing));
                    }
                }
            }
            if (annot_type == pdf_annot_type::PDF_ANNOT_TEXT) {
                PagelessDocumentRect rect{};
                const char* txt = nullptr;
                if (try_get_text_annot(context, annot, &rect, &txt)) {
                    AbsoluteRect absrect = to_absolute(p, rect);
                    BookMark new_bookmark;
                    new_bookmark.description = txt ? utf8_decode(txt) : std::wstring();
                    new_bookmark.y_offset_ = (absrect.y0 + absrect.y1) / 2;
                    new_bookmark.begin_x = (absrect.x0 + absrect.x1) / 2;
                    new_bookmark.begin_y = new_bookmark.y_offset_;
                    pdf_bookmarks.push_back(std::move(new_bookmark));
                }
            }

            if (annot_type == pdf_annot_type::PDF_ANNOT_FREE_TEXT) {
                PagelessDocumentRect rect{};
                const char* txt = nullptr;
                const char* font_name_ptr = nullptr;
                float font_size = 0.0f;
                int n_channels = 0;
                float color[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                if (try_get_freetext_annot(context, annot, &rect, &txt, &font_name_ptr, &font_size, &n_channels, color)) {
                    AbsoluteRect absrect = to_absolute(p, rect);
                    BookMark new_bookmark;
                    new_bookmark.description = txt ? utf8_decode(txt) : std::wstring();
                    new_bookmark.y_offset_ = absrect.y0;
                    new_bookmark.begin_x = absrect.x0;
                    new_bookmark.begin_y = absrect.y0;
                    new_bookmark.end_x = absrect.x1;
                    new_bookmark.end_y = absrect.y1;
                    new_bookmark.font_face = font_name_ptr ? utf8_decode(font_name_ptr) : std::wstring();
                    new_bookmark.font_size = font_size;
                    new_bookmark.color[0] = color[0];
                    new_bookmark.color[1] = color[1];
                    new_bookmark.color[2] = color[2];

                    pdf_bookmarks.push_back(std::move(new_bookmark));
                }
            }

            if ((annot_type == pdf_annot_type::PDF_ANNOT_HIGHLIGHT) || (annot_type == pdf_annot_type::PDF_ANNOT_UNDERLINE) || (annot_type == pdf_annot_type::PDF_ANNOT_STRIKE_OUT)) {
                int num_quads = 0;
                fz_quad first_vertex{};
                fz_quad last_vertex{};
                const char* txt = nullptr;
                int n_channels = -1;
                float color[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                if (try_get_highlight_annot(context, annot, &num_quads, &first_vertex, &last_vertex, &txt, &n_channels, color) && num_quads > 0) {
                    DocumentPos begin_pos, end_pos;
                    begin_pos.page = p;
                    begin_pos.x = first_vertex.ul.x;
                    begin_pos.y = (first_vertex.ul.y + first_vertex.ll.y) / 2;
                    end_pos.page = p;
                    end_pos.x = last_vertex.ur.x;
                    end_pos.y = (last_vertex.ur.y + last_vertex.lr.y) / 2;

                    AbsoluteDocumentPos begin_abspos = document_to_absolute_pos(begin_pos);
                    AbsoluteDocumentPos end_abspos = document_to_absolute_pos(end_pos);

                    Highlight new_highlight;
                    new_highlight.selection_begin = begin_abspos;
                    new_highlight.selection_end = end_abspos;
                    new_highlight.text_annot = txt ? utf8_decode(txt) : std::wstring();
                    new_highlight.type = get_highlight_color_type(color);

                    if (annot_type == pdf_annot_type::PDF_ANNOT_UNDERLINE) {
                        new_highlight.type = new_highlight.type + 'A' - 'a';
                    }
                    if (annot_type == pdf_annot_type::PDF_ANNOT_STRIKE_OUT) {
                        new_highlight.type = '_';
                    }

                    pdf_highlights.push_back(std::move(new_highlight));
                }
            }
            annot = try_next_annot(context, annot);
        }

        try_drop_page(context, page);
    }
}

void Document::import_annotations() {
    std::vector<BookMark> pdf_bookmarks;
    std::vector<Highlight> pdf_highlights;
    std::vector<FreehandDrawing> pdf_drawings;

    get_pdf_annotations(pdf_bookmarks, pdf_highlights, pdf_drawings);


    //           int count[1] = { static_cast<int>(points.size()) };
       //		pdf_set_annot_border(context, drawing_annot, drawing.points[0].thickness);
       //		pdf_set_annot_ink_list(context, drawing_annot, 1, count, &points[0]);
       //		pdf_update_annot(context, drawing_annot);
       //	}
    for (auto bookmark : pdf_bookmarks) {
        if (is_bookmark_new(bookmark)) {

            if (bookmark.end_y > 0) { // it is a freetext bookmark
                AbsoluteRect absrect;
                absrect.x0 = bookmark.begin_x;
                absrect.x1 = bookmark.end_x;
                absrect.y0 = bookmark.begin_y;
                absrect.y1 = bookmark.end_y;
                add_freetext_bookmark_with_color(bookmark.description, absrect, bookmark.color, bookmark.font_size);
            }
            else {
                add_marked_bookmark(bookmark.description, { bookmark.begin_x, bookmark.begin_y });
            }
        }
    }
    for (auto highlight : pdf_highlights) {
        if (is_highlight_new(highlight)) {
            add_highlight(highlight.text_annot, highlight.selection_begin, highlight.selection_end, highlight.type);
        }
    }
    for (auto drawing : pdf_drawings) {
        if (is_drawing_new(drawing)) {
            add_freehand_drawing(drawing);
        }
    }
}

struct PdfOutlineResult {
    pdf_obj* first = nullptr;
    pdf_obj* last = nullptr;
    int count = 0;
};

PdfOutlineResult build_pdf_outline_tree(
    fz_context* ctx,
    pdf_document* pdf_doc,
    pdf_obj* parent_dict,
    const std::vector<EncodedOutlineNode>& nodes,
    int page_count)
{
    PdfOutlineResult result;
    if (nodes.empty()) {
        return result;
    }

    pdf_obj* prev_obj = nullptr;

    for (const EncodedOutlineNode& node : nodes) {
        pdf_obj* item_dict = pdf_add_new_dict(ctx, pdf_doc, 8);

        // Set /Parent
        pdf_dict_put(ctx, item_dict, PDF_NAME(Parent), parent_dict);

        // Set /Title (pre-encoded outside fz_try to avoid live std::string across longjmp)
        pdf_dict_put_text_string(ctx, item_dict, PDF_NAME(Title), node.title_utf8.c_str());

        // Set /Dest
        if (node.page >= 0 && node.page < page_count) {
            pdf_obj* page_obj = pdf_lookup_page_obj(ctx, pdf_doc, node.page);
            if (page_obj) {
                fz_matrix page_ctm;
                pdf_page_obj_transform(ctx, page_obj, nullptr, &page_ctm);
                fz_point destination = fz_transform_point_xy(node.x, node.y, page_ctm);

                pdf_obj* dest = pdf_new_array(ctx, pdf_doc, 5);
                pdf_array_push(ctx, dest, page_obj);
                pdf_array_push(ctx, dest, PDF_NAME(XYZ));
                pdf_array_push_real(ctx, dest, destination.x);
                pdf_array_push_real(ctx, dest, destination.y);
                pdf_array_push(ctx, dest, PDF_NULL);
                pdf_dict_put_drop(ctx, item_dict, PDF_NAME(Dest), dest);
            }
        }

        // Recursively build children
        PdfOutlineResult child_res = build_pdf_outline_tree(ctx, pdf_doc, item_dict, node.children, page_count);
        if (child_res.first) {
            pdf_dict_put(ctx, item_dict, PDF_NAME(First), child_res.first);
            pdf_dict_put(ctx, item_dict, PDF_NAME(Last), child_res.last);
            pdf_dict_put_int(ctx, item_dict, PDF_NAME(Count), child_res.count);
            pdf_drop_obj(ctx, child_res.first);
        }

        // Link with previous sibling
        if (prev_obj) {
            pdf_dict_put(ctx, prev_obj, PDF_NAME(Next), item_dict);
            pdf_dict_put(ctx, item_dict, PDF_NAME(Prev), prev_obj);
            pdf_drop_obj(ctx, item_dict);
        } else {
            result.first = item_dict;
        }

        result.last = item_dict;
        result.count += 1 + child_res.count;

        prev_obj = item_dict;
    }

    return result;
}

QJsonObject json_object_from_toc_node(const TocNode* node){

    if (node == nullptr) {
        return QJsonObject();
    }

    QJsonObject result;
    result["page"] = node->page;
    result["title"] = QString::fromStdWString(node->title);
    result["x"] = node->x;
    result["y"] = node->y;

    if (node->children.size() > 0){
        QJsonArray children;

        for (const TocNode* child : node->children) {
            children.append(json_object_from_toc_node(child));
        }

        result["children"] = children;
    }

    return result;
}

void Document::export_generated_toc(std::wstring new_file_path) {
    apply_pending_index_results();

    QJsonDocument doc;

    QJsonArray top_level_objects;
    {
        std::lock_guard guard(document_indexing_mutex);
        for (const TocNode* node : created_top_level_toc_nodes) {
            top_level_objects.append(json_object_from_toc_node(node));
        }
    }
    doc.setArray(top_level_objects);

    QFile json_file(QString::fromStdWString(new_file_path));
    if (json_file.open(QFile::WriteOnly)){
        json_file.write(doc.toJson());
        json_file.close();
    }
}

bool try_embed_outline_to_pdf(
    fz_context* ctx,
    pdf_document* pdf_doc,
    const std::vector<EncodedOutlineNode>& encoded_nodes,
    const char* new_file_path_utf8)
{
    fz_output* output_file = nullptr;
    pdf_obj* outlines_dict = nullptr;
    bool ok = false;
    fz_var(output_file);
    fz_var(outlines_dict);
    fz_var(ok);

    fz_try(ctx) {
        output_file = fz_new_output_with_path(ctx, new_file_path_utf8, 0);

        pdf_obj* trailer = pdf_trailer(ctx, pdf_doc);
        pdf_obj* root = pdf_dict_get(ctx, trailer, PDF_NAME(Root));
        if (root == nullptr) {
            fz_throw(ctx, FZ_ERROR_FORMAT, "PDF has no catalog");
        }

        outlines_dict = pdf_add_new_dict(ctx, pdf_doc, 4);
        pdf_dict_put(ctx, outlines_dict, PDF_NAME(Type), PDF_NAME(Outlines));

        PdfOutlineResult top_res = build_pdf_outline_tree(
            ctx,
            pdf_doc,
            outlines_dict,
            encoded_nodes,
            pdf_count_pages(ctx, pdf_doc));
        if (top_res.first) {
            pdf_dict_put(ctx, outlines_dict, PDF_NAME(First), top_res.first);
            pdf_dict_put(ctx, outlines_dict, PDF_NAME(Last), top_res.last);
            pdf_dict_put_int(ctx, outlines_dict, PDF_NAME(Count), top_res.count);
            pdf_drop_obj(ctx, top_res.first);
        }

        // Assigning this key replaces any outline already present in the PDF.
        pdf_dict_put(ctx, root, PDF_NAME(Outlines), outlines_dict);

        pdf_write_options pwo{};
        pdf_write_document(ctx, pdf_doc, output_file, &pwo);
        ok = true;
    }
    fz_always(ctx) {
        if (outlines_dict) {
            pdf_drop_obj(ctx, outlines_dict);
        }
        if (output_file) {
            fz_close_output(ctx, output_file);
            fz_drop_output(ctx, output_file);
        }
    }
    fz_catch(ctx) {
        ok = false;
    }
    return ok;
}

void Document::embed_generated_toc(std::wstring new_file_path) {
    apply_pending_index_results();

    pdf_document* pdf_doc = doc ? pdf_specifics(context, doc) : nullptr;
    if (pdf_doc == nullptr) {
        return;
    }

    std::vector<EncodedOutlineNode> encoded_nodes;
    {
        std::lock_guard guard(document_indexing_mutex);
        if (created_top_level_toc_nodes.empty()) {
            return;
        }
        encoded_nodes.reserve(created_top_level_toc_nodes.size());
        for (const TocNode* node : created_top_level_toc_nodes) {
            if (node) {
                encoded_nodes.push_back(encode_toc_node(node));
            }
        }
    }
    if (encoded_nodes.empty()) {
        return;
    }

    std::string new_file_path_utf8 = utf8_encode(new_file_path);
    if (!try_embed_outline_to_pdf(context, pdf_doc, encoded_nodes, new_file_path_utf8.c_str())) {
        show_error_message(L"Could not embed the generated table of contents. Make sure the output file is writable.");
    }
}


void Document::embed_annotations(std::wstring new_file_path) {

    std::unordered_map<int, fz_page*> cached_pages;
    std::vector<std::pair<pdf_page*, pdf_annot*>> created_annotations;

    auto load_cached_page = [&](int page_number) -> fz_page* {
        auto it = cached_pages.find(page_number);
        if (it != cached_pages.end()) {
            return it->second;
        }
        fz_page* page = try_load_page(context, doc, page_number);
        if (page) {
            cached_pages[page_number] = page;
        }
        return page;
    };

    std::string new_file_path_utf8 = utf8_encode(new_file_path);
    fz_output* output_file = try_new_output_with_path(context, new_file_path_utf8.c_str());

    if (output_file == nullptr) {
        show_error_message(L"Could not open the output file. Make sure the file is not opened in sioyek or another application.");
        return;
    }

    pdf_document* pdf_doc = doc ? pdf_specifics(context, doc) : nullptr;
    if (!pdf_doc) {
        try_close_and_drop_output(context, output_file);
        show_error_message(L"Annotation embedding is only supported for PDF documents.");
        return;
    }
    std::vector<Highlight> pdf_highlights;
    std::vector<BookMark> pdf_bookmarks;
    std::vector<FreehandDrawing> pdf_drawings;

    get_pdf_annotations(pdf_bookmarks, pdf_highlights, pdf_drawings);

    const std::vector<Highlight>& doc_highlights = get_new_sioyek_highlights(pdf_highlights);
    const std::vector<BookMark>& doc_bookmarks = get_new_sioyek_bookmarks(pdf_bookmarks);
    int n_pages = num_pages();

    for (auto highlight : doc_highlights) {
        int page_number = get_offset_page_number(highlight.selection_begin.y);
        if (page_number < 0 || page_number >= n_pages) continue;

        std::deque<AbsoluteRect> selected_characters;
        std::vector<AbsoluteRect> merged_characters;
        std::vector<PagelessDocumentRect> selected_characters_page_rects;
        std::wstring selected_text;

        get_text_selection(highlight.selection_begin, highlight.selection_end, !EXACT_HIGHLIGHT_SELECT, selected_characters, selected_text);
        merge_selected_character_rects(selected_characters, merged_characters, highlight.type != '_');

        for (auto absrect : merged_characters) {
            selected_characters_page_rects.push_back(absrect.to_document(this).rect);
        }
        //absolute_to_page_pos
        std::vector<fz_quad> selected_character_quads = quads_from_rects(selected_characters_page_rects);
        if (selected_character_quads.empty()) continue;

        fz_page* page = load_cached_page(page_number);
        pdf_page* pdf_page_ptr = try_pdf_page_from_fz_page(context, page);
        if (!pdf_page_ptr) continue;

        enum pdf_annot_type annot_type = PDF_ANNOT_HIGHLIGHT;
        if (highlight.type == '_') {
            annot_type = PDF_ANNOT_STRIKE_OUT;
        }
        else if (std::isupper(static_cast<unsigned char>(highlight.type))) {
            annot_type = PDF_ANNOT_UNDERLINE;
        }

        float* color_ = get_highlight_type_color(highlight.type);
        float color[3];
        if (LIGHTEN_COLORS_WHEN_EMBEDDING_ANNOTATIONS) {
            // lighten highlight colors before embedding (because we use alpha to make it lighter but
            // the color doesn't take it into accout). Also see: https://github.com/ahrm/sioyek/issues/667
            lighten_color(color_, color);
        }
        else {
            color[0] = color_[0];
            color[1] = color_[1];
            color[2] = color_[2];
        }

        std::string encoded_highlight_text;
        if (highlight.text_annot.size() > 0) {
            encoded_highlight_text = utf8_encode(highlight.text_annot);
        }

        pdf_annot* highlight_annot = try_create_highlight_annot(
            context,
            pdf_page_ptr,
            annot_type,
            color,
            encoded_highlight_text.empty() ? nullptr : encoded_highlight_text.c_str(),
            selected_character_quads.data(),
            static_cast<int>(selected_character_quads.size()));

        if (highlight_annot) {
            created_annotations.push_back(std::make_pair(pdf_page_ptr, highlight_annot));
        }
    }

    for (auto bookmark : doc_bookmarks) {
        auto [page_number, doc_x, doc_y] = absolute_to_page_pos({ 0, bookmark.get_y_offset()});
        if (page_number < 0 || page_number >= n_pages) continue;

        fz_page* page = load_cached_page(page_number);
        pdf_page* pdf_page_ptr = try_pdf_page_from_fz_page(context, page);
        if (!pdf_page_ptr) continue;

        enum pdf_annot_type annot_type = PDF_ANNOT_TEXT;
        bool has_color = false;
        float default_color[3] = { 0, 0, 0 };
        float* box_color = &default_color[0];
        bool is_freetext_only = bookmark.is_freetext() && (!bookmark.is_box());
        if (is_freetext_only) {
            annot_type = PDF_ANNOT_FREE_TEXT;
        }
        else if (bookmark.is_box()) {
            annot_type = PDF_ANNOT_SQUARE;
            has_color = true;
            std::optional<char> bm_type = bookmark.get_type();
            if (bm_type) {
                box_color = get_highlight_type_color(bm_type.value());
            }
        }

        std::string encoded_bookmark_text = utf8_encode(bookmark.description);
        std::string encoded_font_face;
        const char* font_face = "Times New Roman";

        PagelessDocumentRect annot_rect;
        if (bookmark.is_freetext()) {
            annot_rect = bookmark.rect().to_document(this).rect;
            if (!bookmark.font_face.empty()) {
                encoded_font_face = utf8_encode(bookmark.font_face);
                font_face = encoded_font_face.c_str();
            }
        }
        else if (bookmark.is_marked()) {
            DocumentPos begin_page_pos = bookmark.begin_pos().to_document(this);

            annot_rect.x0 = begin_page_pos.x - 6;
            annot_rect.x1 = begin_page_pos.x + 6;
            annot_rect.y0 = begin_page_pos.y - 6;
            annot_rect.y1 = begin_page_pos.y + 6;
        }
        else {
            annot_rect.x0 = 10;
            annot_rect.x1 = 20;
            annot_rect.y0 = doc_y;
            annot_rect.y1 = doc_y + 10;
        }

        pdf_annot* bookmark_annot = try_create_bookmark_annot(
            context,
            pdf_page_ptr,
            annot_type,
            has_color,
            box_color,
            bookmark.is_freetext(),
            font_face,
            bookmark.font_size,
            bookmark.color,
            annot_rect,
            encoded_bookmark_text.c_str());

        if (bookmark_annot) {
            created_annotations.push_back(std::make_pair(pdf_page_ptr, bookmark_annot));
        }
    }

    std::map<int, std::vector<FreehandDrawing>> drawings_snapshot;
    {
        std::lock_guard guard(drawings_mutex);
        drawings_snapshot = page_freehand_drawings;
    }
    for (const auto& [page_number, drawings] : drawings_snapshot) {
        if (page_number < 0 || page_number >= n_pages) continue;
        for (const auto& drawing : drawings) {
            if (drawing.points.empty()) continue;
            fz_page* page = load_cached_page(page_number);
            pdf_page* pdf_page_ptr = try_pdf_page_from_fz_page(context, page);
            if (!pdf_page_ptr) continue;
            std::vector<fz_point> points;
            points.reserve(drawing.points.size());

            for (const auto& point : drawing.points) {
                DocumentPos docpos = absolute_to_page_pos_uncentered(point.pos);
                if (docpos.page == page_number) {
                    points.push_back(fz_point{ docpos.x, docpos.y });
                }
            }
            if (points.empty()) continue;

            bool has_drawing_color = (drawing.type >= 'a' && drawing.type <= 'z');
            const float* drawing_color = has_drawing_color ? &HIGHLIGHT_COLORS[3 * (drawing.type - 'a')] : nullptr;
            pdf_annot* drawing_annot = try_create_drawing_annot(
                context,
                pdf_page_ptr,
                drawing.points[0].thickness,
                points.data(),
                static_cast<int>(points.size()),
                has_drawing_color,
                drawing_color);
            if (drawing_annot) {
                created_annotations.push_back(std::make_pair(pdf_page_ptr, drawing_annot));
            }
        }
    }

    pdf_write_options pwo{};
    if (!try_write_pdf_document(context, pdf_doc, output_file, &pwo)) {
        show_error_message(L"Failed to write embedded annotations to output file.");
    }
    try_close_and_drop_output(context, output_file);

    for (auto [page, annot] : created_annotations) {
        try_delete_and_drop_annot(context, page, annot);
    }
    for (auto [num, page] : cached_pages) {
        try_drop_page(context, page);
    }
}

std::optional<std::wstring> Document::get_text_at_position(DocumentPos position) {
    fz_stext_page* stext_page = get_stext_with_page_number(position.page);
    if (!stext_page) return {};
    std::vector<fz_stext_char*> flat_chars;
    get_flat_chars_from_stext_page(stext_page, flat_chars);
    return get_text_at_position(flat_chars, position.pageless());
}

std::optional<std::wstring> Document::get_paper_name_at_position(DocumentPos position) {
    fz_stext_page* stext_page = get_stext_with_page_number(position.page);
    if (!stext_page) return {};
    std::vector<fz_stext_char*> flat_chars;
    get_flat_chars_from_stext_page(stext_page, flat_chars);
    return get_paper_name_at_position(flat_chars, position.pageless());
}

std::optional<std::wstring> Document::get_reference_text_at_position(DocumentPos pos, std::pair<int, int>* out_range) {
    fz_stext_page* stext_page = get_stext_with_page_number(pos.page);
    if (!stext_page) return {};
    std::vector<fz_stext_char*> flat_chars;
    get_flat_chars_from_stext_page(stext_page, flat_chars);
    return get_reference_text_at_position(flat_chars, pos.pageless(), out_range);
}

std::optional<std::wstring> Document::get_equation_text_at_position(DocumentPos pos, std::pair<int, int>* out_range) {
    fz_stext_page* stext_page = get_stext_with_page_number(pos.page);
    if (!stext_page) return {};
    std::vector<fz_stext_char*> flat_chars;
    get_flat_chars_from_stext_page(stext_page, flat_chars);
    return get_equation_text_at_position(flat_chars, pos.pageless(), out_range);
}

std::optional<std::pair<std::wstring, std::wstring>>  Document::get_generic_link_name_at_position(DocumentPos pos, std::pair<int, int>* out_range) {
    fz_stext_page* stext_page = get_stext_with_page_number(pos.page);
    if (!stext_page) return {};
    std::vector<fz_stext_char*> flat_chars;
    get_flat_chars_from_stext_page(stext_page, flat_chars);
    return get_generic_link_name_at_position(flat_chars,  pos.pageless(), out_range);
}

std::optional<std::wstring> Document::get_regex_match_at_position(const std::wregex& regex, DocumentPos position, std::pair<int, int>* out_range) {
    fz_stext_page* stext_page = get_stext_with_page_number(position.page);
    if (!stext_page) return {};
    std::vector<fz_stext_char*> flat_chars;
    get_flat_chars_from_stext_page(stext_page, flat_chars);
    return get_regex_match_at_position(regex, flat_chars, position.pageless(), out_range);
}

std::vector<std::vector<PagelessDocumentRect>> Document::get_page_flat_word_chars(int page) {
    // warning: this function should only be called after get_page_flat_words has already cached the chars
    auto it = cached_flat_word_chars.find(page);
    if (it != cached_flat_word_chars.end()) {
        return it->second;
    }
    return {};
}

std::vector<PagelessDocumentRect> Document::get_page_flat_words(int page) {
    auto it = cached_flat_words.find(page);
    if (it != cached_flat_words.end()) {
        return it->second;
    }

    fz_stext_page* stext_page = get_stext_with_page_number(page);
    if (!stext_page) {
        return {};
    }
    std::vector<fz_stext_char*> flat_chars;
    std::vector<PagelessDocumentRect> word_rects;
    std::vector<std::vector<PagelessDocumentRect>> word_char_rects;
    get_flat_chars_from_stext_page(stext_page, flat_chars);
    get_flat_words_from_flat_chars(flat_chars, word_rects, &word_char_rects);
    cached_flat_word_chars[page] = std::move(word_char_rects);
    return cached_flat_words.emplace(page, std::move(word_rects)).first->second;
}

void Document::rotate() {
    std::lock_guard guard(page_dims_mutex);
    std::swap(page_heights, page_widths);
    float acc_height = 0;
    for (size_t i = 0; i < page_heights.size(); i++) {
        accum_page_heights[i] = acc_height;
        acc_height += page_heights[i];
    }
}

std::optional<Highlight> Document::get_next_highlight(float abs_y, char type, int offset) const {

    int index = 0;
    auto sorted_highlights = get_highlights_sorted(type);

    for (auto hl : sorted_highlights) {
        if (hl.selection_begin.y <= abs_y) {
            index++;
        }
        else {
            break;
        }
    }

    // now index points the the next highlight
    if ((size_t)(index + offset) < sorted_highlights.size()) {
        return sorted_highlights[index + offset];
    }

    return {};
}

std::optional<Highlight> Document::get_prev_highlight(float abs_y, char type, int offset) const {

    int index = -1;
    auto sorted_highlights = get_highlights_sorted(type);

    for (auto hl : sorted_highlights) {
        if (hl.selection_begin.y < abs_y) {
            index++;
        }
        else {
            break;
        }
    }

    // now index points the the previous highlight
    if ((index + offset) >= 0 && static_cast<size_t>(index + offset) < sorted_highlights.size()) {
        return sorted_highlights[index + offset];
    }

    return {};
}

bool Document::needs_password() {
    return document_needs_password;
}


bool Document::apply_password(const char* password) {

    if (context && doc && password) {
        correct_password = password;
        reload(password);
        if (!password_was_correct) {
            correct_password.clear();
        }
        return password_was_correct;
    }
    return false;
}

bool Document::needs_authentication() {
    if (needs_password()) {
        return !password_was_correct;
    }
    else {
        return false;
    }
}

std::vector<PagelessDocumentRect> Document::get_highlighted_character_masks(int page) {
    auto cached_it = cached_highlighted_character_masks.find(page);
    if (cached_it != cached_highlighted_character_masks.end()) {
        return cached_it->second;
    }

    fz_stext_page* stext_page = get_stext_with_page_number(page);
    if (!stext_page) {
        return {};
    }

    std::vector<fz_stext_char*> flat_chars;
    get_flat_chars_from_stext_page(stext_page, flat_chars);
    std::vector<PagelessDocumentRect> res;
    std::vector<std::wstring> words;
    std::vector<std::vector<PagelessDocumentRect>> word_rects;
    get_word_rect_list_from_flat_chars(flat_chars, words, word_rects);

    res.reserve(words.size());
    for (size_t i = 0; i < words.size(); i++) {
        int num_highlighted = std::min<int>(
            static_cast<int>(std::ceil(words[i].size() * 0.3f)),
            static_cast<int>(word_rects[i].size()));
        if (num_highlighted <= 0) {
            res.push_back(PagelessDocumentRect{});
            continue;
        }
        PagelessDocumentRect word_mask = word_rects[i][0];
        for (int j = 1; j < num_highlighted; j++) {
            const PagelessDocumentRect& r = word_rects[i][j];
            if (word_mask.x0 > r.x0) word_mask.x0 = r.x0;
            if (word_mask.x1 < r.x1) word_mask.x1 = r.x1;
            if (word_mask.y0 > r.y0) word_mask.y0 = r.y0;
            if (word_mask.y1 < r.y1) word_mask.y1 = r.y1;
        }
        res.push_back(word_mask);
    }

    return cached_highlighted_character_masks.emplace(page, std::move(res)).first->second;
}


PagelessDocumentRect Document::get_page_rect_no_cache(int page_number) {
    PagelessDocumentRect res{};
    if (!doc || page_number < 0) return res;
    int n_pages = num_pages();
    if (page_number >= n_pages) return res;

    try_get_page_rect(context, doc, page_number, &res);
    return res;
}

void DocumentManager::free_document(Document* document) {
    bool found = false;
    std::wstring path_to_erase;

    for (auto [path, doc] : cached_documents) {
        if (doc == document) {
            found = true;
            path_to_erase = path;
        }
    }
    if (found) {
        cached_documents.erase(path_to_erase);
    }

    delete document;
}

std::optional<PdfLink> Document::get_link_in_pos(const DocumentPos& pos) {
    return get_link_in_pos(pos.page, pos.x, pos.y);
}

std::wstring Document::get_pdf_link_text(PdfLink link) {
    int page = link.source_page;

    std::wstring res;
    if (link.rects.empty()) return res;
    for (auto [block, line, chr] : page_iterator(page)) {
        PagelessDocumentRect charrect = fz_rect_from_quad(chr->quad);
        float y = (charrect.y0 + charrect.y1) / 2;
        float x = (charrect.x0 + charrect.x1) / 2;
        float height = charrect.y1 - charrect.y0;

        charrect.y0 = y - height / 5;
        charrect.y1 = y + height / 5;
        charrect.x0 = x;
        charrect.x1 = x;

        for (const auto& current_link_rect : link.rects) {
            if (rects_intersect(charrect, current_link_rect)) {
                res.push_back(chr->c);
                break;
            }
        }
    }
    return res;
}

std::vector<PdfLink> Document::get_links_in_page_rect(int page, AbsoluteRect rect) {
    if (!doc) return {};

    std::vector<PdfLink> res;
    DocumentRect doc_rect = rect.to_document(this);

    if (page != -1) {
        const std::vector<PdfLink>& links = get_page_merged_pdf_links(page);
        for (auto link : links) {
            for (auto link_rect : link.rects) {
                if (rects_intersect(doc_rect.rect, link_rect)) {
                    res.push_back(link);
                    break;
                }
            }
        }
    }

    return res;
}

PdfLink Document::pdf_link_from_fz_link(int page, fz_link* link) {
    return PdfLink{ {link->rect}, page, (link && link->uri) ? link->uri : "" };
}

std::optional<PdfLink> Document::get_link_in_pos(int page, float doc_x, float doc_y) {
    if (!doc) return {};

    if (page != -1) {
        //fz_link* page_links = get_page_links(page);
        const std::vector<PdfLink>& page_links = get_page_merged_pdf_links(page);
        fz_point point = { doc_x, doc_y };
        std::optional<PdfLink> res = {};
        for (auto link : page_links) {
            for (auto link_rect : link.rects) {
                if (fz_is_point_inside_rect(point, link_rect)) {
                    return link;
                }
            }
        }
        //while (page_links != nullptr) {
        //    if (fz_is_point_inside_rect(point, page_links->rect)) {
        //        res = { {page_links->rect}, page, page_links->uri };
        //        return res;
        //    }
        //    page_links = page_links->next;
        //}

    }
    return {};
}

int Document::add_stext_page_to_created_toc(fz_stext_page* stext_page,
    int page_number,
    std::vector<TocNode*>& toc_node_stack,
    std::vector<TocNode*>& top_level_nodes) {

    int num_new_entries = 0;
    auto add_toc_node = [&](TocNode* node) {
        if (toc_node_stack.size() == 0) {
            top_level_nodes.push_back(node);
            toc_node_stack.push_back(node);
        }
        else {
            bool are_same = false;
            // pop until we reach a parent of stack is empty
            while ((toc_node_stack.size() > 0) &&
                (!is_title_parent_of(toc_node_stack[toc_node_stack.size() - 1]->title, node->title, &are_same)) &&
                (!are_same)) { // ignore items with the same name as current parent (happens when title of chapter is written on top of pages)
                toc_node_stack.pop_back();
            }

            if (are_same) {
                delete node;
                return;
            }
            num_new_entries += 1;

            if (toc_node_stack.size() > 0) {
                toc_node_stack[toc_node_stack.size() - 1]->children.push_back(node);
            }
            else {
                toc_node_stack.push_back(node);
                top_level_nodes.push_back(node);
            }
        }
    };

    LL_ITER(block, stext_page->first_block) {
        std::vector<fz_stext_char*> chars;
        get_flat_chars_from_block(block, chars);
        if (chars.size() > 0) {
            std::wstring block_string;
            std::vector<int> indices;
            get_text_from_flat_chars(chars, block_string, indices);
            if (is_string_titlish(block_string)) {
                TocNode* new_node = new TocNode;
                new_node->page = page_number;
                new_node->title = block_string;
                new_node->x = 0;
                new_node->y = block->bbox.y0;
                add_toc_node(new_node);
            }
        }
    }
    return num_new_entries;
}

float Document::document_to_absolute_y(int page, float doc_y) {
    std::lock_guard guard(page_dims_mutex);
    if ((page >= 0) && (static_cast<size_t>(page) < accum_page_heights.size())) {
        return doc_y + accum_page_heights[page];
    }
    return 0;
}

AbsoluteDocumentPos Document::document_to_absolute_pos(DocumentPos doc_pos) {
    std::lock_guard guard(page_dims_mutex);
    float absolute_y = 0.0f;
    if (doc_pos.page >= 0 && static_cast<size_t>(doc_pos.page) < accum_page_heights.size()) {
        absolute_y = doc_pos.y + accum_page_heights[doc_pos.page];
    }
    AbsoluteDocumentPos res = { doc_pos.x, absolute_y };
    if (doc_pos.page >= 0 && static_cast<size_t>(doc_pos.page) < page_widths.size()) {
        res.x -= page_widths[doc_pos.page] / 2;
    }
    return res;
}

AbsoluteRect Document::document_to_absolute_rect(DocumentRect doc_rect){
    AbsoluteDocumentPos top_left = doc_rect.top_left().to_absolute(this);
    AbsoluteDocumentPos bottom_right = doc_rect.bottom_right().to_absolute(this);
    return AbsoluteRect(top_left, bottom_right);
}


AbsoluteRect Document::get_ith_next_line_from_absolute_y(int page, int line_index, int i, bool continue_to_next_page, int* out_index, int* out_page) {
    auto line_rects = get_page_lines(page);

    if (line_index < 0) {
        line_index = line_index + line_rects.size();
    }

    int new_index = line_index + i;

    if ((new_index >= 0) && ((size_t)new_index < line_rects.size())) {
        *out_page = page;
        *out_index = new_index;
        return line_rects[new_index];
    }
    else {
        if (!continue_to_next_page) {
            if (line_index > 0 && (size_t)line_index < line_rects.size()) {
                *out_page = page;
                *out_index = line_index;
                return line_rects[line_index];
            }
            else {
                AbsoluteRect page_absrect = get_page_absolute_rect(page);
                page_absrect.y1 = page_absrect.y0;

                *out_index = 0;
                *out_page = page;
                return page_absrect;
            }
        }

        int tries = 2;
        int n_pages = num_pages();
        for (int j = 1; j < tries+1; j++) {
            int next_page = i > 0 ? page + j : page - j;
            int next_line_index = i > 0 ? 0 : -1;
            if (next_page < 0 || (next_page >= n_pages)) break;
            if (get_page_lines(next_page).size() > 0) {
                return get_ith_next_line_from_absolute_y(next_page, next_line_index, 0, false, out_index, out_page);
            }
        }

        *out_page = page;
        if (line_index >= 0 && (size_t)line_index < line_rects.size()) {
            *out_index = line_index;
            return line_rects[line_index];
        }
        AbsoluteRect page_absrect = get_page_absolute_rect(page);
        page_absrect.y1 = page_absrect.y0;
        *out_index = 0;
        return page_absrect;
    }
}

const std::vector<AbsoluteRect>& Document::get_page_lines(
    int page,
    std::vector<std::wstring>* out_line_texts,
    std::vector<std::vector<PagelessDocumentRect>>* out_line_rects){


    auto cached_it = cached_page_line_rects.find(page);
    if ((out_line_rects == nullptr) && (cached_it != cached_page_line_rects.end())) {
        if (out_line_texts) {
            auto text_it = cached_line_texts.find(page);
            if (text_it != cached_line_texts.end()) {
                *out_line_texts = text_it->second;
            }
            else {
                out_line_texts->clear();
            }
        }
        return cached_it->second;
    }
    else {
        fz_stext_page* stext_page = get_stext_with_page_number(page);
        if (stext_page && stext_page_has_lines(stext_page) && (!FORCE_CUSTOM_LINE_ALGORITHM)) {

            PagelessDocumentRect bound = get_page_absolute_rect(page);

            std::vector<PagelessDocumentRect> line_rects;
            std::vector<std::wstring> line_texts;
            std::vector<fz_stext_line*> flat_lines;

            LL_ITER(block, stext_page->first_block) {
                if (block->type == FZ_STEXT_BLOCK_TEXT) {
                    LL_ITER(line, block->u.t.first_line) {
                        flat_lines.push_back(line);
                    }
                }
            }

            std::vector<std::vector<PagelessDocumentRect>> line_char_rects_;

            merge_lines(flat_lines, line_rects, line_texts, &line_char_rects_);

            std::vector<AbsoluteRect> line_rects_;
            std::vector<std::wstring> line_texts_;

            float page_half_width = 0.0f;
            float page_accum_y = 0.0f;
            {
                std::lock_guard guard(page_dims_mutex);
                if (page >= 0 && static_cast<size_t>(page) < accum_page_heights.size()) {
                    page_accum_y = accum_page_heights[page];
                }
                if (page >= 0 && static_cast<size_t>(page) < page_widths.size()) {
                    page_half_width = page_widths[page] / 2;
                }
            }

            for (size_t i = 0; i < line_rects.size(); i++) {
                const PagelessDocumentRect& lr = line_rects[i];
                AbsoluteRect line_rect_absolute(fz_rect{
                    lr.x0 - page_half_width,
                    lr.y0 + page_accum_y,
                    lr.x1 - page_half_width,
                    lr.y1 + page_accum_y
                });
                if (fz_contains_rect(bound, line_rect_absolute)) {
                    line_rects_.push_back(line_rect_absolute);
                    line_texts_.push_back(std::move(line_texts[i]));
                    if (out_line_rects) {
                        out_line_rects->push_back(std::move(line_char_rects_[i]));
                    }
                }
            }

            if (out_line_texts != nullptr) {
                *out_line_texts = line_texts_;
            }

            cached_line_texts[page] = std::move(line_texts_);
            cached_page_line_rects[page] = std::move(line_rects_);

        }
        else {
            fz_pixmap* pixmap = get_small_pixmap(page);
            static const std::vector<AbsoluteRect> empty = {};
            if (pixmap == nullptr) return empty;
            std::vector<unsigned int> hist = get_max_width_histogram_from_pixmap(pixmap);
            std::vector<unsigned int> line_locations;
            std::vector<unsigned int> line_locations_begins;
            get_line_begins_and_ends_from_histogram(hist, line_locations_begins, line_locations);

            std::vector<AbsoluteRect> line_rects;
            {
                std::lock_guard guard(page_dims_mutex);
                if (page >= 0 && static_cast<size_t>(page) < page_widths.size()) {
                    float half_w = page_widths[page] / 2;
                    float accum_y = static_cast<size_t>(page) < accum_page_heights.size() ? accum_page_heights[page] : 0.0f;
                    line_rects.reserve(line_locations_begins.size());
                    for (size_t i = 0; i < line_locations_begins.size(); i++) {
                        AbsoluteRect line_rect;
                        line_rect.x0 = 0 - half_w;
                        line_rect.x1 = static_cast<float>(pixmap->w) / SMALL_PIXMAP_SCALE - half_w;
                        line_rect.y0 = accum_y + static_cast<float>(line_locations_begins[i]) / SMALL_PIXMAP_SCALE;
                        line_rect.y1 = accum_y + static_cast<float>(line_locations[i]) / SMALL_PIXMAP_SCALE;
                        line_rects.push_back(line_rect);
                    }
                }
            }
            cached_page_line_rects[page] = std::move(line_rects);
        }
        return cached_page_line_rects[page];
    }
}
void Document::clear_toc_nodes() {
    for (auto node : top_level_toc_nodes) {
        clear_toc_node(node);
    }
    top_level_toc_nodes.clear();
}

void Document::clear_toc_node(TocNode* node) {
    for (auto child : node->children) {
        clear_toc_node(child);
    }
    delete node;
}

DocumentManager::~DocumentManager() {
    for (auto [path, doc] : cached_documents) {
        delete doc;
    }
    cached_documents.clear();
}

bool Document::is_super_fast_index_ready() {
    apply_pending_index_results();
    return super_fast_search_index_ready.load(std::memory_order_acquire);
}


std::vector<SearchResult> Document::search_text(std::wstring query, SearchCaseSensitivity case_sensitive, int begin_page, int min_page, int max_page) {
    apply_pending_index_results();
    std::lock_guard guard(document_indexing_mutex);

    return search_text_with_index(
        super_fast_search_index,
        super_fast_page_begin_indices,
        query,
        case_sensitive,
        begin_page,
        min_page,
        max_page);

}

std::vector<SearchResult> Document::search_regex(std::wstring query, SearchCaseSensitivity case_sensitive, int begin_page, int min_page, int max_page)
{
    apply_pending_index_results();
    std::lock_guard guard(document_indexing_mutex);

    return search_regex_with_index(super_fast_search_index,
        super_fast_page_begin_indices,
        query,
        case_sensitive,
        begin_page,
        min_page,
        max_page);
}

float Document::max_y_offset() {
    int np = num_pages();
    if (np <= 0) {
        return 0.0f;
    }

    std::lock_guard guard(page_dims_mutex);
    size_t last = static_cast<size_t>(np - 1);
    float accum = last < accum_page_heights.size() ? accum_page_heights[last] : 0.0f;
    float h = last < page_heights.size() ? page_heights[last] : -1.0f;
    return accum + h;
}

std::wstring Document::get_page_label(int page_index) {
    std::lock_guard guard(page_dims_mutex);
    if (page_index >= 0 && page_index < page_labels.size()) {
        return page_labels[page_index];
    }
    else {
        return QString::number(page_index + 1).toStdWString();
    }
}

int Document::get_page_number_with_label(std::wstring page_label) {
    std::lock_guard guard(page_dims_mutex);
    if (page_labels.size() > 0) {
        for (int i = 0; i < page_labels.size(); i++) {
            if (page_labels[i] == page_label) {
                return i;
            }
        }
        return QString::fromStdWString(page_label).toInt() - 1;
    }
    else {
        return QString::fromStdWString(page_label).toInt() - 1;
    }
}


bool Document::is_reflowable() {
    return try_is_document_reflowable(context, doc);
}

void Document::clear_document_caches() {
    cached_num_pages = {};
    cached_fastread_highlights.clear();
    cached_highlighted_character_masks.clear();
    cached_page_columns.clear();
    cached_line_texts.clear();
    cached_page_line_rects.clear();
    cached_page_index.clear();
    cached_flat_words.clear();
    cached_flat_word_chars.clear();


    for (auto [_, cached_small_pixmap] : cached_small_pixmaps) {
        fz_drop_pixmap(context, cached_small_pixmap);
    }
    cached_small_pixmaps.clear();

    for (auto [_, cached_stext_page] : cached_stext_pages) {
        fz_drop_stext_page(context, cached_stext_page);
    }
    cached_stext_pages.clear();

    for (auto page_link_pair : cached_page_links) {
        fz_drop_link(context, page_link_pair.second);
    }
    cached_page_links.clear();
    cached_merged_pdf_links.clear();

    delete cached_toc_model;
    cached_toc_model = nullptr;

    flat_toc_names.clear();
    flat_toc_pages.clear();

    {
        std::lock_guard guard(document_indexing_mutex);
        reference_indices.clear();
        equation_indices.clear();
        generic_indices.clear();

        super_fast_search_index.clear();
        super_fast_page_begin_indices.clear();
        pending_super_fast_search_index.clear();
        pending_super_fast_page_begin_indices.clear();
        super_fast_search_index_ready = false;
        has_pending_super_fast_index = false;
        has_pending_index_results = false;

        for (auto* node : created_top_level_toc_nodes) {
            clear_toc_node(node);
        }
        created_top_level_toc_nodes.clear();
        for (auto* node : pending_created_top_level_toc_nodes) {
            clear_toc_node(node);
        }
        pending_created_top_level_toc_nodes.clear();
        has_pending_created_toc = false;
    }

    {
        std::lock_guard guard(pending_highlight_rects_mutex);
        pending_highlight_rects.clear();
        pending_highlights_complete = false;
        has_pending_highlight_rects = false;
    }

    {
        std::lock_guard guard(paper_name_mutex);
        detected_paper_name.clear();
    }

    clear_toc_nodes();
}


void Document::load_document_caches(bool force_now) {

    load_page_dimensions(force_now);
    create_toc_tree(top_level_toc_nodes);
    get_flat_toc(top_level_toc_nodes, flat_toc_names, flat_toc_pages);

    // we don't need to index figures in helper documents
    index_document();
}

int Document::reflow(int page) {
    stop_background_threads();

    set_extra("epub_width", EPUB_WIDTH);
    set_extra("epub_height", EPUB_HEIGHT);
    persist_extras();

    fz_bookmark last_position_bookmark = 0;
    bool has_bookmark = try_make_bookmark(context, doc, page, &last_position_bookmark);

    clear_document_caches();

    std::string css = EPUB_CSS.size() > 0 ? utf8_encode(EPUB_CSS) : std::string();
    const char* css_ptr = css.empty() ? nullptr : css.c_str();
    if (!try_reflow_layout(context, doc, css_ptr, EPUB_WIDTH, EPUB_HEIGHT, EPUB_FONT_SIZE)) {
        LOG(std::cerr << "Error: could not reflow document" << std::endl);
    }

    load_document_caches(false);

    if (has_bookmark) {
        return try_lookup_bookmark_page(context, doc, last_position_bookmark, page);
    }
    return page;
}

std::vector<std::wstring> Document::get_page_bib_candidates(int page_number, std::vector<PagelessDocumentRect>* out_rects) {
    {
        std::lock_guard guard(page_dims_mutex);
        if (page_number < 0 || static_cast<size_t>(page_number) >= page_widths.size() || static_cast<size_t>(page_number) >= page_heights.size()) {
            return {};
        }
    }
    fz_stext_page* stext_page = get_stext_with_page_number(page_number);
    if (!stext_page) {
        return {};
    }
    std::vector<DocumentCharacter> flat_chars;

    //get_flat_chars_from_stext_page(stext_page, flat_chars, true);
    get_flat_chars_from_stext_page_for_bib_detection(stext_page, flat_chars);

    std::vector<PagelessDocumentRect> char_rects;

    std::vector<int> dot_indices;
    std::vector<int> end_indices;

    std::vector<int> bracket_end_indices;
    std::vector<int> indented_end_indices;

    std::wstring raw_text;
    for (int i = 0; i < flat_chars.size(); i++) {
        if (flat_chars[i].c == '.') {
            dot_indices.push_back(i);
        }
        else if (flat_chars[i].is_final && i < (flat_chars.size() - 1) && (flat_chars[i + 1].c == '[')) {
            dot_indices.push_back(i);
        }

        char_rects.push_back(flat_chars[i].rect);
        raw_text.push_back(flat_chars[i].c);
    }

    for (int dot_index : dot_indices) {
        if (is_dot_index_end_of_a_reference(flat_chars, dot_index)) {
            end_indices.push_back(dot_index);

            if (dot_index + 1 < flat_chars.size() && (flat_chars[dot_index + 1].c == '[')) {
                bracket_end_indices.push_back(dot_index);
            }

            if (dot_index + 1 < flat_chars.size()){
                int next_index = dot_index + 1;

                // skip phantom spaces
                if (flat_chars[next_index].stext_char == nullptr) next_index++;

                if (next_index == flat_chars.size()) {
                    indented_end_indices.push_back(dot_index);
                }
                else if (flat_chars[dot_index].stext_line && flat_chars[dot_index].stext_line->first_char) {
                    PagelessDocumentRect dot_line_begin_rect = rect_from_quad(flat_chars[dot_index].stext_line->first_char->quad);
                    PagelessDocumentRect next_line_rect = flat_chars[next_index].rect;
                    float next_x = next_line_rect.center().x;

                    if (next_x < dot_line_begin_rect.x0) {
                        indented_end_indices.push_back(dot_index);
                    }
                    else if (std::abs(next_line_rect.y0 - dot_line_begin_rect.y0) > (5 * next_line_rect.height())) {
                        indented_end_indices.push_back(dot_index);
                    }
                }
            }

        }

    }
    if (bracket_end_indices.size() > 3) {
        end_indices = bracket_end_indices;
    }

    if (indented_end_indices.size() > 3 && indented_end_indices.size() > bracket_end_indices.size()) {
        end_indices = indented_end_indices;
    }

    std::vector<PagelessDocumentRect> res;
    for (int i = 0; i < end_indices.size(); i++) {
        res.push_back(char_rects[end_indices[i]]);
    }

    std::vector<std::wstring> reference_texts;
    if (end_indices.size() == 0) {
        return reference_texts;
    }

    reference_texts.push_back(raw_text.substr(0, end_indices[0]));
    for (int i = 1; i < end_indices.size(); i++) {
        int length = end_indices[i] - end_indices[i - 1];
        reference_texts.push_back(raw_text.substr(end_indices[i-1] + 1, length));
    }

    // try to remove the texts before the first bib item

    int bib_index = -1;

    for (int i = 0; i < std::min<int>(5, reference_texts.size()); i++) {
        int last_bib_index = QString::fromStdWString(reference_texts[i]).toLower().lastIndexOf("bibliography");
        int last_ref_index = QString::fromStdWString(reference_texts[i]).toLower().lastIndexOf("references");
        int len = -1;

        if (last_bib_index != -1) {
            len = std::string("bibliography").size();
        }
        if (last_ref_index != -1) {
            len = std::string("references").size();
        }

        int last_index = std::max(last_bib_index, last_ref_index);
        if (last_index != -1) {
            bib_index = i;
            reference_texts[i] = reference_texts[i].substr(last_index + len, reference_texts[i].size() - last_index - len);
            break;

        }
    }

    for (int i = 0; i < bib_index; i++) {
        reference_texts.erase(reference_texts.begin());
    }

    if (out_rects) {
        int start_idx = std::max(0, bib_index);
        for (int i = start_idx; i < end_indices.size(); i++) {
            out_rects->push_back(char_rects[end_indices[i]]);
        }
    }

    return reference_texts;

}

std::optional<std::pair<std::wstring, PagelessDocumentRect>> Document::get_page_bib_with_reference(int page_number, std::wstring reference_text) {
    //todo: use the reference offset as well as the page to more accurately get the reference 

    reference_text = remove_et_al(reference_text);
    std::vector<PagelessDocumentRect> bib_rects;
    std::vector<std::wstring> bib_texts_ = get_page_bib_candidates(page_number, &bib_rects);
    std::vector<std::wstring> bib_text_prefixes;
    for (auto bib : bib_texts_) {
        bib_text_prefixes.push_back(bib.substr(0, reference_text.size() + 5));
    }

    QString reference_text_qstring = QString::fromStdWString(reference_text);
    std::string encoded_reference_text = utf8_encode(reference_text);

    for (int i = 0; i < bib_text_prefixes.size(); i++) {
        if (QString::fromStdWString(bib_text_prefixes[i]).indexOf(reference_text_qstring) != -1) {
            return std::make_pair(bib_texts_[i], bib_rects[i]);
        }
    }

    int score = -1;
    int max_score = encoded_reference_text.size();
    int max_score_index = -1;

    for (int i = 0; i < bib_text_prefixes.size(); i++) {
        std::string encoded_bib_text = utf8_encode(bib_text_prefixes[i]);
        if (encoded_bib_text.empty() || encoded_reference_text.empty()) {
            continue;
        }
        int current_score = lcs(encoded_bib_text.data(), encoded_reference_text.data(), encoded_bib_text.size(), encoded_reference_text.size());
        if (current_score == max_score) {
            return std::make_pair(bib_texts_[i], bib_rects[i]);
        }
        if (current_score > score) {
            score = current_score;
            max_score_index = i;
        }
    }
    if (max_score_index >= 0) {
        return std::make_pair(bib_texts_[max_score_index], bib_rects[max_score_index]);
    }

    return {};
}


void Document::add_freehand_drawing(FreehandDrawing new_drawing) {
    if (new_drawing.points.size() > 0) {
        DocumentPos docpos = absolute_to_page_pos_uncentered(new_drawing.points[0].pos);
        std::lock_guard guard(drawings_mutex);
        page_freehand_drawings[docpos.page].push_back(std::move(new_drawing));
        is_drawings_dirty = true;
    }
}

void Document::undo_freehand_drawing() {
    int most_recent_page_index = -1;
    QDateTime most_recent_page_time;

    std::lock_guard guard(drawings_mutex);
    for (auto& [page, drawings] : page_freehand_drawings) {
        if (drawings.size() > 0) {
            if (most_recent_page_index == -1) {
                most_recent_page_index = page;
                most_recent_page_time = drawings[drawings.size() - 1].creattion_time;
            }
            else {
                if (drawings[drawings.size() - 1].creattion_time.secsTo(most_recent_page_time) > 0) {
                    most_recent_page_index = page;
                    most_recent_page_time = drawings[drawings.size() - 1].creattion_time;
                }
            }
        }
    }
    if (most_recent_page_index >= 0) {
        is_drawings_dirty = true;
        page_freehand_drawings[most_recent_page_index].pop_back();
    }
}

std::vector<FreehandDrawing> Document::get_page_drawings(int page) {
    std::lock_guard guard(drawings_mutex);
    auto it = page_freehand_drawings.find(page);
    if (it != page_freehand_drawings.end()) {
        return it->second;
    }
    return {};
}

std::vector<SelectedObjectIndex> Document::get_page_intersecting_drawing_indices(int page, AbsoluteRect absolute_rect, bool mask[26]) {
    std::lock_guard guard(drawings_mutex);
    std::vector<SelectedObjectIndex> indices;
    auto it = page_freehand_drawings.find(page);
    if (it == page_freehand_drawings.end()) {
        return indices;
    }
    const std::vector<FreehandDrawing>& page_drawings = it->second;

    for (size_t i = 0; i < page_drawings.size(); i++) {
        char t = page_drawings[i].type;
        if (t < 'a' || t > 'z' || !mask[t - 'a']) {
            continue;
        }
        for (const auto& point : page_drawings[i].points) {
            if (absolute_rect.contains(point.pos)) {
                indices.push_back(SelectedObjectIndex{ static_cast<int>(i), SelectedObjectType::Drawing });
                break;
            }
        }
    }
    return indices;

}

void Document::delete_all_page_drawings(int page) {
    std::lock_guard guard(drawings_mutex);
    auto it = page_freehand_drawings.find(page);
    if (it != page_freehand_drawings.end() && !it->second.empty()) {
        page_freehand_drawings.erase(it);
        is_drawings_dirty = true;
    }
}

void Document::delete_all_drawings() {
    std::lock_guard guard(drawings_mutex);
    page_freehand_drawings.clear();
    is_drawings_dirty = true;
}

void Document::delete_page_intersecting_drawings(int page, AbsoluteRect absolute_rect, bool mask[26]) {
    std::lock_guard guard(drawings_mutex);
    auto it = page_freehand_drawings.find(page);
    if (it == page_freehand_drawings.end()) {
        return;
    }
    std::vector<SelectedObjectIndex> indices_to_delete = get_page_intersecting_drawing_indices(page, absolute_rect, mask);
    if (indices_to_delete.empty()) {
        return;
    }

    for (int j = static_cast<int>(indices_to_delete.size()) - 1; j >= 0; j--) {
        it->second.erase(it->second.begin() + indices_to_delete[j].index);
    }
    is_drawings_dirty = true;
}

std::wstring Document::get_addtional_sioyek_file_path(QString type) {
    if (ANNOTATIONS_DIR_PATH.size() == 0) {
        Path path = Path(file_name);
        QString filename = QString::fromStdWString(path.filename().value());
        QString drawing_file_name = filename + ".sioyek." + type;
        return path.file_parent().slash(drawing_file_name.toStdWString()).get_path();
    }
    else {
        Path parent_path(ANNOTATIONS_DIR_PATH);
        std::wstring escaped_path = (QString::fromStdWString(file_name).replace("/", "_").replace("\\", "_").replace(":", "_") + ".sioyek." + type).toStdWString();
        return parent_path.slash(escaped_path).get_path();

    }
}

std::wstring Document::get_drawings_file_path() {
    return get_addtional_sioyek_file_path("drawings");
}

std::wstring Document::get_scratchpad_file_path() {
    return get_addtional_sioyek_file_path("scratchpad");
}

std::wstring Document::get_extras_file_path() {
    return get_path_extras_file_name(file_name);
}

bool Document::annotations_file_exists() {
    std::wstring file_path = get_annotations_file_path();
    return QFileInfo(QString::fromStdWString(file_path)).exists();
}

bool Document::annotations_file_is_newer_than_database() {
    std::wstring file_path = get_annotations_file_path();
    QFileInfo file_info(QString::fromStdWString(file_path));
    QFileInfo database_file_info(QString::fromStdWString(SHARED_DATABASE_PATH));

    if (file_info.exists() && database_file_info.exists()) {
        return file_info.lastModified() > database_file_info.lastModified();
    }

    return false;
}

std::wstring Document::get_annotations_file_path() {
    return get_addtional_sioyek_file_path("annotations");
}


void Document::load_drawings_async() {
    std::lock_guard guard(drawings_mutex);
    if (drawing_load_thread.has_value() && drawing_load_thread->joinable()) {
        drawing_load_thread->join();
    }
    drawing_load_thread = std::thread([this]() {
        pthread_setname_np(pthread_self(), "sioyek-drawing");
        load_drawings();
    });
}

//void Document::persist_drawings_async() {
//	if (!is_drawings_dirty) {
//		return;
//	}
//
//	drawings_mutex.lock();
//	auto drawing_persist_thread = std::thread([&]() {
//		persist_drawings();
//		});
//	drawing_persist_thread.detach();
//	drawings_mutex.unlock();
//}

void Document::load_annotations(bool sync) {

    //if (document_indexing_thread.has_value() && document_indexing_thread->)
    should_reload_annotations = false;
    if (has_pending_highlight_rects.load(std::memory_order_acquire)) {
        apply_pending_highlight_rects();
    }
    if (highlights.size() > 0 && (highlights[0].highlight_rects.size() == 0)) {
        fill_highlight_rects(context, doc);
    }

    if (!are_highlights_loaded.load(std::memory_order_acquire) || !get_checksum_fast().has_value()) {
        return;
    }

    std::wstring annotation_fille_path = get_annotations_file_path();

    QFile json_file(QString::fromStdWString(annotation_fille_path));
    if (json_file.open(QFile::ReadOnly)) {
        QJsonDocument json_document = QJsonDocument().fromJson(json_file.readAll());
        json_file.close();

        QJsonObject root = json_document.object();
        std::vector<BookMark> file_bookmarks = load_from_json_array<BookMark>(root["bookmarks"].toArray());
        std::vector<Highlight> file_highlights = load_from_json_array<Highlight>(root["highlights"].toArray());
        std::vector<Mark> file_marks = load_from_json_array<Mark>(root["marks"].toArray());
        std::vector<Portal> file_portals = load_from_json_array<Portal>(root["portals"].toArray());

        std::string current_checksum = get_checksum();

        auto portals_array = root["portals"].toArray();

        // set the destination of self-referencing portals to be the current
        // document and not the original doucment
        for (int i = 0; i < portals_array.size() && static_cast<size_t>(i) < file_portals.size(); i++) {
            if (portals_array[i].toObject()["same"].toBool()) {
                file_portals[i].dst.document_checksum = current_checksum;
            }
        }

        std::vector<Annotation*> new_annotations;
        std::vector<Annotation*> updated_annotations;
        std::vector<Annotation*> deleted_annotations;

        std::map<std::string, int> bookmark_index_map = annotation_prism(file_bookmarks, bookmarks, new_annotations, updated_annotations, deleted_annotations);
        std::map<std::string, int> highlight_index_map = annotation_prism(file_highlights, highlights, new_annotations, updated_annotations, deleted_annotations);
        std::map<std::string, int> mark_index_map = annotation_prism(file_marks, marks, new_annotations, updated_annotations, deleted_annotations);
        std::map<std::string, int> portal_index_map = annotation_prism(file_portals, portals, new_annotations, updated_annotations, deleted_annotations);


        for (int i = 0; i < updated_annotations.size(); i++) {
            if (auto* hl = dynamic_cast<Highlight*>(updated_annotations[i])) {
                auto it = highlight_index_map.find(hl->uuid);
                if (it != highlight_index_map.end() && it->second >= 0 && it->second < highlights.size()) {
                    if (hl->text_annot.empty() && !highlights[it->second].text_annot.empty()) {
                        hl->text_annot = highlights[it->second].text_annot;
                    }
                }
            }
            bool success = db_manager->update_annotation(updated_annotations[i]);
            if (success) {
                if (dynamic_cast<BookMark*>(updated_annotations[i])) {
                    bookmarks[bookmark_index_map[updated_annotations[i]->uuid]] = *dynamic_cast<BookMark*>(updated_annotations[i]);
                }

                if (dynamic_cast<Highlight*>(updated_annotations[i])) {
                    highlights[highlight_index_map[updated_annotations[i]->uuid]] = *dynamic_cast<Highlight*>(updated_annotations[i]);
                    fill_index_highlight_rects(highlight_index_map[updated_annotations[i]->uuid]);
                    invalidate_highlight_y_index();
                }

                if (dynamic_cast<Mark*>(updated_annotations[i])) {
                    marks[mark_index_map[updated_annotations[i]->uuid]] = *dynamic_cast<Mark*>(updated_annotations[i]);
                }

                if (dynamic_cast<Portal*>(updated_annotations[i])) {
                    portals[portal_index_map[updated_annotations[i]->uuid]] = *dynamic_cast<Portal*>(updated_annotations[i]);
                }

            }
        }

        for (int i = 0; i < new_annotations.size(); i++) {
            bool success = db_manager->insert_annotation(new_annotations[i], get_checksum());

            if (success) {
                if (dynamic_cast<BookMark*>(new_annotations[i])) {
                    bookmarks.push_back(*dynamic_cast<BookMark*>(new_annotations[i]));
                }

                if (dynamic_cast<Highlight*>(new_annotations[i])) {
                    highlights.push_back(*dynamic_cast<Highlight*>(new_annotations[i]));
                    fill_index_highlight_rects(highlights.size() - 1);
                    invalidate_highlight_y_index();
                }

                if (dynamic_cast<Mark*>(new_annotations[i])) {
                    marks.push_back(*dynamic_cast<Mark*>(new_annotations[i]));
                }

                if (dynamic_cast<Portal*>(new_annotations[i])) {
                    portals.push_back(*dynamic_cast<Portal*>(new_annotations[i]));
                }
            }
        }

        if (sync) {
            for (int i = 0; i < deleted_annotations.size(); i++) {
                bool success = db_manager->delete_annotation(deleted_annotations[i]);
            }
            bookmarks = file_bookmarks;
            highlights = file_highlights;
            invalidate_highlight_y_index();
            marks = file_marks;
            portals = file_portals;

            for (int i = 0; i < highlights.size(); i++) {
                fill_index_highlight_rects(i);
            }

        }

    }

}

void Document::load_drawings() {

    std::wstring drawing_file_path = get_drawings_file_path();

    QFile json_file(QString::fromStdWString(drawing_file_path));
    if (json_file.open(QFile::ReadOnly)) {
        QJsonDocument json_document = QJsonDocument().fromJson(json_file.readAll());
        json_file.close();

        QJsonObject root = json_document.object();
        QJsonObject drawings_object = root["drawings"].toObject();
        std::map<int, std::vector<FreehandDrawing>> loaded_drawings;

        for (auto& page_str : drawings_object.keys()) {
            int page_number = page_str.toInt();
            QJsonArray page_drawings_array = drawings_object[page_str].toArray();
            std::vector<FreehandDrawing>& page_vec = loaded_drawings[page_number];
            page_vec.reserve(page_drawings_array.size());
            for (auto val : page_drawings_array) {
                QJsonObject drawing_object = val.toObject();
                FreehandDrawing drawing;

                drawing.creattion_time = QDateTime::fromString(drawing_object["creation_time"].toString(), Qt::ISODate);
                drawing.type = drawing_object["type"].toInt();

                if (drawing_object.contains("alpha")) {
                    drawing.alpha = drawing_object["alpha"].toDouble();
                }

                QJsonArray x_array = drawing_object["point_xs"].toArray();
                QJsonArray y_array = drawing_object["point_ys"].toArray();
                QJsonArray t_array = drawing_object["point_thicknesses"].toArray();

                int count = std::min({x_array.size(), y_array.size(), t_array.size()});
                drawing.points.reserve(count);
                for (int i = 0; i < count; i++) {
                    FreehandDrawingPoint point;
                    point.pos.x = x_array.at(i).toDouble();
                    point.pos.y = y_array.at(i).toDouble();
                    point.thickness = t_array.at(i).toDouble();
                    drawing.points.push_back(point);
                }
                page_vec.push_back(std::move(drawing));
            }
        }

        std::lock_guard guard(drawings_mutex);
        page_freehand_drawings = std::move(loaded_drawings);
        is_drawings_dirty = false;
    }

}

void Document::persist_annotations(bool force) {

    if ((!is_annotations_dirty) && (!force)) {
        return;
    }

    if (!annotations_file_exists() && (!force)) {
        return;
    }

    std::string current_checksum = get_checksum();

    QJsonArray json_bookmarks = export_array(bookmarks, current_checksum);
    QJsonArray json_highlights = export_array(highlights, current_checksum);
    QJsonArray json_marks = export_array(marks, current_checksum);
    QJsonArray json_portals = export_array(portals, current_checksum);


    QJsonObject book_object;
    book_object["bookmarks"] = json_bookmarks;
    book_object["marks"] = json_marks;
    book_object["highlights"] = json_highlights;
    book_object["portals"] = json_portals;

    QJsonDocument json_document(book_object);

    QFile output_file(QString::fromStdWString(get_annotations_file_path()));
    if (!output_file.open(QFile::WriteOnly)) {
        return;
    }
    output_file.write(json_document.toJson());
    output_file.close();

    is_annotations_dirty = false;
}

void Document::persist_drawings(bool force) {
    std::lock_guard guard(drawings_mutex);
    if ((!force) && (!is_drawings_dirty)) {
        return;
    }

    std::wstring drawing_file_path = get_drawings_file_path();
    QJsonObject root_object;
    QJsonObject drawings_object;

    for (auto& [page, drawings] : page_freehand_drawings) {
        QJsonArray page_drawings_array;

        for (auto& drawing : drawings) {
            QJsonObject drawing_object;
            drawing_object["creation_time"] = drawing.creattion_time.toString(Qt::ISODate);
            drawing_object["type"] = drawing.type;
            drawing_object["alpha"] = drawing.alpha;
            //QJsonArray points;
            QJsonArray points_xs;
            QJsonArray points_ys;
            QJsonArray points_thicknesses;

            for (auto& p : drawing.points) {
                points_xs.append(p.pos.x);
                points_ys.append(p.pos.y);
                points_thicknesses.append(p.thickness);
            }
            drawing_object["point_xs"] = points_xs;
            drawing_object["point_ys"] = points_ys;
            drawing_object["point_thicknesses"] = points_thicknesses;

            page_drawings_array.append(drawing_object);
        }
        drawings_object[QString::number(page)] = page_drawings_array;
    }
    root_object["drawings"] = drawings_object;


    QJsonDocument json_doc;
    json_doc.setObject(root_object);

    QFile json_file(QString::fromStdWString(drawing_file_path));
    if (!json_file.open(QFile::WriteOnly)) {
        return;
    }
    json_file.write(json_doc.toJson());
    json_file.close();

    is_drawings_dirty = false;
}

std::vector<std::wstring> DocumentManager::get_loaded_document_paths() {
    std::vector<std::wstring> res;

    for (auto& [path, doc] : cached_documents) {
        res.push_back(path);
    }
    return res;
}

std::optional<Document*> DocumentManager::get_cached_document(const std::wstring& path) {
    if (cached_documents.find(path) != cached_documents.end()) {
        return cached_documents[path];
    }
    return {};
}

int Document::find_highlight_index_with_uuid(const std::string& uuid) {
    for (int i = 0; i < highlights.size(); i++) {
        if (highlights[i].uuid == uuid) return i;
    }
    return -1;
}

int Document::find_bookmark_index_with_uuid(const std::string& uuid) const {
    for (size_t i = 0; i < bookmarks.size(); ++i) {
        if (bookmarks[i].uuid == uuid) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void Document::update_highlight_add_text_annotation(const std::string& uuid, const std::wstring& text_annot) {
    int highlight_index = find_highlight_index_with_uuid(uuid);
    if (highlight_index > -1) {
        db_manager->update_highlight_add_annotation(uuid, text_annot);
        is_annotations_dirty = true;
        highlights[highlight_index].text_annot = text_annot;
        highlights[highlight_index].update_modification_time();

    }
}

void Document::update_highlight_type(const std::string& uuid, char new_type) {
    db_manager->update_highlight_type(uuid, new_type);
    is_annotations_dirty = true;
}

void Document::update_highlight_type(int index, char new_type) {
    if (index < 0 || static_cast<size_t>(index) >= highlights.size()) return;
    update_highlight_type(highlights[index].uuid, new_type);
    highlights[index].type = new_type;
    highlights[index].update_modification_time();
}

int Document::get_portal_index_at_pos(AbsoluteDocumentPos abspos) {
    for (int i = 0; i < portals.size(); i++) {
        if (portals[i].src_offset_x.has_value()) {
            //if (fz_is_point_inside_rect({abspos.x, abspos.y}, portals[i].get_rectangle())) {
            if (portals[i].get_rectangle().contains(abspos)) {
                return i;
            }
        }
    }
    return -1;
}

int Document::get_bookmark_index_at_pos(AbsoluteDocumentPos abspos) {
    for (int i = 0; i < bookmarks.size(); i++) {
        if (bookmarks[i].begin_y != -1) {
            if (bookmarks[i].end_y == -1) {

                //if (fz_is_point_inside_rect({abspos.x, abspos.y}, bookmarks[i].get_rectangle())) {
                if (bookmarks[i].get_rectangle().contains(abspos)) {
                    return i;
                }
            }
            else {
                AbsoluteRect bookmark_rect;
                bookmark_rect.x0 = bookmarks[i].begin_x;
                bookmark_rect.y0 = bookmarks[i].begin_y;
                bookmark_rect.x1 = bookmarks[i].end_x;
                bookmark_rect.y1 = bookmarks[i].end_y;

                if (fz_is_point_inside_rect({ abspos.x, abspos.y }, bookmark_rect)) {
                    return i;
                }
            }
        }
    }
    return -1;
}

void Document::update_bookmark_text(int index, const std::wstring& new_text, float new_font_size) {
    if ((index >= 0) && (index < bookmarks.size())) {
        if (db_manager->update_bookmark_change_text(bookmarks[index].uuid, new_text, new_font_size)) {
            bookmarks[index].description = new_text;
            bookmarks[index].update_modification_time();
            is_annotations_dirty = true;
        }
    }
}

void Document::update_bookmark_position(int index, AbsoluteDocumentPos new_begin_position, AbsoluteDocumentPos new_end_position) {
    if ((index >= 0) && (index < bookmarks.size())) {
        if (db_manager->update_bookmark_change_position(bookmarks[index].uuid, new_begin_position, new_end_position)) {
            bookmarks[index].y_offset_ = new_begin_position.y;
            bookmarks[index].begin_x = new_begin_position.x;
            bookmarks[index].begin_y = new_begin_position.y;
            bookmarks[index].end_x = new_end_position.x;
            bookmarks[index].end_y = new_end_position.y;
            bookmarks[index].update_modification_time();
            is_annotations_dirty = true;
        }
    }
}

void Document::update_portal_src_position(int index, AbsoluteDocumentPos new_position){
    if ((index >= 0) && (index < portals.size())) {
        if (db_manager->update_portal_change_src_position(portals[index].uuid, new_position)) {
            portals[index].src_offset_x = new_position.x;
            portals[index].src_offset_y = new_position.y;
            portals[index].update_modification_time();
            is_annotations_dirty = true;
        }
    }
}

bool Document::is_bookmark_new(const BookMark& new_bookmark) {
    for (auto bookmark : bookmarks) {
        if (are_same(bookmark, new_bookmark)) {
            return false;
        }
    }
    return true;
}


bool Document::is_highlight_new(const Highlight& new_highlight) {
    for (auto highlight : highlights) {
        if (are_same(highlight, new_highlight)) {
            return false;
        }
    }
    return true;
}

bool Document::is_drawing_new(const FreehandDrawing& drawing) {
    if (drawing.points.size() == 0) return false;

    int drawing_page = absolute_to_page_pos(drawing.points[0].pos).page;
    std::lock_guard guard(drawings_mutex);
    auto it = page_freehand_drawings.find(drawing_page);
    if (it != page_freehand_drawings.end()) {
        for (const auto& page_drawing : it->second) {
            if (are_same(page_drawing, drawing)) {
                return false;
            }
        }
    }
    return true;

}

bool Document::should_render_pdf_annotations() {
    return should_render_annotations;
}

void Document::set_should_render_pdf_annotations(bool val) {
    should_render_annotations = val;
}

bool Document::get_should_render_pdf_annotations() {
    return should_render_annotations;
}

std::vector<BookMark> Document::get_new_sioyek_bookmarks(const std::vector<BookMark>& pdf_bookmarks) {
    std::vector<BookMark> res;

    for (auto bookmark : bookmarks) {
        bool exists_in_pdf = false;

        for (auto pdf_bookmark : pdf_bookmarks) {
            if (are_same(bookmark, pdf_bookmark)) {
                exists_in_pdf = true;
                break;
            }
        }
        if (!exists_in_pdf) {
            res.push_back(bookmark);
        }
    }
    return res;
}

std::vector<Highlight> Document::get_new_sioyek_highlights(const std::vector<Highlight>& pdf_highlights) {
    std::vector<Highlight> res;

    for (auto highlight : highlights) {
        bool exists_in_pdf = false;

        for (auto pdf_highlight : pdf_highlights) {
            if (are_same(highlight, pdf_highlight)) {
                exists_in_pdf = true;
                break;
            }
        }
        if (!exists_in_pdf) {
            res.push_back(highlight);
        }
    }
    return res;
}
int Document::num_freehand_drawings() {
    std::lock_guard guard(drawings_mutex);
    int res = 0;

    for (const auto& [page, drawings] : page_freehand_drawings) {
        res += drawings.size();
    }
    return res;
}

void Document::get_page_freehand_drawings_with_indices(int page, const std::vector<SelectedObjectIndex>& indices, std::vector<FreehandDrawing>&freehand_drawings, std::vector<PixmapDrawing>&pixmap_drawings){
    std::lock_guard guard(drawings_mutex);
    auto it = page_freehand_drawings.find(page);
    if (it == page_freehand_drawings.end()) return;
    const std::vector<FreehandDrawing>& page_drawings = it->second;
    for (auto index : indices) {
        if (index.index >= 0 && static_cast<size_t>(index.index) < page_drawings.size()) {
            freehand_drawings.push_back(page_drawings[index.index]);
        }
    }
}
int Document::get_highlight_index_with_uuid(std::string uuid) {
    for (int i = 0; i < highlights.size(); i++) {
        if (highlights[i].uuid == uuid) {
            return i;
        }
    }
    return -1;
}

int Document::get_bookmark_index_with_uuid(std::string uuid) {
    for (int i = 0; i < bookmarks.size(); i++) {
        if (bookmarks[i].uuid == uuid) {
            return i;
        }
    }
    return -1;
}

std::string Document::get_highlight_index_uuid(int index) {
    if ((index >= 0) && (index < highlights.size())) {
        return highlights[index].uuid;
    }
    return "";
}

std::string Document::get_bookmark_index_uuid(int index) {
    if ((index >= 0) && (index < bookmarks.size())) {
        return bookmarks[index].uuid;
    }
    return "";
}

bool Document::get_should_reload_annotations() {
    return should_reload_annotations;
}


void Document::reload_annotations_on_new_checksum() {
    if (annotations_file_exists()) {
        load_annotations();
    }
    else {
        load_document_metadata_from_db();
        fill_highlight_rects(context, doc);
    }
}
std::vector<Portal>& Document::get_portals() {
    return portals;
}

std::optional<std::wstring> DocumentManager::get_path_from_hash(const std::string& checksum) {
    if (hash_to_path.find(checksum) != hash_to_path.end()) {
        return hash_to_path[checksum];
    }
    std::vector<std::wstring> paths;

    db_manager->get_path_from_hash(checksum, paths);

    if (paths.size() > 0) {
        hash_to_path[checksum] = paths[0];
        return paths[0];
    }

    return {};
}

Document* DocumentManager::get_document_with_checksum(const std::string& checksum) {


    std::optional<std::wstring> path = get_path_from_hash(checksum);
    if (path) {
        return get_document(path.value());
    }
    return nullptr;

    //db_manager->get_path_from_hash();
    //if (hash_to_path.find(checksum) != hash_to_path.end()) {
    //    return get_document(hash_to_path[checksum]);
    //}
}

std::vector<Portal> Document::get_intersecting_visible_portals(float absrange_begin, float absrange_end) {
    std::vector<Portal> res;

    for (auto portal : portals) {
        if (portal.is_visible()) {
            if (portal.src_offset_y >= absrange_begin && portal.src_offset_y <= absrange_end) {
                res.push_back(portal);
            }
        }
    }

    return res;
}

std::optional<DocumentPos> Document::find_abbreviation(std::wstring abbr, std::vector<DocumentRect>& overview_highlight_rects){

    abbr = QString::fromStdWString(abbr).trimmed().toStdWString();
    if (abbr.size() == 0){
        return {};
    }

    apply_pending_index_results();
    std::lock_guard guard(document_indexing_mutex);

    std::wstring query = L"(" + abbr + L")";

    auto searcher = std::default_searcher(query.begin(), query.end(), pred_case_sensitive);
    auto it = std::search(
        super_fast_search_index.begin(),
        super_fast_search_index.end(),
        searcher);

    if (it == super_fast_search_index.end()){
        if (abbr.back() == 's'){
            abbr =  abbr.substr(0, abbr.size()-1);
            query = L"(" + abbr + L")";
        }
        else{
            abbr = abbr + L"s";
            query = L"(" + abbr + L")";
        }

        searcher = std::default_searcher(query.begin(), query.end(), pred_case_sensitive);
        it = std::search(
            super_fast_search_index.begin(),
            super_fast_search_index.end(),
            searcher);
    }

    if (it != super_fast_search_index.end()) {
        int index = static_cast<int>(it - super_fast_search_index.begin());
        int abbr_page = get_page_from_character_offset_unlocked(index);
        if (abbr_page < 0 || static_cast<size_t>(abbr_page) >= super_fast_page_begin_indices.size()) {
            return {};
        }

        while (index > 0 && is_in(super_fast_search_index[index], {' ', '(', ')', '\n'})){
            index--;
        }

        // remaining_abbr = abbr with dots removed
        std::wstring remaining_abbr;
        for (size_t i = 0; i < abbr.size(); i++) {
            if (abbr[i] != '.') {
                remaining_abbr.push_back(abbr[i]);
            }
        }
        // if the abbreviation ends with a plural s, remove it
        if (remaining_abbr.size() > 0 && remaining_abbr.back() == 's') {
            remaining_abbr.pop_back();
        }

        std::deque<PagelessDocumentRect> raw_rects;
        std::vector<PagelessDocumentRect> merged_rects;
        CachedPageIndex& abbr_page_index = get_page_index(abbr_page);

        while (index > 0 && remaining_abbr.size() > 0){
            if (
                super_fast_search_index[index] == ' ' ||
                super_fast_search_index[index] == '\n' ||
                super_fast_search_index[index] == '-' ||
                (super_fast_search_index[index] > 127)
                ) {
                if (static_cast<size_t>(index + 1) < super_fast_search_index.size() &&
                    QChar(super_fast_search_index[index+1]).toLower() == QChar(remaining_abbr.back()).toLower()){
                    remaining_abbr.pop_back();
                    if (remaining_abbr.size() == 0) {
                        break;
                    }
                }
            }

            int char_in_page = index - super_fast_page_begin_indices[abbr_page];
            if (char_in_page < 0 || static_cast<size_t>(char_in_page) >= abbr_page_index.rects.size()) {
                break;
            }
            PagelessDocumentRect rect = abbr_page_index.rects[char_in_page];
            raw_rects.push_back(rect);

            index--;
        }

        if (raw_rects.size() > 0){
            merge_selected_character_rects(raw_rects, merged_rects, false);
            for (auto r : merged_rects){
                overview_highlight_rects.push_back(DocumentRect(r, abbr_page));
            }
            return DocumentPos{abbr_page, overview_highlight_rects[0].rect.x0, overview_highlight_rects[0].rect.y0};
        }

        return {};
    }

    return {};
}

int Document::find_reference_page_with_reference_text(std::wstring ref) {

    QStringList parts = QString::fromStdWString(ref).split(QRegularExpression("[ \\w\\(\\);,]"));
    QString largest_part = "";
    for (int i = 0; i < parts.size(); i++) {
        if (parts.at(i).size() > largest_part.size() ) {
            largest_part = parts.at(i);
        }
    }

    std::wstring query = largest_part.toStdWString();
    if (query.empty()) {
        return -1;
    }

    apply_pending_index_results();
    std::lock_guard guard(document_indexing_mutex);
    if (super_fast_search_index.empty()) {
        return -1;
    }

    auto searcher = std::default_searcher(query.begin(), query.end(), pred_case_sensitive);

    std::vector<int> found_indices;

    auto it = std::search(
        super_fast_search_index.begin(),
        super_fast_search_index.end(),
        searcher);

    for (; it != super_fast_search_index.end(); it = std::search(it + 1, super_fast_search_index.end(), searcher)) {
        int index = static_cast<int>(it - super_fast_search_index.begin());
        found_indices.push_back(index);
    }

    std::vector<int> filtered_indices;

    for (auto index : found_indices) {
        const int context_prev_size = 50;
        const int context_next_size = 400;
        int context_first = std::max(index - context_prev_size, 0);
        int context_last = std::min(index + context_next_size, static_cast<int>(super_fast_search_index.size()-1));
        bool found_all = true;

        for (int i = 0; i < parts.size(); i++) {
            if (parts[i].size() < 4 && parts[i].startsWith("et")) {
                continue;
            }
            if (parts[i].size() < 5 && parts[i].startsWith("al")) {
                continue;
            }

            if (parts[i].size() > 2) {
                std::wstring subquery = parts[i].toStdWString();
                auto subsearcher = std::default_searcher(subquery.begin(), subquery.end(), pred_case_sensitive);
                auto last = super_fast_search_index.begin() + context_last + 1;
                if (std::search(super_fast_search_index.begin() + context_first, last, subsearcher) == last) {
                    found_all = false;
                    break;
                }
            }
        }
        if (found_all) {
            filtered_indices.push_back(index);
        }
    }
    if (filtered_indices.size() > 0 && !super_fast_page_begin_indices.empty()) {

        size_t res_page = 0;
        while ((res_page + 1 < super_fast_page_begin_indices.size()) && super_fast_page_begin_indices[res_page + 1] < filtered_indices.back()) {
            res_page++;
        }

        return static_cast<int>(res_page);
    }
    return -1;

}

QJsonArray Document::get_bookmarks_json() {
    return export_array(bookmarks, get_checksum());
}

QJsonArray Document::get_highlights_json() {
    return export_array(highlights, get_checksum());
}

QJsonArray Document::get_portals_json() {
    return export_array(portals, get_checksum());
}

QJsonArray Document::get_marks_json() {
    return export_array(marks, get_checksum());
}

int DocumentManager::get_tab_index(const std::wstring& path) {
    auto found = std::find(tabs.begin(), tabs.end(), path);
    if (found != tabs.end()) {
        return found - tabs.begin();
    }
    return -1;
}


int DocumentManager::add_tab(const std::wstring& path) {
    int tab_index = get_tab_index(path);
    if (tab_index == -1) {
        tabs.push_back(path);
    }
    return tab_index;
}

void DocumentManager::remove_tab(const std::wstring& path) {
    int index = get_tab_index(path);
    if (index != -1) {
        tabs.erase(tabs.begin() + index);
    }
}

std::vector<std::wstring> DocumentManager::get_tabs() {
    return tabs;
}

std::wstring Document::detect_paper_name() {
    return detect_paper_name(context, doc);
}

std::wstring Document::detect_paper_name(fz_context* ctx, fz_document* doc_) {

    {
        std::lock_guard guard(paper_name_mutex);
        if (detected_paper_name.size() > 0) return detected_paper_name;
    }
    if (!ctx || !doc_) return L"";

    fz_stext_page* stext_page = get_stext_with_page_number(ctx, 0, doc_);
    // Pages from a worker's document bypass the main document's text cache.
    auto drop_text = [ctx](fz_stext_page* page) { fz_drop_stext_page(ctx, page); };
    std::unique_ptr<fz_stext_page, decltype(drop_text)> uncached_page(
        doc_ != this->doc ? stext_page : nullptr, drop_text);

    std::wstring result;
    if (stext_page) {

        fz_stext_block* max_block = nullptr;
        float max_block_area = -1;

        LL_ITER(block, stext_page->first_block) {

            if (block->type == FZ_STEXT_BLOCK_TEXT) {
                int num_chars_in_block = 0;
                float cum_block_char_volumes = 0;

                LL_ITER(line, block->u.t.first_line) {
                    LL_ITER(ch, line->first_char) {
                        if (ch->c < 128 && ch->c > 0) {
                            num_chars_in_block++;
                            PagelessDocumentRect char_rect = rect_from_quad(ch->quad);
                            float area = rect_area(char_rect);
                            cum_block_char_volumes += area;
                        }
                    }
                }

                if (is_block_vertical(block)) continue;

                if (num_chars_in_block > 10) {
                    float average_area = cum_block_char_volumes / num_chars_in_block;
                    if (average_area > max_block_area) {
                        max_block_area = average_area;
                        max_block = block;
                    }
                }
            }
        }
        if (max_block) {
            result = get_string_from_stext_block(max_block, true);
        }
        else {
            char buffer[1000];
            if (try_lookup_metadata_title(ctx, doc_, buffer, sizeof(buffer))) {
                result = utf8_decode(buffer);
            }
        }
    }

    if (doc_ == this->doc && !result.empty()) {
        std::lock_guard guard(paper_name_mutex);
        if (detected_paper_name.empty()) {
            detected_paper_name = result;
        }
    }
    return result;
}

PageIterator Document::page_iterator(int page_number) {
    fz_stext_page* page = get_stext_with_page_number(page_number);
    return PageIterator(page);
}

int Document::get_page_text_and_line_rects_after_rect(int page_number,
    AbsoluteRect after_,
    std::wstring& text,
    std::vector<PagelessDocumentRect>& line_rects,
    std::vector<PagelessDocumentRect>& char_rects){
    int index_into_page = 0;

    bool begun = false;
    DocumentRect after = after_.to_document(this);
    after.rect.y0 = after.rect.y1 = (after.rect.y0 + after.rect.y1) / 2;

    if (after.rect == fz_empty_rect) {
        begun = true;
    }

    for (auto [block, line, chr] : page_iterator(page_number)) {

        if (rects_intersect(after.rect, line->bbox)) {
            begun = true;
        }

        if (!begun) {
            index_into_page++;
        }

        if (chr->c > 0 && chr->c < 128) {
            if (begun) {
                if ((chr->next == nullptr) && (chr->c == '-')) continue;
                text.push_back(chr->c);

                line_rects.push_back(line->bbox);
                char_rects.push_back(fz_rect_from_quad(chr->quad));

                if (chr->next == nullptr) {
                    text.push_back(' ');

                    line_rects.push_back(line->bbox);
                    char_rects.push_back(fz_rect_from_quad(chr->quad));

                    if (line->next == nullptr) {
                        text.push_back('\n');

                        line_rects.push_back(line->bbox);
                        char_rects.push_back(fz_rect_from_quad(chr->quad));
                    }
                }
            }
        }

    }
    return index_into_page;
}

std::optional<AbsoluteRect> Document::get_rect_vertically(bool below, AbsoluteRect rect) {
    DocumentRect doc_rect = rect.to_document(this);
    if (doc_rect.page < 0) return {};

    float closest_distance = 100000;
    std::optional<DocumentRect> closest_rect = {};
    float page_rect_x = static_cast<float>(doc_rect.rect.center().x);

    for (auto [block, line, ch] : page_iterator(doc_rect.page)) {
        float h = std::abs(ch->quad.ul.y - ch->quad.ll.y);
        float current_y = below ? ch->quad.ll.y : ch->quad.ul.y;
        float threshold_y = below ? (doc_rect.rect.y1 + h / 2) : (doc_rect.rect.y0 - h / 2);
        bool threshold_reached = below ? (current_y > threshold_y) : (current_y < threshold_y);

        if (threshold_reached) {
            float distance = std::abs(ch->quad.lr.y - doc_rect.rect.y1) + std::abs(ch->quad.lr.x - page_rect_x);
            if (distance < closest_distance) {
                closest_distance = distance;
                closest_rect = DocumentRect(rect_from_quad(ch->quad), doc_rect.page);
            }
        }

    }
    if (closest_rect) {
        return closest_rect->to_absolute(this);
    }
    return {};
}

AbsoluteRect Document::to_absolute(int page, fz_quad quad) {
    return to_absolute(page, PagelessDocumentRect(rect_from_quad(quad)));
}

AbsoluteRect Document::to_absolute(int page, PagelessDocumentRect rect) {
    std::lock_guard guard(page_dims_mutex);
    float half_w = 0.0f;
    float accum_y = 0.0f;
    if (page >= 0 && static_cast<size_t>(page) < page_widths.size()) {
        half_w = page_widths[page] / 2;
    }
    if (page >= 0 && static_cast<size_t>(page) < accum_page_heights.size()) {
        accum_y = accum_page_heights[page];
    }
    return AbsoluteRect(fz_rect{
        rect.x0 - half_w,
        rect.y0 + accum_y,
        rect.x1 - half_w,
        rect.y1 + accum_y
    });
}

fz_context* Document::get_mupdf_context(){
    return context;
}

CachedPageIndex& Document::get_page_index(int page) {
    for (auto& [pn, cached] : cached_page_index) {
        if (pn == page) return cached;
    }

    if (cached_page_index.size() > 20) {
        cached_page_index.erase(cached_page_index.begin(), cached_page_index.begin() + 10);
    }

    CachedPageIndex index;
    fz_stext_page* stext_page = get_stext_with_page_number(page);
    if (stext_page) {
        std::vector<int> dummy_pages;
        std::vector<fz_stext_char*> flat_chars;
        get_flat_chars_from_stext_page(stext_page, flat_chars);
        flat_char_prism(flat_chars, page, index.text, dummy_pages, index.rects);
    }

    cached_page_index.push_back(std::make_pair(page, std::move(index)));
    return cached_page_index.back().second;
}

void Document::fill_search_result(SearchResult* result) {
    if (result->rects.size() > 0) return;

    int page = result->page;
    CachedPageIndex& page_index = get_page_index(page);

    int begin_index = std::max(0, result->begin_index_in_page);
    int end_index = result->end_index_in_page;

    std::deque<fz_rect> raw_rects;
    std::vector<fz_rect> compressed_rects;
    end_index = std::min<int>(end_index, page_index.rects.size());

    for (int i = begin_index; i < end_index; i++) {
        raw_rects.push_back(page_index.rects[i]);
    }

    merge_selected_character_rects(raw_rects, compressed_rects);
    result->rects = compressed_rects;
}

int Document::get_page_offset_into_super_fast_index(int from){
    apply_pending_index_results();
    std::lock_guard guard(document_indexing_mutex);
    if (from < 0 || static_cast<size_t>(from) >= super_fast_page_begin_indices.size()) {
        return 0;
    }
    return super_fast_page_begin_indices[from];
}

QString Document::get_rest_of_document_pages_text(int from) {
    apply_pending_index_results();
    std::lock_guard guard(document_indexing_mutex);
    if ((from >= 0) && static_cast<size_t>(from) < super_fast_page_begin_indices.size()) {
        int begin_idx = super_fast_page_begin_indices[from];
        if (begin_idx >= 0 && static_cast<size_t>(begin_idx) <= super_fast_search_index.size()) {
            return QString::fromStdWString(super_fast_search_index.substr(begin_idx));
        }
    }
    return "";
}

int Document::get_page_from_character_offset_unlocked(int offset) const {
    if (super_fast_page_begin_indices.empty()) {
        return 0;
    }
    auto it = std::lower_bound(super_fast_page_begin_indices.begin(), super_fast_page_begin_indices.end(), offset);
    if (it == super_fast_page_begin_indices.begin()) {
        return 0;
    }
    return static_cast<int>(std::prev(it) - super_fast_page_begin_indices.begin());
}

int Document::get_page_from_character_offset(int offset){
    apply_pending_index_results();
    std::lock_guard guard(document_indexing_mutex);
    return get_page_from_character_offset_unlocked(offset);
}

bool Document::load_extras() {
    QString extras_file_path = QString::fromStdWString(get_extras_file_path());
    QFileInfo extras_file_info = QFileInfo(extras_file_path);
    if (extras_file_info.exists()) {
        QFile extras_file = QFile(extras_file_path);
        if (extras_file.open(QIODevice::ReadOnly)) {
            QByteArray data = extras_file.readAll();
            QJsonDocument json_doc = QJsonDocument::fromJson(data);
            extras = json_doc.object();
            extras_file.close();
            return true;
        }
    }
    return false;

}

bool Document::persist_extras() {
    QString extras_file_path = QString::fromStdWString(get_extras_file_path());
    QFile extras_file = QFile(extras_file_path);
    if (!extras.isEmpty()) {
        if (extras_file.open(QIODevice::WriteOnly)) {
            QJsonDocument doc;
            doc.setObject(extras);
            QByteArray data = doc.toJson();
            extras_file.write(data);
            extras_file.close();
            return true;
        }
    }

    return false;
}
std::optional<QVariant> Document::get_extra(QString name) {
    if (extras.find(name) != extras.end()) {
        return extras[name].toVariant();
    }
    return {};
}

std::wstring Document::get_detected_paper_name_if_exists() {
    std::lock_guard guard(paper_name_mutex);
    return detected_paper_name;
}


std::wstring& Document::get_super_fast_search_index() {
    apply_pending_index_results();
    return super_fast_search_index;
}

std::vector<int>& Document::get_super_fast_search_page_indices() {
    apply_pending_index_results();
    return super_fast_page_begin_indices;
}


fz_stext_char* Document::get_next_char_after_selection(int page_number, fz_point document_point){
    fz_stext_page* stext_page = get_stext_with_page_number(context, page_number, doc);
    if (!stext_page) return nullptr;

    std::vector<fz_stext_char*> flat_chars;
    get_flat_chars_from_stext_page(stext_page, flat_chars);

    int location_index = -1;
    fz_stext_char* char_begin = find_closest_char_to_document_point(flat_chars, document_point, &location_index);
    if (char_begin && location_index >= 0) {
        if (static_cast<size_t>(location_index + 1) < flat_chars.size()) {
            fz_stext_char* next_char = flat_chars[location_index + 1];
            return next_char;
        }
    }
    return nullptr;
}

std::wstring Document::get_metadata_value(const char* key) const {
    if (!context || !doc || !key) return L"";
    char buf[1024];
    if (try_lookup_metadata(context, doc, key, buf, sizeof(buf))) {
        return utf8_decode(buf);
    }
    return L"";
}

ExtractedCitation Document::extract_citation_metadata() {
    std::wstring page_text;
    const int pages_to_scan = std::min(2, num_pages());
    for (int p = 0; p < pages_to_scan; ++p) {
        fz_stext_page* stext = get_stext_with_page_number(p);
        if (!stext) continue;
        std::vector<fz_stext_char*> flat_chars;
        get_flat_chars_from_stext_page(stext, flat_chars, false);
        for (fz_stext_char* ch : flat_chars) {
            if (!ch) continue;
            page_text.push_back(static_cast<wchar_t>(ch->c));
        }
        page_text.push_back(L'\n');
    }

    ExtractedCitation cit = extract_citation_identifiers(page_text);
    cit.title = get_metadata_value(FZ_META_INFO_TITLE);
    if (cit.title.empty()) {
        cit.title = detect_paper_name();
    }
    cit.author = get_metadata_value(FZ_META_INFO_AUTHOR);
    std::wstring cdate = get_metadata_value("info:CreationDate");
    std::string cdate_utf8 = utf8_encode(cdate);
    for (size_t i = 0; i + 4 <= cdate_utf8.size(); ++i) {
        if ((cdate_utf8[i] == '1' || cdate_utf8[i] == '2') &&
            std::isdigit(static_cast<unsigned char>(cdate_utf8[i + 1])) &&
            std::isdigit(static_cast<unsigned char>(cdate_utf8[i + 2])) &&
            std::isdigit(static_cast<unsigned char>(cdate_utf8[i + 3]))) {
            cit.year = cdate_utf8.substr(i, 4);
            break;
        }
    }
    return cit;
}

std::wstring Document::export_annotations_markdown(const std::wstring& display_title) const {
    struct TocSectionEntry {
        float abs_y;
        int depth;
        std::wstring title;
    };
    std::vector<TocSectionEntry> toc_sections;

    std::vector<float> local_accum;
    {
        std::lock_guard<std::recursive_mutex> guard(const_cast<std::recursive_mutex&>(page_dims_mutex));
        local_accum = accum_page_heights;
    }
    auto page_to_y = [&](int page, float rel_y) -> float {
        if (page >= 0 && static_cast<size_t>(page) < local_accum.size()) {
            return local_accum[page] + std::max(0.0f, rel_y);
        }
        return rel_y;
    };
    auto y_to_page_1based = [&](float y) -> int {
        if (local_accum.empty()) return 1;
        auto it = std::upper_bound(local_accum.begin(), local_accum.end(), y);
        int idx = static_cast<int>(it - local_accum.begin()) - 1;
        return std::max(0, idx) + 1;
    };

    const auto& roots = !top_level_toc_nodes.empty() ? top_level_toc_nodes : created_top_level_toc_nodes;
    std::function<void(const std::vector<TocNode*>&, int)> collect_toc =
        [&](const std::vector<TocNode*>& nodes, int depth) {
            for (const TocNode* n : nodes) {
                if (!n) continue;
                toc_sections.push_back({page_to_y(n->page, n->y), depth, n->title});
                collect_toc(n->children, depth + 1);
            }
        };
    collect_toc(roots, 0);
    std::sort(toc_sections.begin(), toc_sections.end(),
              [](const TocSectionEntry& a, const TocSectionEntry& b) { return a.abs_y < b.abs_y; });

    struct NoteItem {
        float abs_y;
        std::wstring kind;
        std::wstring body;
        std::wstring note;
    };
    std::vector<NoteItem> items;
    for (const Highlight& hl : get_highlights_sorted()) {
        float y = std::min(hl.selection_begin.y, hl.selection_end.y);
        std::wstring kind = L"Highlight ";
        kind.push_back(static_cast<wchar_t>(hl.type));
        items.push_back({y, kind, hl.description, hl.text_annot});
    }
    for (const BookMark& bm : get_sorted_bookmarks()) {
        float y = bm.begin_y > -1.0f ? bm.begin_y : bm.y_offset_;
        items.push_back({y, L"Bookmark", bm.description, L""});
    }
    std::sort(items.begin(), items.end(), [](const NoteItem& a, const NoteItem& b) { return a.abs_y < b.abs_y; });

    std::wstring doc_title = display_title;
    if (doc_title.empty()) {
        doc_title = Path(file_name).filename().value_or(file_name);
    }

    std::wstringstream out;
    out << L"# " << doc_title << L"\n\n";
    if (items.empty()) {
        out << L"_No highlights or bookmarks recorded._\n";
        return out.str();
    }

    std::wstring active_section;
    for (const auto& item : items) {
        std::wstring section_name = L"Document Notes";
        for (const auto& sec : toc_sections) {
            if (sec.abs_y <= item.abs_y + 1.0f) {
                section_name = sec.title;
            }
            else {
                break;
            }
        }
        if (section_name != active_section) {
            active_section = section_name;
            out << L"## " << active_section << L"\n\n";
        }
        int page1 = y_to_page_1based(item.abs_y);
        out << L"- **[" << item.kind << L" · p. " << page1 << L"]** " << item.body << L"\n";
        if (!item.note.empty()) {
            out << L"  - *Note:* " << item.note << L"\n";
        }
    }
    return out.str();
}

std::vector<ColumnSpan> Document::get_page_columns(int page) {
    auto cached = cached_page_columns.find(page);
    if (cached != cached_page_columns.end()) {
        return cached->second;
    }

    float pw = get_page_width(page);
    float ph = get_page_height(page);
    if (pw <= 0.0f || ph <= 0.0f || page < 0 || page >= num_pages()) {
        return {};
    }

    constexpr int kBins = 128;
    std::array<bool, kBins> occupied{};
    struct LineSpan {
        float x0;
        float x1;
        float y0;
        float y1;
    };
    std::vector<LineSpan> lines;

    if (fz_stext_page* stext = get_stext_with_page_number(page)) {
        LL_ITER(block, stext->first_block) {
            if (!block || block->type != FZ_STEXT_BLOCK_TEXT) continue;
            LL_ITER(line, block->u.t.first_line) {
                if (!line) continue;
                float lx0 = line->bbox.x0;
                float lx1 = line->bbox.x1;
                float ly0 = line->bbox.y0;
                float ly1 = line->bbox.y1;
                float lw = lx1 - lx0;
                // Ignore empty lines and full-width spanning titles/headers/abstracts when finding gutters.
                if (lw <= 1.0f || lw > pw * 0.62f) continue;
                lines.push_back({std::clamp(lx0, 0.0f, pw), std::clamp(lx1, 0.0f, pw),
                                 std::clamp(ly0, 0.0f, ph), std::clamp(ly1, 0.0f, ph)});
                int b0 = std::clamp(static_cast<int>((lx0 / pw) * kBins), 0, kBins - 1);
                int b1 = std::clamp(static_cast<int>((lx1 / pw) * kBins), 0, kBins - 1);
                for (int b = b0; b <= b1; ++b) {
                    occupied[b] = true;
                }
            }
        }
    }

    // Fallback for scanned PDFs without stext lines: inspect small pixmap luminance columns.
    if (lines.empty()) {
        if (fz_pixmap* pix = get_small_pixmap(page)) {
            if (pix->w > 0 && pix->h > 0 && pix->samples && pix->n >= 1) {
                for (int b = 0; b < kBins; ++b) {
                    int px0 = (b * pix->w) / kBins;
                    int px1 = std::max(px0 + 1, ((b + 1) * pix->w) / kBins);
                    int dark_pixels = 0;
                    for (int y = 0; y < pix->h; y += 2) {
                        const unsigned char* row = pix->samples + static_cast<size_t>(y) * pix->stride;
                        for (int x = px0; x < px1; ++x) {
                            if (row[x * pix->n] < 235) {
                                ++dark_pixels;
                            }
                        }
                    }
                    if (dark_pixels >= 3) {
                        occupied[b] = true;
                    }
                }
            }
        }
    }

    // Bridge 1-bin micro-gaps and partition occupied bin runs separated by >= 3 empty bins (~2.3% width).
    std::vector<std::pair<int, int>> bin_runs;
    int run_start = -1;
    int empty_run = 0;
    for (int b = 0; b < kBins; ++b) {
        if (occupied[b]) {
            if (run_start == -1) {
                run_start = b;
            }
            empty_run = 0;
        }
        else if (run_start != -1) {
            ++empty_run;
            if (empty_run >= 3) {
                int run_end = b - empty_run;
                if ((run_end - run_start + 1) >= 8) {
                    bin_runs.emplace_back(run_start, run_end);
                }
                run_start = -1;
                empty_run = 0;
            }
        }
    }
    if (run_start != -1) {
        int run_end = kBins - 1 - empty_run;
        if ((run_end - run_start + 1) >= 8) {
            bin_runs.emplace_back(run_start, run_end);
        }
    }

    std::vector<ColumnSpan> cols;
    if (bin_runs.size() <= 1) {
        float x0 = 0.0f;
        float x1 = pw;
        float top_y = 0.0f;
        float bottom_y = ph;
        if (!lines.empty()) {
            x0 = pw;
            x1 = 0.0f;
            top_y = ph;
            bottom_y = 0.0f;
            for (const auto& ln : lines) {
                x0 = std::min(x0, ln.x0);
                x1 = std::max(x1, ln.x1);
                top_y = std::min(top_y, ln.y0);
                bottom_y = std::max(bottom_y, ln.y1);
            }
        }
        cols.push_back({x0 - pw * 0.5f, x1 - pw * 0.5f, top_y, bottom_y});
    }
    else {
        cols.reserve(bin_runs.size());
        for (const auto& run : bin_runs) {
            float rx0 = (static_cast<float>(run.first) / kBins) * pw;
            float rx1 = (static_cast<float>(run.second + 1) / kBins) * pw;
            float cx0 = rx0;
            float cx1 = rx1;
            float ctop = 0.0f;
            float cbot = ph;
            if (!lines.empty()) {
                bool found = false;
                for (const auto& ln : lines) {
                    float mid = 0.5f * (ln.x0 + ln.x1);
                    if (mid >= rx0 && mid <= rx1) {
                        if (!found) {
                            cx0 = ln.x0;
                            cx1 = ln.x1;
                            ctop = ln.y0;
                            cbot = ln.y1;
                            found = true;
                        }
                        else {
                            cx0 = std::min(cx0, ln.x0);
                            cx1 = std::max(cx1, ln.x1);
                            ctop = std::min(ctop, ln.y0);
                            cbot = std::max(cbot, ln.y1);
                        }
                    }
                }
            }
            cols.push_back({cx0 - pw * 0.5f, cx1 - pw * 0.5f, ctop, cbot});
        }
    }

    cached_page_columns[page] = cols;
    return cols;
}
