#include <algorithm>
#include <cmath>
#include <limits>

#include <qcolor.h>
#include <QMouseEvent>
#include <qapplication.h>
#include <qdatetime.h>
#include <qfile.h>

#include "pdf_view_widget.h"
#include "book.h"
#include "document.h"
#include "document_view.h"
#include "pdf_renderer.h"
#include "config.h"
#include "utils.h"

extern bool RECTO_VERSO_ADJUSTMENT;
extern bool DEBUG_DISPLAY_FREEHAND_POINTS;
extern bool DEBUG_SMOOTH_FREEHAND_DRAWINGS;
extern float GAMMA;
extern float BACKGROUND_COLOR[3];
extern float DARK_MODE_BACKGROUND_COLOR[3];
extern float CUSTOM_COLOR_MODE_EMPTY_BACKGROUND_COLOR[3];
extern float DARK_MODE_CONTRAST;
extern float ZOOM_INC_FACTOR;
extern float SCROLL_ZOOM_INC_FACTOR;
extern float VERTICAL_MOVE_AMOUNT;
extern float HIGHLIGHT_COLORS[26 * 3];
extern bool SHOULD_DRAW_UNRENDERED_PAGES;
extern float CUSTOM_BACKGROUND_COLOR[3];
extern float CUSTOM_TEXT_COLOR[3];
extern bool RERENDER_OVERVIEW;
extern bool RULER_MODE;
extern float PAGE_SEPARATOR_WIDTH;
extern float PAGE_SEPARATOR_COLOR[3];
extern float RULER_PADDING;
extern float OVERVIEW_SIZE[2];
extern float OVERVIEW_OFFSET[2];
extern float FASTREAD_OPACITY;
extern bool PRERENDER_NEXT_PAGE;
extern bool DIRECTIONAL_LOOKAHEAD;
extern int PRERENDERED_PAGE_COUNT;
extern bool SHOULD_HIGHLIGHT_LINKS;
extern bool SHOULD_HIGHLIGHT_UNSELECTED_SEARCH;
extern float UNSELECTED_SEARCH_HIGHLIGHT_COLOR[3];
extern int KEYBOARD_SELECT_FONT_SIZE;
extern float CUSTOM_COLOR_CONTRAST;
extern float DISPLAY_RESOLUTION_SCALE;
extern float KEYBOARD_SELECT_BACKGROUND_COLOR[4];
extern float KEYBOARD_SELECT_TEXT_COLOR[4];
extern bool ALPHABETIC_LINK_TAGS;
extern int NUM_H_SLICES;
extern int NUM_V_SLICES;
extern bool SLICED_RENDERING;
//extern float BOOKMARK_RECT_SIZE;
extern bool RENDER_FREETEXT_BORDERS;
extern float FREETEXT_BOOKMARK_FONT_SIZE;
extern float STRIKE_LINE_WIDTH;
extern std::wstring RULER_DISPLAY_MODE;
extern float RULER_COLOR[3];
extern float RULER_MARKER_COLOR[3];
extern float HIDE_SYNCTEX_HIGHLIGHT_TIMEOUT;
extern bool ADJUST_ANNOTATION_COLORS_FOR_DARK_MODE;
extern bool HIDE_OVERLAPPING_LINK_LABELS;
extern bool PRESERVE_IMAGE_COLORS;
extern bool INVERTED_PRESERVED_IMAGE_COLORS;
extern bool INVERT_SELECTED_TEXT;
extern bool SAME_WIDTH;

extern int NUM_PRERENDERED_NEXT_SLIDES;
extern int NUM_PRERENDERED_PREV_SLIDES;

extern float DEFAULT_SEARCH_HIGHLIGHT_COLOR[3];
extern float DEFAULT_LINK_HIGHLIGHT_COLOR[3];
extern float DEFAULT_SYNCTEX_HIGHLIGHT_COLOR[3];
extern float DEFAULT_TEXT_HIGHLIGHT_COLOR[3];
extern float DEFAULT_VERTICAL_LINE_COLOR[4];
extern float KEYBOARD_SELECTED_TAG_TEXT_COLOR[4];
extern float KEYBOARD_SELECTED_TAG_BACKGROUND_COLRO[4];

extern int RULER_UNDERLINE_PIXEL_WIDTH;
extern UIRect PORTRAIT_EDIT_PORTAL_UI_RECT;
extern UIRect LANDSCAPE_EDIT_PORTAL_UI_RECT;

extern UIRect PORTRAIT_BACK_UI_RECT;
extern UIRect PORTRAIT_FORWARD_UI_RECT;
extern UIRect LANDSCAPE_BACK_UI_RECT;
extern UIRect LANDSCAPE_FORWARD_UI_RECT;
extern UIRect PORTRAIT_VISUAL_MARK_PREV;
extern UIRect PORTRAIT_VISUAL_MARK_NEXT;
extern UIRect LANDSCAPE_VISUAL_MARK_PREV;
extern UIRect LANDSCAPE_VISUAL_MARK_NEXT;
extern UIRect PORTRAIT_MIDDLE_LEFT_UI_RECT;
extern UIRect PORTRAIT_MIDDLE_RIGHT_UI_RECT;
extern UIRect LANDSCAPE_MIDDLE_LEFT_UI_RECT;
extern UIRect LANDSCAPE_MIDDLE_RIGHT_UI_RECT;
extern UIRect PORTRAIT_EDIT_PORTAL_UI_RECT;
extern UIRect LANDSCAPE_EDIT_PORTAL_UI_RECT;

extern std::wstring BACK_RECT_TAP_COMMAND;
extern std::wstring BACK_RECT_HOLD_COMMAND;
extern std::wstring FORWARD_RECT_TAP_COMMAND;
extern std::wstring FORWARD_RECT_HOLD_COMMAND;
extern std::wstring TOP_CENTER_TAP_COMMAND;
extern std::wstring TOP_CENTER_HOLD_COMMAND;
extern std::wstring VISUAL_MARK_NEXT_TAP_COMMAND;
extern std::wstring VISUAL_MARK_NEXT_HOLD_COMMAND;
extern std::wstring VISUAL_MARK_PREV_TAP_COMMAND;
extern std::wstring VISUAL_MARK_PREV_HOLD_COMMAND;
extern std::wstring MIDDLE_LEFT_RECT_TAP_COMMAND;
extern std::wstring MIDDLE_LEFT_RECT_HOLD_COMMAND;
extern std::wstring MIDDLE_RIGHT_RECT_TAP_COMMAND;
extern std::wstring MIDDLE_RIGHT_RECT_HOLD_COMMAND;
extern std::wstring MIDDLE_RIGHT_RECT_HOLD_COMMAND;
extern std::wstring TOP_CENTER_TAP_COMMAND;
extern std::wstring TOP_CENTER_HOLD_COMMAND;
extern std::wstring TAG_FONT_FACE;

extern bool BACKGROUND_PIXEL_FIX;

float g_quad_vertex[] = {
    -1.0f, -1.0f,
    1.0f, -1.0f,
    -1.0f, 1.0f,
    1.0f, 1.0f
};

float g_quad_uvs[] = {
    0.0f, 0.0f,
    1.0f, 0.0f,
    0.0f, 1.0f,
    1.0f, 1.0f
};

float g_quad_uvs_rotated[] = {
    0.0f, 1.0f,
    0.0f, 0.0f,
    1.0f, 1.0f,
    1.0f, 0.0f
};

float rotation_uvs[4][8] = {
    {
    0.0f, 0.0f,
    1.0f, 0.0f,
    0.0f, 1.0f,
    1.0f, 1.0f
    },
    {
    0.0f, 1.0f,
    0.0f, 0.0f,
    1.0f, 1.0f,
    1.0f, 0.0f
    },
    {
    1.0f, 1.0f,
    0.0f, 1.0f,
    1.0f, 0.0f,
    0.0f, 0.0f
    },
    {
    1.0f, 0.0f,
    1.0f, 1.0f,
    0.0f, 0.0f,
    0.0f, 1.0f
    },
};



void generate_bezier_with_endpoints_and_velocity(
    Vec<float, 2> p0, 
    Vec<float, 2> p1, 
    Vec<float, 2> v0, 
    Vec<float, 2> v1, 
    int n_points,
    float thickness,
    std::vector<FreehandDrawingPoint>& output
    ) {
    float alpha = 1.0f / n_points;
    auto q0 = p0;
    auto q1 = v0;
    auto q2 = (p1 - p0) * 3 - v0 * 2 - v1;
    auto q3 = (p0 - p1) * 2 + v0 + v1;

    for (int i = 0; i < n_points; i++) {
        float t = alpha * i;
        float tt = t * t;
        float ttt = tt * t;
        Vec<float, 2> point = q0 + q1 *t + q2 * tt + q3 * ttt;
        output.push_back(FreehandDrawingPoint{AbsoluteDocumentPos{point.x(), point.y()}, thickness});
    }

}

bool num_slices_for_page_rect(PagelessDocumentRect page_rect, int* h_slices, int* v_slices) {
    /*
    determines the number of vertical/horizontal slices when rendering
    normally we don't use slicing when SLICED_RENDERING is false, unless
    there is a giant page which would crash the application if we tried rendering
    it as a single page
    returns true if we are using sliced rendering
    */
    if (page_rect.y1 > 2000.0) {
        *v_slices = static_cast<int>(page_rect.y1 / 500.0f);
        if (SLICED_RENDERING) {
            *h_slices = NUM_H_SLICES;
            return true;
        }
        else {
            *h_slices = 1;
            return true;
        }
    }
    else {
        if (SLICED_RENDERING) {
            *h_slices = NUM_H_SLICES;
            *v_slices = NUM_V_SLICES;
            return true;
        }
        else {
            *h_slices = 1;
            *v_slices = 1;
            return false;
        }
    }
}

void PdfViewWidget::initializeScene() {

    if (!scene_resources.is_initialized) {
        scene_resources.is_initialized = true;
        scene_resources.rendered_program = Gpu::Page;
        scene_resources.rendered_dark_program = Gpu::DarkPage;
        scene_resources.custom_color_program = Gpu::CustomPage;
        scene_resources.unrendered_program = Gpu::Placeholder;
        scene_resources.highlight_program = Gpu::Highlight;
        scene_resources.vertical_line_program = Gpu::Ruler;
        scene_resources.vertical_line_dark_program = Gpu::DarkRuler;
        scene_resources.separator_program = Gpu::Separator;
        scene_resources.stencil_program = Gpu::Stencil;
        scene_resources.line_program = Gpu::Freehand;
        scene_resources.compiled_drawing_program = Gpu::CompiledLine;
        scene_resources.compiled_dots_program = Gpu::CompiledDot;

        scene_resources.dark_mode_contrast_uniform_location = uniformLocation(scene_resources.rendered_dark_program, "contrast");
        //scene_resources.gamma_uniform_location = uniformLocation(scene_resources.rendered_program, "gamma");

        scene_resources.highlight_color_uniform_location = uniformLocation(scene_resources.highlight_program, "highlight_color");
        scene_resources.highlight_opacity_uniform_location = uniformLocation(scene_resources.highlight_program, "opacity");

        scene_resources.line_color_uniform_location = uniformLocation(scene_resources.vertical_line_program, "line_color");
        scene_resources.line_time_uniform_location = uniformLocation(scene_resources.vertical_line_program, "time");

        scene_resources.custom_color_transform_uniform_location = uniformLocation(scene_resources.custom_color_program, "transform_matrix");

        scene_resources.separator_background_color_uniform_location = uniformLocation(scene_resources.separator_program, "background_color");
        scene_resources.freehand_line_color_uniform_location = uniformLocation(scene_resources.line_program, "line_color");

        scene_resources.compiled_drawing_offset_uniform_location = uniformLocation(scene_resources.compiled_drawing_program, "offset");
        scene_resources.compiled_drawing_scale_uniform_location = uniformLocation(scene_resources.compiled_drawing_program, "scale");
        scene_resources.compiled_drawing_colors_uniform_location = uniformLocation(scene_resources.compiled_drawing_program, "type_colors");

        scene_resources.compiled_dot_color_uniform_location = uniformLocation(scene_resources.compiled_dots_program, "type_colors");
        scene_resources.compiled_dot_offset_uniform_location = uniformLocation(scene_resources.compiled_dots_program, "offset");
        scene_resources.compiled_dot_scale_uniform_location = uniformLocation(scene_resources.compiled_dots_program, "scale");

        createBuffers(1, &scene_resources.vertex_buffer_object);
        createBuffers(1, &scene_resources.uv_buffer_object);
        createBuffers(1, &scene_resources.line_points_buffer_object);

        bindBuffer(Gpu::ArrayBuffer, scene_resources.vertex_buffer_object);
        bufferData(Gpu::ArrayBuffer, sizeof(g_quad_vertex), g_quad_vertex, Gpu::DynamicDraw);

        bindBuffer(Gpu::ArrayBuffer, scene_resources.uv_buffer_object);
        bufferData(Gpu::ArrayBuffer, sizeof(g_quad_uvs), g_quad_uvs, Gpu::DynamicDraw);

    }

    // Geometry layouts belong to this widget.
    createVertexLayouts(1, &vertex_array_object);
    bindVertexLayout(vertex_array_object);

    bindBuffer(Gpu::ArrayBuffer, scene_resources.vertex_buffer_object);
    vertexAttribute(0, 2, Gpu::Float, false, 0, 0);

    bindBuffer(Gpu::ArrayBuffer, scene_resources.uv_buffer_object);
    vertexAttribute(1, 2, Gpu::Float, false, 0, 0);
}

void PdfViewWidget::resizeScene(int w, int h) {

    if (document_view) {
        document_view->on_view_size_change(w, h);
    }
}

void PdfViewWidget::render_line_window(RenderHandle program, float gl_vertical_pos, std::optional<NormalizedWindowRect> ruler_rect) {


    float bar_height = 4.0f;

    float bar_data[] = {
        -1, gl_vertical_pos,
        1, gl_vertical_pos,
        -1, gl_vertical_pos - bar_height,
        1, gl_vertical_pos - bar_height
    };


    disable(Gpu::CullFace);
    useProgram(program);

    //const float* vertical_line_color = config_manager->get_config<float>(L"vertical_line_color");
    std::array<float, 4> vertical_line_color = cc4(DEFAULT_VERTICAL_LINE_COLOR);

    uniform4fv(scene_resources.line_color_uniform_location,
        1,
        &vertical_line_color[0]);

    float time = -QDateTime::currentDateTime().msecsTo(creation_time);
    uniform1f(scene_resources.line_time_uniform_location, time);

    enableAttribute(0);
    enableAttribute(1);
    enable(Gpu::Blend);
    blendFuncSeparate(Gpu::SrcAlpha, Gpu::OneMinusSrcAlpha, Gpu::One, Gpu::One);
    //bufferData(Gpu::ArrayBuffer, sizeof(line_data), line_data, Gpu::DynamicDraw);
    //drawArrays(Gpu::Lines, 0, 2);

    bindBuffer(Gpu::ArrayBuffer, scene_resources.vertex_buffer_object);
    bufferData(Gpu::ArrayBuffer, sizeof(bar_data), bar_data, Gpu::DynamicDraw);
    drawArrays(Gpu::TriangleStrip, 0, 4);

    if (RULER_MODE && ruler_rect.has_value()) {
        float gl_vertical_begin_pos = ruler_rect->y0;
        float ruler_left_pos = ruler_rect->x0;
        float ruler_right_pos = ruler_rect->x1;
        float top_bar_data[] = {
            -1, gl_vertical_begin_pos + bar_height,
            1, gl_vertical_begin_pos + bar_height,
            -1, gl_vertical_begin_pos,
            1, gl_vertical_begin_pos
        };

        float left_bar_data[] = {
            -1, gl_vertical_begin_pos,
            ruler_left_pos, gl_vertical_begin_pos,
            -1, gl_vertical_pos,
            ruler_left_pos, gl_vertical_pos
        };
        float right_bar_data[] = {
            ruler_right_pos, gl_vertical_begin_pos,
            1, gl_vertical_begin_pos,
            ruler_right_pos, gl_vertical_pos,
            1, gl_vertical_pos
        };

        bufferData(Gpu::ArrayBuffer, sizeof(top_bar_data), top_bar_data, Gpu::DynamicDraw);
        drawArrays(Gpu::TriangleStrip, 0, 4);

        bufferData(Gpu::ArrayBuffer, sizeof(left_bar_data), left_bar_data, Gpu::DynamicDraw);
        drawArrays(Gpu::TriangleStrip, 0, 4);

        bufferData(Gpu::ArrayBuffer, sizeof(right_bar_data), right_bar_data, Gpu::DynamicDraw);
        drawArrays(Gpu::TriangleStrip, 0, 4);
    }

    disableAttribute(0);
    disableAttribute(1);
    disable(Gpu::Blend);

}
void PdfViewWidget::render_highlight_window(RenderHandle program, NormalizedWindowRect window_rect, int flags, int line_width_in_pixels) {

    if (is_rotated() || document_view->get_view_height() <= 0) {
        return;
    }

    float scale_factor = document_view->get_zoom_level() / document_view->get_view_height();

    float line_width_window = STRIKE_LINE_WIDTH * scale_factor;

    if (line_width_in_pixels > 0){
        line_width_window = static_cast<float>(line_width_in_pixels) / document_view->get_view_height();
    }

    enable(Gpu::Blend);
    if (flags & HighlightRenderFlags::HRF_INVERTED) {
        blendFuncSeparate(Gpu::OneMinusDstColor, Gpu::Zero, Gpu::One, Gpu::Zero);
    }
    else {
        blendFuncSeparate(Gpu::SrcAlpha, Gpu::OneMinusSrcAlpha, Gpu::One, Gpu::One);
    }
    disable(Gpu::CullFace);

    useProgram(program);
    enableAttribute(0);
    enableAttribute(1);

    if (flags & HRF_UNDERLINE) {
        float underline_data[] = {
            window_rect.x0, window_rect.y1 + line_width_window,
            window_rect.x1, window_rect.y1 + line_width_window,
            window_rect.x0, window_rect.y1 - line_width_window,
            window_rect.x1, window_rect.y1 - line_width_window
        };
        bufferData(Gpu::ArrayBuffer, sizeof(underline_data), underline_data, Gpu::DynamicDraw);
    }
    else if (flags & HRF_STRIKE) {
        float strike_data[] = {
            window_rect.x0, (window_rect.y1 + window_rect.y0) / 2 ,
            window_rect.x1, (window_rect.y1 + window_rect.y0) / 2 ,
            window_rect.x0, (window_rect.y1 + window_rect.y0) / 2 - 2 * line_width_window,
            window_rect.x1, (window_rect.y1 + window_rect.y0) / 2 - 2 * line_width_window
        };
        bufferData(Gpu::ArrayBuffer, sizeof(strike_data), strike_data, Gpu::DynamicDraw);
    }
    else {
        float quad_vertex_data[] = {
            window_rect.x0, window_rect.y1,
            window_rect.x1, window_rect.y1,
            window_rect.x0, window_rect.y0,
            window_rect.x1, window_rect.y0
        };
        bufferData(Gpu::ArrayBuffer, sizeof(quad_vertex_data), quad_vertex_data, Gpu::DynamicDraw);
    }


    // no need to draw the fill color if we are in underline/strike mode
    if (flags & HRF_FILL) {
        drawArrays(Gpu::TriangleStrip, 0, 4);
    }

    if (flags & HRF_BORDER) {
        float line_data[] = {
            window_rect.x0, window_rect.y0,
            window_rect.x1, window_rect.y0,
            window_rect.x1, window_rect.y1,
            window_rect.x0, window_rect.y1
        };

        disable(Gpu::Blend);
        bufferData(Gpu::ArrayBuffer, sizeof(line_data), line_data, Gpu::DynamicDraw);
        drawArrays(Gpu::LineLoop, 0, 4);
    }
    if (flags & HRF_UNDERLINE) {
        disable(Gpu::Blend);
        drawArrays(Gpu::TriangleStrip, 0, 4);
    }

    if (flags & HRF_STRIKE) {
        disable(Gpu::Blend);
        drawArrays(Gpu::TriangleStrip, 0, 4);
    }
}

void PdfViewWidget::render_highlight_absolute(RenderHandle program, AbsoluteRect absolute_document_rect, int flags) {
    NormalizedWindowRect window_rect;
    if (scratchpad) {
        window_rect = scratchpad->absolute_to_window_rect(absolute_document_rect);
    }
    else {
        window_rect = absolute_document_rect.to_window_normalized(document_view);
    }
    render_highlight_window(program, window_rect, flags);
}

void PdfViewWidget::render_highlight_document(RenderHandle program, DocumentRect doc_rect, int flags) {
    NormalizedWindowRect window_rect = doc_rect.to_window_normalized(document_view);
    render_highlight_window(program, window_rect, flags);
}

void PdfViewWidget::render_scratchpad() {

    /* bool use_cached_framebuffer = can_use_cached_scratchpad_framebuffer(); */

    beginGpuSection();
    clear_background_color();
    endGpuSection();

    for (auto [pixmap, rect] : scratchpad->pixmaps) {
        WindowRect window_rect = rect.to_window(scratchpad);

        QRect window_qrect = QRect(
            window_rect.x0,
            window_rect.y0,
            window_rect.width(),
            window_rect.height()
        );
        overlayPainter()->drawPixmap(window_qrect, pixmap);
    }

    for (auto [pixmap, rect] : moving_pixmaps) { // highlight moving pixmaps
        WindowRect window_rect = rect.to_window(scratchpad);
        QRect window_qrect = QRect(window_rect.x0, window_rect.y0, window_rect.width(), window_rect.height());
        overlayPainter()->fillRect(window_qrect.adjusted(-2, -2, 2, 2), QColor(255, 255, 0));
        overlayPainter()->drawPixmap(window_qrect, pixmap);
    }

    /* if (use_cached_framebuffer) { */
    /*     overlayPainter()->drawImage(rect(), cached_framebuffer.value()); */
    /* } */

    beginGpuSection();

    disable(Gpu::CullFace);
    disable(Gpu::Blend);
    bindVertexLayout(vertex_array_object);
    bind_default();


    std::vector<FreehandDrawing> pending_drawing;
    if (current_drawing.points.size() > 1) {
        pending_drawing.push_back(current_drawing);
    }


     //std::vector<FreehandDrawing> debug_darwings;
     //std::vector<FreehandDrawingPoint> debug_points;

     //debug_points.push_back(FreehandDrawingPoint{ AbsoluteDocumentPos{-100, 0}, 1 });
     //debug_points.push_back(FreehandDrawingPoint{ AbsoluteDocumentPos{0, 100}, 1 });
     //debug_points.push_back(FreehandDrawingPoint{ AbsoluteDocumentPos{100, 0}, 1 });
     //debug_points.push_back(FreehandDrawingPoint{ AbsoluteDocumentPos{200, -100}, 1 });
     //debug_points.push_back(FreehandDrawingPoint{ AbsoluteDocumentPos{300, -100}, 1 });
     //debug_points.push_back(FreehandDrawingPoint{ AbsoluteDocumentPos{300, -200}, 1 });

     //FreehandDrawing debug_drawing;
     //debug_drawing.type = 'r';
     //debug_drawing.points = debug_points;
     //debug_darwings.push_back(debug_drawing);
     //debug_darwings.push_back(generate_debug_drawing());
     //render_drawings(scratchpad, debug_darwings);



     if (scratchpad->get_non_compiled_drawings().size() > 50 || scratchpad->is_compile_invalid()) {
         compile_drawings(scratchpad, scratchpad->get_all_drawings());
     }

     enable(Gpu::Multisample);

     render_compiled_drawings();
     enableAttribute(0);
     useProgram(scene_resources.line_program);
     render_drawings(scratchpad, scratchpad->get_non_compiled_drawings());
     render_drawings(scratchpad, moving_drawings, true);
     render_drawings(scratchpad, moving_drawings, false);
     render_drawings(scratchpad, pending_drawing);

    disable(Gpu::Multisample);

    bind_default();
    bindBuffer(Gpu::ArrayBuffer, scene_resources.vertex_buffer_object);
    useProgram(scene_resources.highlight_program);

    render_selected_rectangle();

    endGpuSection();

}

//void PdfViewWidget::update_framebuffer_cache(){
//    last_cache_num_drawings = scratchpad->drawings.size();
//    cached_framebuffer = grabFramebuffer();
//}

void PdfViewWidget::initializePainter(QPainter* painter) {
    painter->setPen(QColor::fromRgb(255, 0, 0));
}

void PdfViewWidget::paintScene() {
    waiting_for_visible_raster = false;
    if (scratchpad == nullptr) my_render();
    else render_scratchpad();
}

PdfViewWidget::PdfViewWidget(DocumentView* document_view, PdfRenderer* pdf_renderer, ConfigManager* config_manager, bool is_helper, QWidget* parent) :
    VulkanCanvas(parent),
    document_view(document_view),
    pdf_renderer(pdf_renderer),
    config_manager(config_manager),
    is_helper(is_helper)
{
    creation_time = QDateTime::currentDateTime();

    overview_half_width = OVERVIEW_SIZE[0];
    overview_half_height = OVERVIEW_SIZE[1];

    overview_offset_x = OVERVIEW_OFFSET[0];
    overview_offset_y = OVERVIEW_OFFSET[1];
    for (int i = 0; i < 26; i++) {
        visible_drawing_mask[i] = true;
    }

    //bookmark_pixmap = QPixmap(":/icons/B.svg");
    bookmark_icon = QIcon(":/icons/B.svg");
    portal_icon = QIcon(":/icons/P.svg");
    bookmark_icon_white = QIcon(":/icons/B_white.svg");
    portal_icon_white = QIcon(":/icons/P_white.svg");
    hourglass_icon = QIcon(":/icons/hourglass.svg");
}

void PdfViewWidget::cancel_search() {
    // Never hold the results mutex while waiting for a worker that needs it.
    pdf_renderer->cancel_search(&search_results);
    std::lock_guard lock(search_results_mutex);
    search_results.clear();
    current_search_result_index = -1;
    is_searching = false;
    is_search_cancelled = true;
    percent_done = 0.0f;
}

void PdfViewWidget::handle_escape() {
    cancel_search();
    synctex_highlights.clear();
    if (!SHOULD_HIGHLIGHT_LINKS) {
        should_highlight_links = false;
    }
    should_highlight_words = false;
    should_show_numbers = false;
    character_highlight_rect = {};
    wrong_character_rect = {};
    highlighted_tags = {};
}

void PdfViewWidget::toggle_highlight_links() {
    this->should_highlight_links = !this->should_highlight_links;
}

void PdfViewWidget::set_highlight_links(bool should_highlight, bool should_show_numbers) {
    this->should_highlight_links = should_highlight;
    this->should_show_numbers = should_show_numbers;
}

int PdfViewWidget::get_num_search_results() {
    search_results_mutex.lock();
    int num = search_results.size();
    search_results_mutex.unlock();
    return num;
}

int PdfViewWidget::get_current_search_result_index() {
    return current_search_result_index;
}

bool PdfViewWidget::valid_document() {
    if (document_view) {
        if (document_view->get_document()) {
            return true;
        }
    }
    return false;
}


std::optional<SearchResult> PdfViewWidget::get_current_search_result() {
    if (!valid_document()) return {};
    if (current_search_result_index < 0) return {};
    search_results_mutex.lock();
    if (static_cast<size_t>(current_search_result_index) >= search_results.size()) {
        search_results_mutex.unlock();
        return {};
    }
    SearchResult res = search_results[current_search_result_index];
    search_results_mutex.unlock();
    return res;
}

std::optional<SearchResult> PdfViewWidget::set_search_result_offset(int offset) {
    if (!valid_document()) return {};
    search_results_mutex.lock();
    if (search_results.size() == 0) {
        search_results_mutex.unlock();
        return {};
    }
    int target_index = mod(current_search_result_index + offset, search_results.size());
    current_search_result_index = target_index;

    SearchResult res = search_results[target_index];
    search_results_mutex.unlock();
    return res;

}


void PdfViewWidget::goto_search_result(int offset, bool overview) {
    if (!valid_document()) return;

    std::optional<SearchResult> result_ = set_search_result_offset(offset);
    if (result_) {
        SearchResult result = result_.value();

        if (result.rects.size() == 0) {
            result.fill(doc());
        }
        if (result.rects.size() == 0){
            return;
        }
        float result_center_y = (result.rects.front().y0 + result.rects.front().y1) / 2;
        float new_offset_y = result_center_y + document_view->get_document()->get_accum_page_height(result.page);
        DocumentRect result_rect(result.rects.front(), result.page);
        NormalizedWindowRect result_normalized_rect = result_rect.to_window_normalized(document_view);

        if (overview) {
            OverviewState state = { new_offset_y, 0, -1, nullptr };
            set_overview_page(state);
        }
        else {
            document_view->set_offset_y(new_offset_y);
            float normalized_center_x = (result_normalized_rect.x0 + result_normalized_rect.x1) / 2;
            if (normalized_center_x < -1 || normalized_center_x > 1) {
                document_view->move(-normalized_center_x / 2 * document_view->get_view_width(), 0);
            }
        }
    }
}


void PdfViewWidget::render_overview(OverviewState overview) {
    if (!valid_document()) return;
    if (document_view->get_view_width() <= 0 || document_view->get_view_height() <= 0) return;

    float view_width = static_cast<int>(document_view->get_view_width() * overview_half_width);
    float view_height = static_cast<int>(document_view->get_view_height() * overview_half_height);

    NormalizedWindowRect window_rect = get_overview_rect_pixel_perfect(
        document_view->get_view_width(),
        document_view->get_view_height(),
        view_width,
        view_height);
    window_rect.y0 = -window_rect.y0;
    window_rect.y1 = -window_rect.y1;

    clear(Gpu::StencilBuffer);
    enable_stencil();
    write_to_stencil();
    draw_stencil_rects({ window_rect });
    use_stencil_to_write(true);

    int page = AbsoluteDocumentPos{0, overview_page->absolute_offset_y}.to_document(doc(true)).page;

    draw_overview_background();


    render_page(page, true, ColorPalette::None, true);
    render_page(page-1, true, ColorPalette::None, true);
    render_page(page+1, true, ColorPalette::None, true);

    std::optional<SearchResult> highlighted_result = get_current_search_result();
    // highlight the overview search result
    if (highlighted_result) {
        bindBuffer(Gpu::ArrayBuffer, scene_resources.vertex_buffer_object);
        useProgram(scene_resources.highlight_program);
        uniform3fv(scene_resources.highlight_color_uniform_location, 1, config_manager->get_config<float>(L"search_highlight_color"));
        uniform1f(scene_resources.highlight_opacity_uniform_location, 0.3f);

        for (auto rect : highlighted_result->rects) {
            NormalizedWindowRect target = document_to_overview_rect(DocumentRect{ rect, highlighted_result->page });
            render_highlight_window(scene_resources.highlight_program, target, HRF_FILL | HRF_BORDER);
        }
    }
    if (overview_highlights.size() > 0) {
        bindBuffer(Gpu::ArrayBuffer, scene_resources.vertex_buffer_object);
        useProgram(scene_resources.highlight_program);
        uniform3fv(scene_resources.highlight_color_uniform_location, 1, config_manager->get_config<float>(L"search_highlight_color"));
        //uniform3fv(g_shared_resources.highlight_color_uniform_location, 1, highlight_color_temp);
        for (auto rect : overview_highlights) {
            NormalizedWindowRect target = document_to_overview_rect(rect);
            render_highlight_window(scene_resources.highlight_program, target, HRF_FILL | HRF_BORDER);
        }
    }

    disable_stencil();
    draw_overview_border();

    return;
}

void PdfViewWidget::draw_overview_background(){
    float border_vertices[4 * 2];
    get_overview_window_vertices(border_vertices);

    float bg_color[] = { 1.0f, 1.0f, 1.0f };
    get_background_color(bg_color);
    disable(Gpu::Blend);

    useProgram(scene_resources.highlight_program);
    enableAttribute(0);
    bindBuffer(Gpu::ArrayBuffer, scene_resources.vertex_buffer_object);
    bufferData(Gpu::ArrayBuffer, sizeof(border_vertices), border_vertices, Gpu::DynamicDraw);
    uniform3fv(scene_resources.highlight_color_uniform_location, 1, bg_color);
    uniform1f(scene_resources.highlight_opacity_uniform_location, 0.3f);
    drawArrays(Gpu::TriangleFan, 0, 4);
}

void PdfViewWidget::draw_overview_border(){
    float border_color[3] = {0.5f, 0.5f, 0.5f};
    useProgram(scene_resources.highlight_program);
    uniform3fv(scene_resources.highlight_color_uniform_location, 1, border_color);
    render_highlight_window(scene_resources.highlight_program, get_overview_rect(), HRF_BORDER);
}

Document* PdfViewWidget::doc(bool overview){
    if (overview){
        if (overview_page){
            if (overview_page->doc){
                return overview_page->doc;
            }
        }
    }

    return document_view->get_document();
}

PagelessDocumentRect PdfViewWidget::get_slice_document_rect(int i, int nh, int nv, float page_width, float page_height) const {
    if (i < 0) {
        return PagelessDocumentRect({ 0, 0, page_width, page_height });
    }
    int nh_ = nh;
    int nv_ = nv;
    if (rotation_index % 2 == 1) {
        std::swap(nh_, nv_);
    }
    int orig_h = i % nh;
    int orig_v = i / nh;
    int h_index = orig_h;
    int v_index = orig_v;

    if (rotation_index == 1) {
        std::swap(h_index, v_index);
        h_index = nv - h_index - 1;
    }
    else if (rotation_index == 2) {
        h_index = nh - 1 - h_index;
        v_index = nv - 1 - v_index;
    }
    else if (rotation_index == 3) {
        std::swap(h_index, v_index);
        v_index = nh - 1 - v_index;
    }

    float slice_width = page_width / nh_;
    float slice_height = page_height / nv_;

    return PagelessDocumentRect({
        h_index * slice_width,
        v_index * slice_height,
        (h_index + 1) * slice_width,
        (v_index + 1) * slice_height
    });
}

bool PdfViewWidget::get_page_render_params(int page_number, bool in_overview, PageRenderParams& out) {
    if (!valid_document()) return false;
    Document* d = doc(in_overview);
    if (!d) return false;
    if (page_number < 0 || page_number >= d->num_pages()) return false;

    float page_width = d->get_page_width(page_number);
    float page_height = d->get_page_height(page_number);
    float orig_page_width = page_width;
    float orig_page_height = page_height;
    PagelessDocumentRect page_rect({ 0, 0, page_width, page_height });
    if ((page_width <= 0) || (page_height <= 0)) return false;

    float zoom_level = in_overview ? get_overview_zoom_level() : document_view->get_zoom_level();

    if (SAME_WIDTH && document_view->same_width_mode_first_page_width) {
        float factor = document_view->same_width_mode_first_page_width.value() / page_width;
        page_width *= factor;
        page_height *= factor;
        zoom_level *= factor;
    }
    if (!std::isfinite(zoom_level) || zoom_level <= 0) return false;

    int nh = 1, nv = 1;
    bool is_sliced = num_slices_for_page_rect(page_rect, &nh, &nv);

    out.zoom_level = zoom_level;
    out.nh = nh;
    out.nv = nv;
    out.is_sliced = is_sliced;
    out.visible_slices.clear();

    NormalizedWindowRect full_window_rect;
    full_window_rect.x0 = -1.0f;
    full_window_rect.x1 = 1.0f;
    full_window_rect.y0 = -1.5f;
    full_window_rect.y1 = 1.5f;

    for (int i = 0; i < nh * nv; i++) {
        int index = is_sliced ? i : -1;

        // Use unscaled document dimensions for document-space slice coordinates because
        // DocumentView::document_to_virtual_pos already applies the SAME_WIDTH factor.
        float slice_page_width = in_overview ? page_width : orig_page_width;
        float slice_page_height = in_overview ? page_height : orig_page_height;
        PagelessDocumentRect slice_document_rect = is_sliced ?
            get_slice_document_rect(i, nh, nv, slice_page_width, slice_page_height) :
            PagelessDocumentRect({ 0, 0, slice_page_width, slice_page_height });

        NormalizedWindowRect slice_window_rect = in_overview ? 
            document_to_overview_rect(DocumentRect(slice_document_rect, page_number)) :
            DocumentRect(slice_document_rect, page_number).to_window_normalized(document_view);

        // don't render invisible slices
        if (is_sliced && (!rects_intersect(slice_window_rect, full_window_rect))) {
            continue;
        }

        out.visible_slices.push_back({index, i, slice_window_rect});
    }

    return true;
}

void PdfViewWidget::render_page(int page_number, bool in_overview, ColorPalette forced_color_palette, bool stencils_allowed) {

    PageRenderParams params;
    if (!get_page_render_params(page_number, in_overview, params)) return;
    if (params.visible_slices.empty()) return;

    int nh = params.nh;
    int nv = params.nv;
    float zoom_level = params.zoom_level;
    bool is_sliced = params.is_sliced;

    Document* target_doc = doc(in_overview);
    const std::wstring& doc_path = target_doc->get_path();
    const bool should_render_annots = target_doc->should_render_pdf_annotations();
    const float page_width = target_doc->get_page_width(page_number);
    const float page_height = target_doc->get_page_height(page_number);
    const float dpr_f = static_cast<float>(devicePixelRatioF());
    float device_pixel_ratio = dpr_f;
    if (DISPLAY_RESOLUTION_SCALE > 0) {
        device_pixel_ratio *= DISPLAY_RESOLUTION_SCALE;
    }

    const PagelessDocumentRect full_page_rect({ 0, 0, page_width, page_height });
    const WindowRect full_page_irect = fz_round_rect(fz_transform_rect(full_page_rect,
        fz_scale(zoom_level, zoom_level)));

    const bool use_page_stencil = stencils_allowed && !in_overview && (BACKGROUND_PIXEL_FIX || document_view->is_two_page_mode());
    if (use_page_stencil) {
        PagelessDocumentRect page_content = full_page_rect;
        if (document_view->get_page_space_x() < 0) {
            if (page_number % 2 == 1) {
                page_content.x0 -= document_view->get_page_space_x();
            }
            else {
                page_content.x1 += document_view->get_page_space_x();
            }
        }
        if (BACKGROUND_PIXEL_FIX) {
            page_content.x1 -= 1.0f / zoom_level;
            page_content.y1 -= 1.0f / zoom_level;
        }

        clear(Gpu::StencilBuffer);
        enable_stencil();
        write_to_stencil();
        draw_stencil_rects(page_number, {page_content});
        use_stencil_to_write(true);
    }

    float page_vertices[4 * 2];

    for (const auto& slice : params.visible_slices) {
        int i = slice.i;
        int index = slice.index;

        int v_index = i / nh;
        int h_index = i % nh;

        int rendered_width = -1;
        int rendered_height = -1;
        bool exact_match = false;

        RenderHandle texture = pdf_renderer->find_rendered_page(doc_path,
            page_number,
            should_render_annots,
            index,
            nh,
            nv,
            zoom_level,
            dpr_f,
            &rendered_width,
            &rendered_height,
            &exact_match);

        waiting_for_visible_raster |= !exact_match;

        // when rotating, we swap nv and nh 
        int nh_ = nh;
        int nv_ = nv;

        if (rotation_index % 2 == 1) {
            std::swap(rendered_width, rendered_height);
            std::swap(nh_, nv_);
        }

        PagelessDocumentRect page_rect;

        if (is_sliced) {
            int orig_h = i % nh;
            int orig_v = i / nh;
            h_index = orig_h;
            v_index = orig_v;

            if (rotation_index == 1) {
                std::swap(h_index, v_index);
                h_index = nv - h_index - 1;
            }
            else if (rotation_index == 2) {
                h_index = nh - 1 - h_index;
                v_index = nv - 1 - v_index;
            }
            else if (rotation_index == 3) {
                std::swap(h_index, v_index);
                v_index = nh - 1 - v_index;
            }

            WindowRect page_irect;
            page_irect.x0 = ((full_page_irect.x1 - full_page_irect.x0) / nh_) * h_index;
            page_irect.x1 = ((full_page_irect.x1 - full_page_irect.x0) / nh_) * (h_index + 1);
            if (h_index == (nh_ - 1)) {
                page_irect.x1 = full_page_irect.x1;
            }

            page_irect.y0 = ((full_page_irect.y1 - full_page_irect.y0) / nv_) * v_index;
            page_irect.y1 = ((full_page_irect.y1 - full_page_irect.y0) / nv_) * (v_index + 1);
            if (v_index == (nv_ - 1)) {
                page_irect.y1 = full_page_irect.y1;
            }

            float w = full_page_rect.x1 - full_page_rect.x0;
            float h = full_page_rect.y1 - full_page_rect.y0;
            float full_iw = static_cast<float>(full_page_irect.x1 - full_page_irect.x0);
            float full_ih = static_cast<float>(full_page_irect.y1 - full_page_irect.y0);

            if (full_iw > 0.0f && full_ih > 0.0f) {
                page_rect.x0 = static_cast<float>(page_irect.x0) / full_iw * w;
                page_rect.x1 = static_cast<float>(page_irect.x1) / full_iw * w;
                page_rect.y0 = static_cast<float>(page_irect.y0) / full_ih * h;
                page_rect.y1 = static_cast<float>(page_irect.y1) / full_ih * h;
            }
            else {
                page_rect = full_page_rect;
            }
        }
        else {
            page_rect = full_page_rect;
        }

        NormalizedWindowRect window_rect = in_overview ? 
            document_to_overview_rect(DocumentRect(page_rect, page_number)) :
            document_view->document_to_window_rect_pixel_perfect(DocumentRect(page_rect, page_number),
            static_cast<int>(rendered_width / device_pixel_ratio),
            static_cast<int>(rendered_height / device_pixel_ratio), is_sliced);

        rect_to_quad(window_rect, page_vertices);

        if (texture != 0) {
            bind_program(forced_color_palette);
            bindTexture(Gpu::Texture2D, texture);
        }
        else {
            if (!SHOULD_DRAW_UNRENDERED_PAGES) {
                continue;
            }
            float white[3] = {1, 1, 1};
            std::array<float, 3> bgcolor = cc3(white);
            useProgram(scene_resources.highlight_program);
            uniform3fv(scene_resources.highlight_color_uniform_location, 1, &bgcolor[0]);
        }

        enableAttribute(0);
        enableAttribute(1);

        bindBuffer(Gpu::ArrayBuffer, scene_resources.uv_buffer_object);
        bufferData(Gpu::ArrayBuffer, sizeof(g_quad_uvs), rotation_uvs[rotation_index], Gpu::DynamicDraw);

        bindBuffer(Gpu::ArrayBuffer, scene_resources.vertex_buffer_object);
        bufferData(Gpu::ArrayBuffer, sizeof(page_vertices), page_vertices, Gpu::DynamicDraw);
        drawArrays(Gpu::TriangleStrip, 0, 4);
    }

    if (use_page_stencil) {
        disable_stencil();
    }

    if ((get_current_color_mode() != Normal) && (PRESERVE_IMAGE_COLORS) && (forced_color_palette == ColorPalette::None) && (stencils_allowed)) {
        // render images in forced palette mode once per page
        fz_stext_page * stext_page = target_doc->get_stext_with_page_number(page_number);
        std::vector<PagelessDocumentRect> image_rects;
        if (stext_page) {
            for (fz_stext_block* blk = stext_page->first_block; blk != nullptr; blk = blk->next) {
                if (blk->type == FZ_STEXT_BLOCK_IMAGE) {
                        float im_x = blk->u.i.transform.e;
                        float im_y = blk->u.i.transform.f;
                        float im_w = blk->u.i.transform.a;
                        float im_h = blk->u.i.transform.d;
                        PagelessDocumentRect image_rect;
                        image_rect.x0 = im_x;
                        image_rect.x1 = im_x + im_w;
                        image_rect.y0 = im_y;
                        image_rect.y1 = im_y + im_h;
                        image_rects.push_back(image_rect);
                }
            }
        }

        if (!image_rects.empty()) {
            ColorPalette target_palette = ColorPalette::Normal;
            if (color_mode == ColorPalette::Custom && INVERTED_PRESERVED_IMAGE_COLORS) {
                target_palette = ColorPalette::Dark;
            }

            if (in_overview) {
                colorMask(false, false, false, false);
                stencilFunc(Gpu::Equal, 1, 0xFF);
                stencilOp(Gpu::Keep, Gpu::Keep, Gpu::Increment);
                draw_stencil_rects(page_number, image_rects, true);
                colorMask(true, true, true, true);

                stencilFunc(Gpu::Equal, 2, 0xFF);
                stencilOp(Gpu::Keep, Gpu::Keep, Gpu::Keep);

                render_page(page_number, in_overview, target_palette, false);

                colorMask(false, false, false, false);
                stencilFunc(Gpu::Equal, 2, 0xFF);
                stencilOp(Gpu::Keep, Gpu::Keep, Gpu::Decrement);
                draw_stencil_rects(page_number, image_rects, true);
                colorMask(true, true, true, true);

                stencilFunc(Gpu::Equal, 1, 0xFF);
                stencilOp(Gpu::Keep, Gpu::Keep, Gpu::Keep);
            }
            else {
                clear(Gpu::StencilBuffer);
                enable_stencil();
                write_to_stencil();
                draw_stencil_rects(page_number, image_rects, false);
                use_stencil_to_write(true);

                render_page(page_number, in_overview, target_palette, false);
                disable_stencil();
            }
        }
    }

    if (!document_view->is_presentation_mode() && (!in_overview) && (!document_view->is_two_page_mode())) {
        // render page separator once per page
        if (PAGE_SEPARATOR_WIDTH > 0) {
            useProgram(scene_resources.separator_program);

            PagelessDocumentRect separator_rect({
                0,
                page_height - PAGE_SEPARATOR_WIDTH / 2,
                page_width,
                page_height + PAGE_SEPARATOR_WIDTH / 2
                });

            NormalizedWindowRect separator_window_rect = DocumentRect(separator_rect, page_number).to_window_normalized(document_view);
            rect_to_quad(separator_window_rect, page_vertices);

            uniform3fv(scene_resources.separator_background_color_uniform_location, 1, PAGE_SEPARATOR_COLOR);

            bindBuffer(Gpu::ArrayBuffer, scene_resources.vertex_buffer_object);
            bufferData(Gpu::ArrayBuffer, sizeof(page_vertices), page_vertices, Gpu::DynamicDraw);
            drawArrays(Gpu::TriangleStrip, 0, 4);
        }
    }

}

void PdfViewWidget::update_navigation_state() {
    if (!valid_document() || is_helper) return;

    int current_page = document_view->get_center_page_number();
    float current_zoom = document_view->get_zoom_level();
    if (current_page < 0) return;

    // 1. Zoom change check: cancel speculative requests if zoom level changed
    if (last_zoom_level > 0.0f && std::abs(current_zoom - last_zoom_level) > 1e-4f) {
        if (pdf_renderer) {
            pdf_renderer->cancel_speculative_requests();
        }
        last_lookahead_page = -1;
    }
    last_zoom_level = current_zoom;

    // 2. Navigation delta & direction check
    if (last_center_page >= 0) {
        int delta = current_page - last_center_page;
        if (std::abs(delta) > 1) {
            // Non-sequential jump: cancel speculative queue
            if (pdf_renderer) {
                pdf_renderer->cancel_speculative_requests();
            }
            last_lookahead_page = -1;
        } else if (delta == 1) {
            if (reading_direction != 1) {
                // Direction reversed to forward
                if (pdf_renderer) {
                    pdf_renderer->cancel_speculative_requests();
                }
                reading_direction = 1;
                last_lookahead_page = -1;
            }
        } else if (delta == -1) {
            if (reading_direction != -1) {
                // Direction reversed to backward
                if (pdf_renderer) {
                    pdf_renderer->cancel_speculative_requests();
                }
                reading_direction = -1;
                last_lookahead_page = -1;
            }
        }
    }
    last_center_page = current_page;
}

void PdfViewWidget::maybe_trigger_lookahead(bool visible_already_rendered) {
    if (!valid_document() || is_helper) return;
    if (document_view->is_presentation_mode()) return;
    if (!DIRECTIONAL_LOOKAHEAD) return;
    if (!pdf_renderer) return;

    // Condition 1: Visible pages must be completely rendered
    if (!visible_already_rendered && !are_visible_pages_rendered()) return;

    // Condition 2: No pending normal requests
    if (pdf_renderer->has_pending_normal_requests()) return;

    // Condition 3: At least one worker must be idle
    if (!pdf_renderer->has_idle_worker()) return;

    std::vector<int> visible_pages;
    document_view->get_visible_pages(document_view->get_view_height(), visible_pages);
    if (visible_pages.empty()) return;

    Document* d = doc(false);
    if (!d) return;
    int num_pages = d->num_pages();

    int target_page = -1;
    if (reading_direction >= 0) {
        target_page = visible_pages.back() + 1;
    } else {
        target_page = visible_pages.front() - 1;
    }

    if (target_page < 0 || target_page >= num_pages) return;
    if (target_page == last_lookahead_page) return;

    float page_width = d->get_page_width(target_page);
    float page_height = d->get_page_height(target_page);
    if (page_width <= 0 || page_height <= 0) return;

    PagelessDocumentRect page_rect({ 0, 0, page_width, page_height });
    float zoom_level = document_view->get_zoom_level();
    if (SAME_WIDTH && document_view->same_width_mode_first_page_width) {
        float factor = document_view->same_width_mode_first_page_width.value() / page_width;
        zoom_level *= factor;
    }

    int nh = 1, nv = 1;
    bool is_sliced = num_slices_for_page_rect(page_rect, &nh, &nv);
    float display_scale = devicePixelRatioF();
    bool should_render_annotations = d->should_render_pdf_annotations();
    std::wstring path = d->get_path();

    last_lookahead_page = target_page;

    if (reading_direction >= 0) {
        // Push bottom slices first so top slices pop first from LIFO stack
        for (int i = nh * nv - 1; i >= 0; --i) {
            int slice_index = is_sliced ? i : -1;
            if (!pdf_renderer->is_page_rendered(path, target_page, should_render_annotations, slice_index, nh, nv, zoom_level, display_scale)) {
                pdf_renderer->add_speculative_request(path, target_page, should_render_annotations, zoom_level, display_scale, slice_index, nh, nv);
            }
        }
    } else {
        // Push top slices first so bottom slices pop first from LIFO stack
        for (int i = 0; i < nh * nv; ++i) {
            int slice_index = is_sliced ? i : -1;
            if (!pdf_renderer->is_page_rendered(path, target_page, should_render_annotations, slice_index, nh, nv, zoom_level, display_scale)) {
                pdf_renderer->add_speculative_request(path, target_page, should_render_annotations, zoom_level, display_scale, slice_index, nh, nv);
            }
        }
    }
}

bool PdfViewWidget::are_visible_pages_rendered() {
    if (!valid_document()) return true;

    if (!is_helper) {
        update_navigation_state();
    }

    float display_scale = devicePixelRatioF();
    bool all_rendered = true;

    auto check_page = [&](int page_number, bool in_overview) {
        PageRenderParams params;
        if (!get_page_render_params(page_number, in_overview, params)) return true;

        Document* d = doc(in_overview);
        std::wstring path = d->get_path();
        bool should_render_annotations = d->should_render_pdf_annotations();

        bool page_all_rendered = true;
        for (const auto& slice : params.visible_slices) {
            if (!pdf_renderer->is_page_rendered(path, page_number, should_render_annotations, slice.index, params.nh, params.nv, params.zoom_level, display_scale)) {
                page_all_rendered = false;
                pdf_renderer->add_request(path, page_number, should_render_annotations, params.zoom_level, display_scale, slice.index, params.nh, params.nv);
            }
        }
        return page_all_rendered;
    };

    std::vector<int> pages_to_check;
    if (document_view->is_presentation_mode()) {
        auto maybe_pres_page = document_view->get_presentation_page_number();
        if (maybe_pres_page.has_value()) {
            int pres_page = maybe_pres_page.value();
            pages_to_check.push_back(pres_page);
            if (document_view->is_two_page_mode()) {
                int other_page = pres_page + ((pres_page + static_cast<int>(RECTO_VERSO_ADJUSTMENT)) % 2 ? -1 : 1);
                if (other_page >= 0 && other_page < doc()->num_pages()) {
                    pages_to_check.push_back(other_page);
                }
            }
        }
    }
    else {
        document_view->get_visible_pages(document_view->get_view_height(), pages_to_check);
    }

    for (int p : pages_to_check) {
        if (!check_page(p, false)) {
            all_rendered = false;
        }
    }

    if (overview_page.has_value()) {
        Document* ov_doc = doc(true);
        if (ov_doc) {
            int ov_page = AbsoluteDocumentPos{0, overview_page->absolute_offset_y}.to_document(ov_doc).page;
            for (int p = ov_page - 1; p <= ov_page + 1; p++) {
                if (p >= 0 && p < ov_doc->num_pages()) {
                    if (!check_page(p, true)) {
                        all_rendered = false;
                    }
                }
            }
        }
    }

    if (all_rendered && !is_helper) {
        maybe_trigger_lookahead(true);
    }

    return all_rendered;
}

void PdfViewWidget::my_render() {

    if (thumbnail_grid_active && valid_document() && !is_helper) {
        render_thumbnail_grid();
        return;
    }

    beginGpuSection();
    disable(Gpu::CullFace);
    disable(Gpu::Blend);
    bindVertexLayout(vertex_array_object);
    bind_default();

    if (!valid_document()) {

        clearColor(0.0f, 0.0f, 0.0f, 1.0f);
        clear(Gpu::ColorBuffer | Gpu::StencilBuffer);

        if (is_helper) {
            //endGpuSection();
            draw_empty_helper_message("No portals yet");
        }
        else {
            std::wstring last_opened_file_path = L"";

            if (document_view) {
                last_opened_file_path = document_view->last_opened_file_path;
            }

            if (last_opened_file_path.size() == 0) {
                std::vector<std::wstring> prev_files = get_last_opened_file_name();
                if (prev_files.size() > 0) {
                    last_opened_file_path = prev_files[0];
                }

            }


            if (document_view && document_view->was_set_to_null) {
                draw_empty_helper_message("No document.");
            }
            else {
                if (last_opened_file_path.size() > 0) {
                    draw_empty_helper_message("Document " + QString::fromStdWString(last_opened_file_path) + " does not exist");
                }
                else {
                    draw_empty_helper_message("No document");
                }

            }
        }
        return;
    }

    std::vector<int> visible_pages;
    document_view->get_visible_pages(document_view->get_view_height(), visible_pages);

    clear_background_color();

    std::vector<PdfLink> all_visible_links;

    if (document_view->is_presentation_mode()) {
        auto maybe_pres_page = document_view->get_presentation_page_number();
        if (maybe_pres_page.has_value()) {
            int presentation_page_number = maybe_pres_page.value();
            if (PRERENDER_NEXT_PAGE) {
                // request the next page so it is scheduled for rendering in the background thread

                for (int i = 0; i < NUM_PRERENDERED_NEXT_SLIDES; i++) {

                    if ((presentation_page_number + i + 1) < doc()->num_pages()) {
                        pdf_renderer->find_rendered_page(document_view->get_document()->get_path(),
                            presentation_page_number + i + 1,
                            document_view->get_document()->should_render_pdf_annotations(),
                            -1,
                            1,
                            1,
                            document_view->get_zoom_level(),
                            devicePixelRatioF(),
                            nullptr,
                            nullptr);
                    }
                }
                for (int i = 0; i < NUM_PRERENDERED_PREV_SLIDES; i++) {

                    if ((presentation_page_number - i - 1) >= 0) {
                        pdf_renderer->find_rendered_page(document_view->get_document()->get_path(),
                            presentation_page_number - i - 1,
                            document_view->get_document()->should_render_pdf_annotations(),
                            -1,
                            1,
                            1,
                            document_view->get_zoom_level(),
                            devicePixelRatioF(),
                            nullptr,
                            nullptr);
                    }
                }
            }
            render_page(presentation_page_number);
            if (document_view->is_two_page_mode()) {
                int other_page = presentation_page_number + ((presentation_page_number + static_cast<int>(RECTO_VERSO_ADJUSTMENT)) % 2 ? -1 : 1);
                if (other_page >= 0 && other_page < doc()->num_pages())
                    render_page(other_page);
            }
        }
    }
    else {
        std::array<float, 3> link_highlight_color = cc3(DEFAULT_LINK_HIGHLIGHT_COLOR);

        for (int page : visible_pages) {
            render_page(page);

            if (should_highlight_links) {
                useProgram(scene_resources.highlight_program);
                uniform3fv(scene_resources.highlight_color_uniform_location,
                    1,
                    &link_highlight_color[0]);
                uniform1f(scene_resources.highlight_opacity_uniform_location, 0.3f);
                //fz_link* links = document_view->get_document()->get_page_links(page);
                const std::vector<PdfLink>& links = document_view->get_document()->get_page_merged_pdf_links(page);
                for (auto link : links) {
                    for (auto link_rect : link.rects) {
                        render_highlight_document(scene_resources.highlight_program, { link_rect, page });
                        //all_visible_links.push_back(link);
                    }
                }
                //while (links != nullptr) {
                //	render_highlight_document(scene_resources.highlight_program, page, links->rect);
                //	all_visible_links.push_back(std::make_pair(page, links));
                //	links = links->next;
                //}
            }
        }
        // prerender pages
        if (!DIRECTIONAL_LOOKAHEAD) {
            if (visible_pages.size() > 0 && PRERENDERED_PAGE_COUNT > 0) {
                int num_pages = document_view->get_document()->num_pages();
                int max_page = visible_pages[visible_pages.size() - 1];
                for (int i = 0; i < (PRERENDERED_PAGE_COUNT + 1); i++) {
                    if (max_page + i < num_pages) {
                        float page_width = document_view->get_document()->get_page_width(max_page + i);
                        float page_height = document_view->get_document()->get_page_height(max_page + i);
                        PagelessDocumentRect page_rect({ 0, 0, page_width, page_height });
                        int nh, nv;
                        num_slices_for_page_rect(page_rect, &nh, &nv);

                        for (int k = 0; k < nh * nv; k++) {
                            pdf_renderer->find_rendered_page(
                                document_view->get_document()->get_path(),
                                max_page + i,
                                document_view->get_document()->should_render_pdf_annotations(),
                                k,
                                nh,
                                nv,
                                document_view->get_zoom_level(),
                                devicePixelRatioF(),
                                nullptr,
                                nullptr);
                        }
                    }
                }
            }
        }
        else if (!is_helper) {
            update_navigation_state();
            maybe_trigger_lookahead();
        }
    }

    if (fastread_mode) {

        auto rects = document_view->get_document()->get_highlighted_character_masks(document_view->get_center_page_number());

        if (rects.size() > 0) {
            enable_stencil();
            write_to_stencil();
            draw_stencil_rects(document_view->get_center_page_number(), rects);
            use_stencil_to_write(false);
            render_transparent_background();
            disable_stencil();

        }
    }

#ifndef NDEBUG
    if (last_selected_block) {
        useProgram(scene_resources.highlight_program);
        uniform3fv(scene_resources.highlight_color_uniform_location,
            1,
            config_manager->get_config<float>(L"link_highlight_color"));
        uniform1f(scene_resources.highlight_opacity_uniform_location, 0.3f);

        int page = last_selected_block_page.value();
        PagelessDocumentRect rect = last_selected_block.value();
        render_highlight_document(scene_resources.highlight_program, DocumentRect { rect, page });
    }
#endif


    bindBuffer(Gpu::ArrayBuffer, scene_resources.vertex_buffer_object);

    search_results_mutex.lock();
    if (search_results.size() > 0) {

        int index = current_search_result_index;
        if (index < 0 || static_cast<size_t>(index) >= search_results.size()) index = 0;

        SearchResult& current_search_result = search_results[index];
        current_search_result.fill(doc());

        useProgram(scene_resources.highlight_program);
        //uniform3fv(g_shared_resources.highlight_color_uniform_location, 1, highlight_color_temp);

        std::array<float, 3> unselected_search_highlight_color = cc3(UNSELECTED_SEARCH_HIGHLIGHT_COLOR);

        if (SHOULD_HIGHLIGHT_UNSELECTED_SEARCH) {

            std::vector<int> visible_search_indices = get_visible_search_results(visible_pages);
            uniform3fv(scene_resources.highlight_color_uniform_location, 1, &unselected_search_highlight_color[0]);
            uniform1f(scene_resources.highlight_opacity_uniform_location, 0.3f);
            for (int visible_search_index : visible_search_indices) {
                if (visible_search_index != current_search_result_index) {
                    SearchResult& res = search_results[visible_search_index];
                    res.fill(doc());
                    for (auto rect : res.rects) {
                        render_highlight_document(scene_resources.highlight_program, DocumentRect { rect, res.page });
                    }
                }
            }
        }

        std::array<float, 3> search_highlight_color = cc3(DEFAULT_SEARCH_HIGHLIGHT_COLOR);
        uniform3fv(scene_resources.highlight_color_uniform_location, 1, &search_highlight_color[0]);
        uniform1f(scene_resources.highlight_opacity_uniform_location, 0.3f);
        for (auto rect : current_search_result.rects) {
            render_highlight_document(scene_resources.highlight_program, DocumentRect { rect, current_search_result.page });
        }
    }
    search_results_mutex.unlock();

    useProgram(scene_resources.highlight_program);

    if (should_show_synxtex_highlights()) {

        std::array<float, 3> synctex_highlight_color = cc3(DEFAULT_SYNCTEX_HIGHLIGHT_COLOR);
        uniform3fv(scene_resources.highlight_color_uniform_location, 1, &synctex_highlight_color[0]);
        uniform1f(scene_resources.highlight_opacity_uniform_location, 0.3f);
        for (auto synctex_hl_rect : synctex_highlights) {
            render_highlight_document(scene_resources.highlight_program, synctex_hl_rect, HRF_FILL);
        }
    }



    if (document_view->should_show_text_selection_marker) {
        std::optional<AbsoluteRect> control_character_rect = document_view->get_control_rect();
        if (control_character_rect) {
            float rectangle_color[] = { 0.0f, 1.0f, 1.0f };
            uniform3fv(scene_resources.highlight_color_uniform_location, 1, rectangle_color);
            uniform1f(scene_resources.highlight_opacity_uniform_location, 0.3f);
            render_highlight_absolute(scene_resources.highlight_program, control_character_rect.value(), HRF_FILL | HRF_BORDER);
        }
    }

    if (character_highlight_rect) {
        float rectangle_color[] = { 0.0f, 1.0f, 1.0f };
        uniform3fv(scene_resources.highlight_color_uniform_location, 1, rectangle_color);
        uniform1f(scene_resources.highlight_opacity_uniform_location, 0.3f);
        render_highlight_absolute(scene_resources.highlight_program, character_highlight_rect.value(), HRF_FILL | HRF_BORDER);

        if (wrong_character_rect) {
            float wrong_color[] = { 1.0f, 0.0f, 0.0f };
            uniform3fv(scene_resources.highlight_color_uniform_location, 1, wrong_color);
            uniform1f(scene_resources.highlight_opacity_uniform_location, 0.3f);
            render_highlight_absolute(scene_resources.highlight_program, wrong_character_rect.value(), HRF_FILL | HRF_BORDER);
        }
    }
    
    render_selected_rectangle();

    if (document_view->is_ruler_mode()) {
        //render_line_window(scene_resources.vertical_line_program ,vertical_line_location);

        float vertical_line_end = document_view->get_ruler_window_y();
        /* std::optional<NormalizedWindowRect> ruler_rect = document_view->get_ruler_window_rect(); */
        // NormalizedWindowRect DocumentView::document_to_window_rect_pixel_perfect(DocumentRect doc_rect, int pixel_width, int pixel_height, bool banded) {
        std::optional<NormalizedWindowRect> ruler_rect = {};

        if (document_view->get_ruler_rect()){
            DocumentRect ruler_document_rect = document_view->get_ruler_rect()->to_document(doc());
            int ruler_pixel_width = static_cast<int>(ruler_document_rect.rect.width() * document_view->get_zoom_level());
            int ruler_pixel_height = static_cast<int>(ruler_document_rect.rect.height() * document_view->get_zoom_level());
            ruler_rect = document_view->document_to_window_rect_pixel_perfect(ruler_document_rect, ruler_pixel_width, ruler_pixel_height, false);
        }

        if ((!ruler_rect.has_value()) || (RULER_DISPLAY_MODE == L"slit")) {
            render_line_window(scene_resources.vertical_line_program, vertical_line_end, ruler_rect);
        }
        else {
            int flags = 0;

            if (RULER_DISPLAY_MODE == L"underline") {
                flags |= HRF_UNDERLINE;
            }

            else if (RULER_DISPLAY_MODE == L"box") {
                flags |= HRF_BORDER;
            }


            useProgram(scene_resources.highlight_program);
            uniform3fv(scene_resources.highlight_color_uniform_location, 1, RULER_COLOR);
            uniform1f(scene_resources.highlight_opacity_uniform_location, 1.0f);
            render_highlight_window(scene_resources.highlight_program, ruler_rect.value(), flags, RULER_UNDERLINE_PIXEL_WIDTH);
        }
        if (underline && ruler_rect.has_value() && document_view->get_view_height() > 0) {
            useProgram(scene_resources.highlight_program);
            uniform3fv(scene_resources.highlight_color_uniform_location, 1, RULER_MARKER_COLOR);
            uniform1f(scene_resources.highlight_opacity_uniform_location, 1.0f);

            AbsoluteRect underline_rect;
            underline_rect.x0 = underline->x - 3.0f;
            underline_rect.x1 = underline->x + 3.0f;

            underline_rect.y0 = underline->y - 1.0f;
            underline_rect.y1 = underline->y + 1.0f;
            NormalizedWindowRect underline_window_rect = underline_rect.to_window_normalized(document_view);
            float mid_y = ruler_rect->y1;
            /* float underline_height = underline_window_rect.width() / 2.0f; */
            /* float underline_height = ruler_rect->height(); */
            float underline_height = 4 * static_cast<float>(RULER_UNDERLINE_PIXEL_WIDTH) / static_cast<float>(document_view->get_view_height());
            underline_window_rect.y0 = mid_y - underline_height / 2;
            underline_window_rect.y1 = mid_y + underline_height / 2;


            render_highlight_window(scene_resources.highlight_program, underline_window_rect, HRF_FILL);
        }
    }
    if (!marked_data_rects.empty()) {
        useProgram(scene_resources.highlight_program);
        uniform1f(scene_resources.highlight_opacity_uniform_location, 0.3f);
        int last_type = -1;
        for (const auto& marked_data : marked_data_rects) {
            if (marked_data.type < 0 || marked_data.type >= 26) continue;
            if (marked_data.type != last_type) {
                uniform3fv(scene_resources.highlight_color_uniform_location, 1, &HIGHLIGHT_COLORS[marked_data.type * 3]);
                last_type = marked_data.type;
            }
            render_highlight_document(scene_resources.highlight_program, marked_data.rect);
        }
    }



    {
        useProgram(scene_resources.line_program);
        enableAttribute(0);
        enable(Gpu::Multisample);
        for (int page : visible_pages) {
            render_drawings(document_view, document_view->get_document()->get_page_drawings(page));
        }
        if (!moving_drawings.empty()) {
            render_drawings(document_view, moving_drawings, true);
            render_drawings(document_view, moving_drawings, false);
        }
        if (current_drawing.points.size() > 1) {
            std::vector<FreehandDrawing> pending_drawing;
            pending_drawing.push_back(current_drawing);
            render_drawings(document_view, pending_drawing);
        }
        disable(Gpu::Multisample);
        bind_default();
    }

    endGpuSection();

    const NormalizedWindowRect viewport_nrect({ -1.0f, -1.0f, 1.0f, 1.0f });
    const bool has_valid_viewport = document_view->get_view_width() > 0 && document_view->get_view_height() > 0;

    if (has_valid_viewport && document_view->get_document()->can_use_highlights()) {
        Document* current_doc = document_view->get_document();
        const std::vector<BookMark>& bookmarks = current_doc->get_bookmarks();
        const std::vector<Portal>& portals = current_doc->get_portals();

        bool has_visible_abs_y_range = false;
        float visible_abs_y_min = 0.0f;
        float visible_abs_y_max = 0.0f;
        if (document_view->is_presentation_mode()) {
            auto maybe_pres_page = document_view->get_presentation_page_number();
            if (maybe_pres_page.has_value()) {
                int p0 = maybe_pres_page.value();
                int p1 = p0;
                if (document_view->is_two_page_mode()) {
                    int other = p0 + ((p0 + static_cast<int>(RECTO_VERSO_ADJUSTMENT)) % 2 ? -1 : 1);
                    if (other >= 0 && other < current_doc->num_pages()) {
                        p0 = std::min(p0, other);
                        p1 = std::max(p1, other);
                    }
                }
                if (p0 >= 0 && p1 < current_doc->num_pages()) {
                    visible_abs_y_min = current_doc->get_accum_page_height(p0);
                    visible_abs_y_max = current_doc->get_accum_page_height(p1) + current_doc->get_page_height(p1);
                    has_visible_abs_y_range = true;
                }
            }
        }
        else if (!visible_pages.empty()) {
            int first_page = visible_pages.front();
            int last_page = visible_pages.back();
            if (first_page >= 0 && last_page < current_doc->num_pages()) {
                visible_abs_y_min = current_doc->get_accum_page_height(first_page);
                visible_abs_y_max = current_doc->get_accum_page_height(last_page) + current_doc->get_page_height(last_page);
                has_visible_abs_y_range = true;
            }
        }
        constexpr float kCoarseCullMargin = 200.0f;

        for (size_t i = 0; i < pending_download_portals.size(); i++) {
            render_portal_rect(pending_download_portals[i], true);
        }
        for (size_t i = 0; i < portals.size(); i++) {
            if (portals[i].is_visible()) {
                if (has_visible_abs_y_range &&
                    !range_intersects(portals[i].src_offset_y - kCoarseCullMargin, portals[i].src_offset_y + kCoarseCullMargin,
                        visible_abs_y_min, visible_abs_y_max)) {
                    continue;
                }
                render_portal_rect(portals[i].get_rectangle(), false);
            }
        }

        if (pending_portal_rect) {
            render_portal_rect(pending_portal_rect.value(), true);
        }

        bool freetext_font_initialized = false;
        QFont freetext_font;
        float last_freetext_font_size = -1.0f;

        for (size_t i = 0; i < bookmarks.size(); i++) {
            if (bookmarks[i].begin_y > -1) {
                if (has_visible_abs_y_range) {
                    float bm_min_y = bookmarks[i].end_y > -1
                        ? std::min(bookmarks[i].begin_y, bookmarks[i].end_y)
                        : bookmarks[i].begin_y;
                    float bm_max_y = bookmarks[i].end_y > -1
                        ? std::max(bookmarks[i].begin_y, bookmarks[i].end_y)
                        : bookmarks[i].begin_y;
                    if (!range_intersects(bm_min_y - kCoarseCullMargin, bm_max_y + kCoarseCullMargin,
                            visible_abs_y_min, visible_abs_y_max)) {
                        continue;
                    }
                }

                NormalizedWindowRect bookmark_nrect = bookmarks[i].get_rectangle().to_window_normalized(document_view);
                if (!rects_intersect(bookmark_nrect, viewport_nrect)) {
                    continue;
                }

                fz_irect window_rect = document_view->normalized_to_window_rect(bookmark_nrect);
                QRect window_qrect = QRect(window_rect.x0, window_rect.y0, fz_irect_width(window_rect), fz_irect_height(window_rect));

                if (bookmarks[i].end_x == -1) {
                    bool is_highlighted = static_cast<int>(i) == selected_bookmark_index;
                    render_ui_icon_for_current_color_mode(bookmark_icon, bookmark_icon_white, window_qrect, is_highlighted);
                }
                else {
                    QPainter* painter = overlayPainter();
                    if (!freetext_font_initialized) {
                        freetext_font = painter->font();
                        freetext_font_initialized = true;
                    }
                    float font_size = bookmarks[i].font_size == -1 ? FREETEXT_BOOKMARK_FONT_SIZE : bookmarks[i].font_size;
                    if (font_size != last_freetext_font_size) {
                        freetext_font.setPointSizeF(font_size * document_view->get_zoom_level() * 0.75);
                        painter->setFont(freetext_font);
                        last_freetext_font_size = font_size;
                    }

                    const bool is_box = !bookmarks[i].description.empty() && bookmarks[i].description[0] == '#';
                    if (RENDER_FREETEXT_BORDERS || !is_box) {
                        std::array<float, 3> bookmark_color = cc3(bookmarks[i].color);
                        painter->setPen(convert_float3_to_qcolor(&bookmark_color[0]));
                        if (RENDER_FREETEXT_BORDERS) {
                            painter->drawRect(window_rect.x0, window_rect.y0, fz_irect_width(window_rect), fz_irect_height(window_rect));
                        }
                    }

                    if (is_box) {
                        std::optional<char> bm_type = bookmarks[i].get_type();
                        if (!bm_type.has_value()) {
                            if (!RENDER_FREETEXT_BORDERS) {
                                std::array<float, 3> bookmark_color = cc3(bookmarks[i].color);
                                painter->setPen(convert_float3_to_qcolor(&bookmark_color[0]));
                            }
                            painter->drawRect(window_rect.x0, window_rect.y0, fz_irect_width(window_rect), fz_irect_height(window_rect));
                        }
                        else {
                            char mode = bm_type.value();
                            if (mode >= 'a' && mode <= 'z') {
                                std::array<float, 3> box_color = cc3(&HIGHLIGHT_COLORS[3 * (mode - 'a')]);
                                painter->setPen(convert_float3_to_qcolor(&box_color[0]));
                                painter->drawRect(window_rect.x0, window_rect.y0, fz_irect_width(window_rect), fz_irect_height(window_rect));
                            }
                            else if (mode >= 'A' && mode <= 'Z') {
                                std::array<float, 3> box_color = cc3(&HIGHLIGHT_COLORS[3 * (mode - 'A')]);
                                QColor color = convert_float3_to_qcolor(&box_color[0]);
                                color.setAlphaF(0.3f);
                                painter->fillRect(window_rect.x0, window_rect.y0, fz_irect_width(window_rect), fz_irect_height(window_rect), color);
                            }
                        }
                    }
                    else {
                        int flags = Qt::TextWordWrap;
                        if (is_text_rtl(bookmarks[i].description)) {
                            flags |= Qt::AlignRight;
                        }
                        else {
                            flags |= Qt::AlignLeft;
                        }

                        if (static_cast<int>(i) == selected_bookmark_index) {
                            painter->setPen(Qt::DashLine);
                            painter->fillRect(window_qrect, QColor(255, 255, 0, 128));
                            painter->drawRect(window_rect.x0, window_rect.y0, fz_irect_width(window_rect), fz_irect_height(window_rect));
                        }
                        painter->drawText(window_qrect, flags, QString::fromStdWString(bookmarks[i].description));
                    }

                }

            }
        }
    }

    if (has_valid_viewport && should_highlight_words && (!overview_page) && !word_rects.empty()) {
        setup_text_painter();
        QPainter* painter = overlayPainter();

        std::vector<std::string> tags = get_tags(word_rects.size());
        const int view_width = document_view->get_view_width();
        const int view_height = document_view->get_view_height();
        const QString tag_prefix_qstr = tag_prefix.empty() ? QString() : QString::fromStdString(tag_prefix);

        for (size_t i = 0; i < word_rects.size(); i++) {
            if (!tag_prefix.empty() && tags[i].rfind(tag_prefix, 0) != 0) {
                continue;
            }

            DocumentRect current_word_rect = word_rects[i];
            NormalizedWindowRect window_rect = current_word_rect.to_window_normalized(document_view);
            if (!rects_intersect(window_rect, viewport_nrect)) {
                continue;
            }

            int window_x0 = static_cast<int>(window_rect.x0 * view_width / 2 + view_width / 2);
            int window_y0 = static_cast<int>(-window_rect.y0 * view_height / 2 + view_height / 2);

            if (i > 0) {
                if (std::abs(word_rects[i - 1].rect.x0 - current_word_rect.rect.x0) < 5) {
                    window_y0 = static_cast<int>(-window_rect.y1 * view_height / 2 + view_height / 2);
                }
            }

            int window_y1 = static_cast<int>(-window_rect.y1 * view_height / 2 + view_height / 2);

            bool highlighted = is_tag_highlighted(tags[i]);
            QString remaining_tag = QString::fromStdString(tags[i]);
            if (!tag_prefix_qstr.isEmpty()) {
                remaining_tag = remaining_tag.mid(tag_prefix_qstr.size());
            }

            if (remaining_tag.size() > 0) {
                if (highlighted) {
                    auto original_pen = painter->pen();
                    auto original_background = painter->background();
                    painter->setPen(qcc4(KEYBOARD_SELECTED_TAG_TEXT_COLOR));
                    painter->setBackground(qcc4(KEYBOARD_SELECTED_TAG_BACKGROUND_COLRO));
                    painter->drawText(window_x0, (window_y0 + window_y1) / 2, remaining_tag);
                    painter->setPen(original_pen);
                    painter->setBackground(original_background);
                }
                else {
                    painter->drawText(window_x0, (window_y0 + window_y1) / 2, remaining_tag);
                }
            }
        }
    }

    if (has_valid_viewport && should_highlight_links && should_show_numbers && (!overview_page)) {

        document_view->get_visible_links(all_visible_links);
        if (!all_visible_links.empty()) {
            setup_text_painter();
            QPainter* painter = overlayPainter();
            const int view_width = document_view->get_view_width();
            const int view_height = document_view->get_view_height();

            for (size_t i = 0; i < all_visible_links.size(); i++) {
                const auto& link = all_visible_links[i];
                if (link.rects.empty()) continue;

                std::string index_string = ALPHABETIC_LINK_TAGS
                    ? get_aplph_tag(i, all_visible_links.size())
                    : std::to_string(i);

                if (!tag_prefix.empty()) {
                    if (index_string.rfind(tag_prefix, 0) != 0) {
                        continue;
                    }
                    index_string = index_string.substr(tag_prefix.size());
                }

                bool should_draw = true;

                // some malformed doucments have multiple overlapping links which makes reading
                // the link labels difficult. Here we only draw the link text if there are no
                // other close links. This has quadratic runtime but it should not matter since
                // there are not many links in a single PDF page.
                if (HIDE_OVERLAPPING_LINK_LABELS) {
                    for (size_t j = i + 1; j < all_visible_links.size(); j++) {
                        const auto& other_link = all_visible_links[j];
                        if (other_link.rects.empty()) continue;
                        float distance = std::abs(other_link.rects[0].x0 - link.rects[0].x0) + std::abs(other_link.rects[0].y0 - link.rects[0].y0);
                        if (distance < 10) {
                            should_draw = false;
                            break;
                        }
                    }
                }
                if (!should_draw) continue;

                NormalizedWindowRect window_rect = DocumentRect(link.rects[0], link.source_page).to_window_normalized(document_view);
                if (!rects_intersect(window_rect, viewport_nrect)) {
                    continue;
                }

                int window_x = static_cast<int>(window_rect.x0 * view_width / 2 + view_width / 2);
                int window_y = static_cast<int>(-window_rect.y0 * view_height / 2 + view_height / 2);

                painter->drawText(window_x, window_y, QString::fromStdString(index_string));
            }
        }
    }

    if (should_show_rect_hints) {
        std::vector<std::pair<QRect, QString>> hints = get_hint_rect_and_texts();
        if (!hints.empty()) {
            int flags = Qt::TextWordWrap | Qt::AlignCenter;
            QPainter* painter = overlayPainter();

            for (const auto& [hint_rect, hint_text] : hints) {
                painter->fillRect(hint_rect, QColor(0, 0, 0, 200));
            }

            painter->setPen(QColor(255, 255, 255, 255));

            for (const auto& [hint_rect, hint_text] : hints) {
                painter->drawText(hint_rect, flags, hint_text);
            }
        }
    }


    beginGpuSection();
    bindVertexLayout(vertex_array_object);
    bind_default();
    bindBuffer(Gpu::ArrayBuffer, scene_resources.vertex_buffer_object);
    useProgram(scene_resources.highlight_program);

    render_text_highlights();
    render_highlight_annotations();

    if (overview_page) {
        disable(Gpu::CullFace);
        disable(Gpu::Blend);
        /* bindVertexLayout(vertex_array_object); */

        /* bind_default(); */
        render_overview(overview_page.value());
    }
    endGpuSection();

    if (is_in_split_view) {
        QPainter* painter = overlayPainter();
        if (painter) {
            QPen border_pen(split_pane_active ? QColor(80, 170, 255) : QColor(90, 90, 90));
            border_pen.setWidth(split_pane_active ? 3 : 1);
            painter->setPen(border_pen);
            painter->setBrush(Qt::NoBrush);
            painter->drawRect(1, 1, std::max(0, width() - 2), std::max(0, height() - 2));
        }
    }

}

void PdfViewWidget::set_split_pane_state(bool in_split, bool is_active) {
    is_in_split_view = in_split;
    split_pane_active = is_active;
}

PdfViewWidget::ThumbnailGridLayout PdfViewWidget::compute_thumbnail_grid_layout(int num_pages) const {
    ThumbnailGridLayout layout;
    const int view_w = std::max(1, width());
    const int view_h = std::max(1, height());
    layout.gap = 16;
    layout.margin_top = 40;
    layout.label_h = 24;
    layout.cols = std::clamp((view_w - 32) / 210, 2, 6);
    const int avail_w = std::max(120, view_w - 32 - layout.gap * (layout.cols - 1));
    layout.cell_w = avail_w / layout.cols;
    layout.margin_x = std::max(8, (view_w - (layout.cols * layout.cell_w + (layout.cols - 1) * layout.gap)) / 2);
    const int thumb_body_h = static_cast<int>(layout.cell_w * 1.32f);
    layout.cell_h = std::max(90, thumb_body_h + layout.label_h);
    layout.visible_rows = std::max(1, (view_h - layout.margin_top - 12) / (layout.cell_h + layout.gap));
    layout.total_rows = std::max(1, (num_pages + layout.cols - 1) / layout.cols);
    const int max_start_row = std::max(0, layout.total_rows - layout.visible_rows);
    layout.start_row = std::clamp(thumbnail_scroll_row, 0, max_start_row);
    return layout;
}

void PdfViewWidget::set_thumbnail_grid_active(bool active) {
    thumbnail_grid_active = active;
    if (active && valid_document()) {
        int num_pages = doc()->num_pages();
        if (num_pages > 0) {
            thumbnail_selected_page = std::clamp(document_view->get_center_page_number(), 0, num_pages - 1);
            ThumbnailGridLayout layout = compute_thumbnail_grid_layout(num_pages);
            int sel_row = thumbnail_selected_page / layout.cols;
            thumbnail_scroll_row = std::clamp(sel_row - layout.visible_rows / 2, 0, std::max(0, layout.total_rows - layout.visible_rows));
        }
        else {
            thumbnail_selected_page = 0;
            thumbnail_scroll_row = 0;
        }
    }
    update();
}

void PdfViewWidget::set_thumbnail_selected_page(int page) {
    if (!valid_document()) return;
    int num_pages = doc()->num_pages();
    if (num_pages <= 0) return;
    thumbnail_selected_page = std::clamp(page, 0, num_pages - 1);
    ThumbnailGridLayout layout = compute_thumbnail_grid_layout(num_pages);
    int sel_row = thumbnail_selected_page / layout.cols;
    if (sel_row < layout.start_row) {
        thumbnail_scroll_row = sel_row;
    }
    else if (sel_row >= layout.start_row + layout.visible_rows) {
        thumbnail_scroll_row = sel_row - layout.visible_rows + 1;
    }
    update();
}

void PdfViewWidget::move_thumbnail_selection(int delta_col, int delta_row) {
    if (!valid_document()) return;
    int num_pages = doc()->num_pages();
    if (num_pages <= 0) return;
    ThumbnailGridLayout layout = compute_thumbnail_grid_layout(num_pages);
    int next_page = thumbnail_selected_page + delta_col + delta_row * layout.cols;
    set_thumbnail_selected_page(next_page);
}

void PdfViewWidget::scroll_thumbnail_grid(int delta_rows) {
    if (!valid_document()) return;
    int num_pages = doc()->num_pages();
    if (num_pages <= 0) return;
    ThumbnailGridLayout layout = compute_thumbnail_grid_layout(num_pages);
    int max_start = std::max(0, layout.total_rows - layout.visible_rows);
    thumbnail_scroll_row = std::clamp(layout.start_row + delta_rows, 0, max_start);
    update();
}

std::optional<int> PdfViewWidget::thumbnail_page_at_pos(QPoint local_pos) {
    if (!thumbnail_grid_active || !valid_document()) return {};
    int num_pages = doc()->num_pages();
    if (num_pages <= 0) return {};
    ThumbnailGridLayout layout = compute_thumbnail_grid_layout(num_pages);

    int x = local_pos.x() - layout.margin_x;
    int y = local_pos.y() - layout.margin_top;
    if (x < 0 || y < 0) return {};

    int step_x = layout.cell_w + layout.gap;
    int step_y = layout.cell_h + layout.gap;
    int col = x / step_x;
    int vis_row = y / step_y;
    if (col < 0 || col >= layout.cols) return {};
    if ((x % step_x) >= layout.cell_w) return {};
    if ((y % step_y) >= layout.cell_h) return {};

    int page = (layout.start_row + vis_row) * layout.cols + col;
    if (page < 0 || page >= num_pages) return {};
    return page;
}

void PdfViewWidget::render_thumbnail_grid() {
    Document* target_doc = doc();
    if (!target_doc || width() <= 0 || height() <= 0) return;
    const int num_pages = target_doc->num_pages();
    if (num_pages <= 0) return;

    const ThumbnailGridLayout layout = compute_thumbnail_grid_layout(num_pages);
    thumbnail_scroll_row = layout.start_row;
    const int view_w = std::max(1, width());
    const int view_h = std::max(1, height());
    const std::wstring& doc_path = target_doc->get_path();
    const bool should_render_annots = target_doc->should_render_pdf_annotations();
    const float dpr_f = static_cast<float>(devicePixelRatioF());
    const float thumb_area_h = static_cast<float>(std::max(32, layout.cell_h - layout.label_h));
    const float thumb_area_w = static_cast<float>(layout.cell_w);

    const int first_page = layout.start_row * layout.cols;
    const int max_vis_rows = layout.visible_rows + 1;
    const int last_page = std::min(num_pages, first_page + max_vis_rows * layout.cols);

    beginGpuSection();
    disable(Gpu::CullFace);
    disable(Gpu::Blend);
    bindVertexLayout(vertex_array_object);
    bind_default();
    clear_background_color();

    struct DrawnThumbCell {
        int page;
        QRect cell_rect;
        QRect image_rect;
        QRect label_rect;
    };
    std::vector<DrawnThumbCell> drawn_cells;
    drawn_cells.reserve(static_cast<size_t>(std::max(0, last_page - first_page)));

    constexpr int MAX_THUMBNAIL_DISPATCH_PER_FRAME = 12;
    int dispatched_misses = 0;
    bool any_pending = false;

    for (int page = first_page; page < last_page; ++page) {
        int idx_in_grid = page - first_page;
        int vis_row = idx_in_grid / layout.cols;
        int col = idx_in_grid % layout.cols;

        int cell_x = layout.margin_x + col * (layout.cell_w + layout.gap);
        int cell_y = layout.margin_top + vis_row * (layout.cell_h + layout.gap);
        if (cell_y >= view_h) continue;

        float pw = target_doc->get_page_width(page);
        float ph = target_doc->get_page_height(page);
        if (pw <= 0.0f || ph <= 0.0f) {
            pw = 100.0f;
            ph = 140.0f;
        }
        if (rotation_index % 2 == 1) {
            std::swap(pw, ph);
        }

        float scale = std::min(thumb_area_w / pw, thumb_area_h / ph);
        float thumb_zoom = std::clamp(std::round(scale * 50.0f) / 50.0f, 0.05f, 1.0f);

        int draw_w = std::max(16, static_cast<int>(std::round(pw * scale)));
        int draw_h = std::max(16, static_cast<int>(std::round(ph * scale)));
        int img_x = cell_x + (layout.cell_w - draw_w) / 2;
        int img_y = cell_y + (static_cast<int>(thumb_area_h) - draw_h) / 2;

        DrawnThumbCell info;
        info.page = page;
        info.cell_rect = QRect(cell_x, cell_y, layout.cell_w, layout.cell_h);
        info.image_rect = QRect(img_x, img_y, draw_w, draw_h);
        info.label_rect = QRect(cell_x, cell_y + layout.cell_h - layout.label_h, layout.cell_w, layout.label_h);
        drawn_cells.push_back(info);

        NormalizedWindowRect win_rect;
        win_rect.x0 = (2.0f * static_cast<float>(img_x)) / static_cast<float>(view_w) - 1.0f;
        win_rect.x1 = (2.0f * static_cast<float>(img_x + draw_w)) / static_cast<float>(view_w) - 1.0f;
        win_rect.y0 = 1.0f - (2.0f * static_cast<float>(img_y)) / static_cast<float>(view_h);
        win_rect.y1 = 1.0f - (2.0f * static_cast<float>(img_y + draw_h)) / static_cast<float>(view_h);

        float quad_verts[8];
        rect_to_quad(win_rect, quad_verts);

        RenderHandle texture = 0;
        bool exact = false;
        int rw = 0;
        int rh = 0;
        bool already_cached = pdf_renderer->is_page_rendered(doc_path, page, should_render_annots, -1, 1, 1, thumb_zoom, dpr_f);
        if (already_cached || dispatched_misses < MAX_THUMBNAIL_DISPATCH_PER_FRAME) {
            texture = pdf_renderer->find_rendered_page(doc_path, page, should_render_annots, -1, 1, 1, thumb_zoom, dpr_f, &rw, &rh, &exact);
            if (!already_cached && !exact) {
                ++dispatched_misses;
                any_pending = true;
            }
        }
        else {
            any_pending = true;
        }

        if (texture != 0) {
            bind_program(ColorPalette::None);
            bindTexture(Gpu::Texture2D, texture);
        }
        else {
            float placeholder[3] = { 0.88f, 0.89f, 0.92f };
            std::array<float, 3> bg = cc3(placeholder);
            useProgram(scene_resources.highlight_program);
            uniform1f(scene_resources.highlight_opacity_uniform_location, 1.0f);
            uniform3fv(scene_resources.highlight_color_uniform_location, 1, &bg[0]);
        }

        enableAttribute(0);
        enableAttribute(1);
        bindBuffer(Gpu::ArrayBuffer, scene_resources.uv_buffer_object);
        bufferData(Gpu::ArrayBuffer, sizeof(g_quad_uvs), rotation_uvs[rotation_index], Gpu::DynamicDraw);
        bindBuffer(Gpu::ArrayBuffer, scene_resources.vertex_buffer_object);
        bufferData(Gpu::ArrayBuffer, sizeof(quad_verts), quad_verts, Gpu::DynamicDraw);
        drawArrays(Gpu::TriangleStrip, 0, 4);
    }

    waiting_for_visible_raster |= any_pending;
    endGpuSection();

    if (QPainter* painter = overlayPainter()) {
        QFont thumb_font = painter->font();
        int base_pt = thumb_font.pointSize() > 0 ? thumb_font.pointSize() : 10;
        thumb_font.setPointSize(std::max(9, base_pt));
        painter->setFont(thumb_font);

        const QRect header_rect(0, 6, view_w, 28);
        painter->fillRect(QRect(0, 0, view_w, 36), QColor(20, 22, 28, 220));
        painter->setPen(QColor(235, 240, 248));
        painter->drawText(header_rect, Qt::AlignCenter,
            QString("Thumbnail Grid (%1 / %2)  |  hjkl/Arrows: select   Enter/Click: jump   Esc: close")
                .arg(thumbnail_selected_page + 1)
                .arg(num_pages));

        for (const auto& cell : drawn_cells) {
            const bool is_sel = (cell.page == thumbnail_selected_page);
            if (is_sel) {
                QPen sel_pen(QColor(78, 168, 255), 3);
                painter->setPen(sel_pen);
                painter->setBrush(Qt::NoBrush);
                painter->drawRect(cell.image_rect.adjusted(-3, -3, 3, 3));
                painter->fillRect(cell.label_rect, QColor(42, 118, 210, 225));
                painter->setPen(QColor(255, 255, 255));
            }
            else {
                painter->setPen(QPen(QColor(110, 115, 128, 180), 1));
                painter->setBrush(Qt::NoBrush);
                painter->drawRect(cell.image_rect);
                painter->fillRect(cell.label_rect, QColor(28, 30, 36, 200));
                painter->setPen(QColor(220, 224, 232));
            }
            painter->drawText(cell.label_rect, Qt::AlignCenter, QString("Page %1").arg(cell.page + 1));
        }

        if (is_in_split_view) {
            QPen border_pen(split_pane_active ? QColor(80, 170, 255) : QColor(90, 90, 90));
            border_pen.setWidth(split_pane_active ? 3 : 1);
            painter->setPen(border_pen);
            painter->setBrush(Qt::NoBrush);
            painter->drawRect(1, 1, std::max(0, view_w - 2), std::max(0, view_h - 2));
        }
    }
}

bool PdfViewWidget::get_is_searching(float* prog) {
    std::lock_guard lock(search_results_mutex);
    if (is_search_cancelled) {
        return false;
    }

    if (is_searching) {
        if (prog) {
            *prog = percent_done;
        }
    }
    return true;
}

void PdfViewWidget::search_text(const std::wstring& text, SearchCaseSensitivity case_sensitive, bool regex, std::optional<std::pair<int, int>> range) {

    cancel_search();
    if (!document_view || !document_view->get_document()) return;

    int min_page = -1;
    int max_page = 2147483647;
    if (range.has_value()) {
        min_page = range.value().first;
        max_page = range.value().second;
    }

    if (document_view->get_document()->is_super_fast_index_ready()) {
        if (!text.empty()) {
            int current_page = document_view->get_center_page_number();
            std::vector<SearchResult> results;
            if (regex) {
                results = document_view->get_document()->search_regex(text, case_sensitive, current_page, min_page, max_page);
            }
            else {
                results = document_view->get_document()->search_text(text, case_sensitive, current_page, min_page, max_page);
            }
            std::lock_guard lock(search_results_mutex);
            search_results = std::move(results);
            is_searching = false;
            is_search_cancelled = false;
            percent_done = 1.0f;
        }
    }
    else {

        int current_page = document_view->get_center_page_number();
        if (current_page >= 0) {
            {
                std::lock_guard lock(search_results_mutex);
                is_searching = true;
                is_search_cancelled = false;
            }
            pdf_renderer->add_request(
                document_view->get_document()->get_path(),
                current_page,
                text,
                regex,
                &search_results,
                &percent_done,
                &is_searching,
                &search_results_mutex,
                range);

        }
    }
}

void PdfViewWidget::set_dark_mode(bool mode) {
    if (mode == true) {
        this->color_mode = ColorPalette::Dark;
    }
    else {
        this->color_mode = ColorPalette::Normal;
    }
}

void PdfViewWidget::toggle_dark_mode() {
    set_dark_mode(!(this->color_mode == ColorPalette::Dark));
}

void PdfViewWidget::set_synctex_highlights(std::vector<DocumentRect> highlights) {
    synctex_highlight_time = QTime::currentTime();
    synctex_highlights = std::move(highlights);
}

void PdfViewWidget::on_document_view_reset() {
    this->synctex_highlights.clear();
    last_center_page = -1;
    last_zoom_level = -1.0f;
    reading_direction = 1;
    last_lookahead_page = -1;
    if (pdf_renderer) {
        pdf_renderer->cancel_speculative_requests();
    }
}

PdfViewWidget::~PdfViewWidget() {
    if (pdf_renderer) {
        pdf_renderer->cancel_speculative_requests();
        // Qt can delete a closed window before main's final renderer join.
        pdf_renderer->cancel_search(&search_results);
    }
}


void PdfViewWidget::mouseMoveEvent(QMouseEvent* mouse_event) {

    if (is_helper && (document_view != nullptr)) {

        int x = mouse_event->pos().x();
        int y = mouse_event->pos().y();

        int x_diff = x - last_mouse_down_window_x;
        int y_diff = y - last_mouse_down_window_y;

        float x_diff_doc = x_diff / document_view->get_zoom_level();
        float y_diff_doc = y_diff / document_view->get_zoom_level();

        document_view->set_offsets(last_mouse_down_document_offset_x + x_diff_doc, last_mouse_down_document_offset_y - y_diff_doc);
        update();
    }
}

void PdfViewWidget::mousePressEvent(QMouseEvent* mevent) {
    if (is_helper && (document_view != nullptr)) {
        int window_x = mevent->pos().x();
        int window_y = mevent->pos().y();

        if (mevent->button() == Qt::MouseButton::LeftButton) {
            last_mouse_down_window_x = window_x;
            last_mouse_down_window_y = window_y;

            last_mouse_down_document_offset_x = document_view->get_offset_x();
            last_mouse_down_document_offset_y = document_view->get_offset_y();
        }
    }
}

void PdfViewWidget::mouseReleaseEvent(QMouseEvent* mouse_event) {

    if (is_helper && (document_view != nullptr)) {

        int x = mouse_event->pos().x();
        int y = mouse_event->pos().y();

        int x_diff = x - last_mouse_down_window_x;
        int y_diff = y - last_mouse_down_window_y;

        float x_diff_doc = x_diff / document_view->get_zoom_level();
        float y_diff_doc = y_diff / document_view->get_zoom_level();

        document_view->set_offsets(last_mouse_down_document_offset_x + x_diff_doc, last_mouse_down_document_offset_y - y_diff_doc);

        OpenedBookState new_book_state = document_view->get_state().book_state;
        if (this->on_link_edit) {
            (this->on_link_edit.value())(new_book_state);
        }

        update();
    }
}

void PdfViewWidget::wheelEvent(QWheelEvent* wevent) {
    if (is_helper && (document_view != nullptr)) {

        bool is_control_pressed = QApplication::queryKeyboardModifiers().testFlag(Qt::ControlModifier)
            || QApplication::queryKeyboardModifiers().testFlag(Qt::MetaModifier);

        if (is_control_pressed) {
            if (wevent->angleDelta().y() > 0) {
                float pev_zoom_level = document_view->get_zoom_level();
                float new_zoom_level = pev_zoom_level * ZOOM_INC_FACTOR;
                document_view->set_zoom_level(new_zoom_level, true);
            }

            if (wevent->angleDelta().y() < 0) {
                float pev_zoom_level = document_view->get_zoom_level();
                float new_zoom_level = pev_zoom_level / ZOOM_INC_FACTOR;
                document_view->set_zoom_level(new_zoom_level, true);
            }
        }
        else {
            float prev_doc_x = document_view->get_offset_x();
            float prev_doc_y = document_view->get_offset_y();
            float prev_zoom_level = document_view->get_zoom_level();

            float delta_y = wevent->angleDelta().y() * VERTICAL_MOVE_AMOUNT / prev_zoom_level;
            float delta_x = wevent->angleDelta().x() * VERTICAL_MOVE_AMOUNT / prev_zoom_level;

            document_view->set_offsets(prev_doc_x + delta_x, prev_doc_y - delta_y);
        }

        OpenedBookState new_book_state = document_view->get_state().book_state;
        if (this->on_link_edit) {
            (this->on_link_edit.value())(new_book_state);
        }
        update();
    }

}

void PdfViewWidget::register_on_link_edit_listener(std::function<void(const OpenedBookState&)> listener) {
    this->on_link_edit = listener;
}
void PdfViewWidget::set_overview_page(std::optional<OverviewState> overview) {
    if (overview.has_value()) {
        Document* target = document_view->get_document();
        if (overview.value().doc != nullptr) {
            target = overview.value().doc;
        }

        if (!target) {
            return;
        }
        float offset = overview.value().absolute_offset_y;
        if (offset < 0) {
            overview.value().absolute_offset_y = 0;
        }
        if (offset > target->max_y_offset()) {
            overview.value().absolute_offset_y = target->max_y_offset();
        }
    }

    this->overview_page = overview;
}

std::optional<OverviewState> PdfViewWidget::get_overview_page() {
    return overview_page;
}

void PdfViewWidget::draw_empty_helper_message(QString message) {
    // should be called with native painting disabled

    QFontMetrics fm(QApplication::font());
    int message_width = fm.boundingRect(message).width();
    int message_height = fm.height();

    int view_width = document_view ? document_view->get_view_width() : width();
    int view_height = document_view ? document_view->get_view_height() : height();

    overlayPainter()->drawText(view_width / 2 - message_width / 2, view_height / 2 - message_height / 2, message);
}


NormalizedWindowRect PdfViewWidget::get_overview_rect() {
    NormalizedWindowRect res;
    res.x0 = overview_offset_x - overview_half_width;
    res.y0 = overview_offset_y - overview_half_height;
    res.x1 = overview_offset_x + overview_half_width;
    res.y1 = overview_offset_y + overview_half_height;
    return res;
}

NormalizedWindowRect	PdfViewWidget::get_overview_rect_pixel_perfect(int widget_width, int widget_height, int view_width, int view_height) {
    NormalizedWindowRect res;
    if (widget_width <= 0 || widget_height <= 0) {
        return res;
    }
    int x0_pixel = static_cast<int>((((overview_offset_x - overview_half_width) + 1.0f) / 2.0f) * widget_width);
    int x1_pixel = x0_pixel + view_width;
    int y0_pixel = static_cast<int>((((-overview_offset_y - overview_half_height) + 1.0f) / 2.0f) * widget_height);
    int y1_pixel = y0_pixel + view_height;

    res.x0 = (static_cast<float>(x0_pixel) / static_cast<float>(widget_width)) * 2.0f - 1.0f;
    res.x1 = (static_cast<float>(x1_pixel) / static_cast<float>(widget_width)) * 2.0f - 1.0f;
    res.y0 = (static_cast<float>(y0_pixel) / static_cast<float>(widget_height)) * 2.0f - 1.0f;
    res.y1 = (static_cast<float>(y1_pixel) / static_cast<float>(widget_height)) * 2.0f - 1.0f;

    return res;
}

std::vector<NormalizedWindowRect> PdfViewWidget::get_overview_border_rects() {
    std::vector<NormalizedWindowRect> res;

    NormalizedWindowRect bottom_rect;
    NormalizedWindowRect top_rect;
    NormalizedWindowRect left_rect;
    NormalizedWindowRect right_rect;

    bottom_rect.x0 = overview_offset_x - overview_half_width;
    bottom_rect.y0 = overview_offset_y - overview_half_height - 0.05f;
    bottom_rect.x1 = overview_offset_x + overview_half_width;
    bottom_rect.y1 = overview_offset_y - overview_half_height + 0.05f;

    top_rect.x0 = overview_offset_x - overview_half_width;
    top_rect.y0 = overview_offset_y + overview_half_height - 0.05f;
    top_rect.x1 = overview_offset_x + overview_half_width;
    top_rect.y1 = overview_offset_y + overview_half_height + 0.05f;

    left_rect.x0 = overview_offset_x - overview_half_width - 0.05f;
    left_rect.y0 = overview_offset_y - overview_half_height;
    left_rect.x1 = overview_offset_x - overview_half_width + 0.05f;
    left_rect.y1 = overview_offset_y + overview_half_height;

    right_rect.x0 = overview_offset_x + overview_half_width - 0.05f;
    right_rect.y0 = overview_offset_y - overview_half_height;
    right_rect.x1 = overview_offset_x + overview_half_width + 0.05f;
    right_rect.y1 = overview_offset_y + overview_half_height;

    res.push_back(bottom_rect);
    res.push_back(top_rect);
    res.push_back(left_rect);
    res.push_back(right_rect);

    return res;
}

bool PdfViewWidget::is_window_point_in_overview(NormalizedWindowPos window_point) {
    if (get_overview_page()) {
        NormalizedWindowRect rect = get_overview_rect();
        return rect.contains(window_point);
    }
    return false;
}

bool PdfViewWidget::is_window_point_in_overview_border(NormalizedWindowPos window_point, OverviewSide* which_border) {

    if (!get_overview_page().has_value()) {
        return false;
    }

    std::vector<NormalizedWindowRect> rects = get_overview_border_rects();
    for (size_t i = 0; i < rects.size(); i++) {
        if (rects[i].contains(window_point)) {
            *which_border = static_cast<OverviewSide>(i);
            return true;
        }
    }
    return false;
}

void PdfViewWidget::get_overview_offsets(float* offset_x, float* offset_y) {
    *offset_x = overview_offset_x;
    *offset_y = overview_offset_y;
}
void PdfViewWidget::set_overview_offsets(float offset_x, float offset_y) {
    overview_offset_x = offset_x;
    overview_offset_y = offset_y;
}

void PdfViewWidget::set_overview_offsets(fvec2 offsets) {
    set_overview_offsets(offsets.x(), offsets.y());
}

float PdfViewWidget::get_overview_side_pos(int index) {
    if (index == OverviewSide::bottom) {
        return overview_offset_y - overview_half_height;
    }
    else if (index == OverviewSide::top) {
        return overview_offset_y + overview_half_height;
    }
    else if (index == OverviewSide::left) {
        return overview_offset_x - overview_half_width;
    }
    else {
        return overview_offset_x + overview_half_width;
    }
}

void PdfViewWidget::set_overview_side_pos(OverviewSide index, NormalizedWindowRect original_rect, fvec2 diff) {

    NormalizedWindowRect new_rect = original_rect;

    if (index == OverviewSide::bottom) {
        float new_bottom_pos = original_rect.y0 + diff.y();
        if (new_bottom_pos < original_rect.y1) {
            new_rect.y0 = new_bottom_pos;
        }
    }
    if (index == OverviewSide::top) {
        float new_top_pos = original_rect.y1 + diff.y();
        if (new_top_pos > original_rect.y0) {
            new_rect.y1 = new_top_pos;
        }
    }
    if (index == OverviewSide::left) {
        float new_left_pos = original_rect.x0 + diff.x();
        if (new_left_pos < original_rect.x1) {
            new_rect.x0 = new_left_pos;
        }
    }
    if (index == OverviewSide::right) {
        float new_right_pos = original_rect.x1 + diff.x();
        if (new_right_pos > original_rect.x0) {
            new_rect.x1 = new_right_pos;
        }
    }
    set_overview_rect(new_rect);

}

void PdfViewWidget::set_overview_rect(NormalizedWindowRect rect) {
    float halfwidth = rect.width() / 2;
    float halfheight = rect.height() / 2;
    float offset_x = rect.x0 + halfwidth;
    float offset_y = rect.y0 + halfheight;

    overview_offset_x = offset_x;
    overview_offset_y = offset_y;
    overview_half_width = halfwidth;
    overview_half_height = halfheight;
}

void PdfViewWidget::set_custom_color_mode(bool mode) {
    if (mode) {
        this->color_mode = ColorPalette::Custom;
    }
    else {
        this->color_mode = ColorPalette::Normal;
    }
}

void PdfViewWidget::toggle_custom_color_mode() {
    set_custom_color_mode(!(this->color_mode == ColorPalette::Custom));
}

void PdfViewWidget::bind_program(ColorPalette forced_palette) {
    ColorPalette mode = forced_palette == None ? color_mode : forced_palette;
    if (mode == ColorPalette::Dark) {
        useProgram(scene_resources.rendered_dark_program);
        uniform1f(scene_resources.dark_mode_contrast_uniform_location, DARK_MODE_CONTRAST);
    }
    else if (mode == ColorPalette::Custom) {
        useProgram(scene_resources.custom_color_program);
        float transform_matrix[16];
        get_custom_color_transform_matrix(transform_matrix);
        uniformMatrix4fv(scene_resources.custom_color_transform_uniform_location, 1, true, transform_matrix);

    }
    else {
        useProgram(scene_resources.rendered_program);
        //uniform1f(scene_resources.gamma_uniform_location, GAMMA);
    }
}

DocumentPos PdfViewWidget::window_pos_to_overview_pos(NormalizedWindowPos window_pos) {
    Document* target = doc(true);

    float window_width = static_cast<float>(size().width());
    float window_height = static_cast<float>(size().height());
    int window_x = static_cast<int>((1.0f + window_pos.x) / 2 * window_width);
    int window_y = static_cast<int>((1.0f - window_pos.y) / 2 * window_height);
    if (!target || !overview_page.has_value()) {
        return { 0, 0.0f, 0.0f };
    }
    DocumentPos docpos = target->absolute_to_page_pos_uncentered(
        { get_overview_page()->absolute_offset_x, get_overview_page()->absolute_offset_y});

    float zoom_level = get_overview_zoom_level();
    if (zoom_level <= 0.0f) {
        return { 0, 0.0f, 0.0f };
    }

    int overview_h_mid = overview_offset_x * window_width / 2 + window_width / 2;
    int overview_mid = (-overview_offset_y) * window_height / 2 + window_height / 2;

    float relative_window_x = static_cast<float>(window_x - overview_h_mid) / zoom_level;
    float relative_window_y = static_cast<float>(window_y - overview_mid) / zoom_level;

    float page_half_width = (docpos.page >= 0 && docpos.page < target->num_pages())
        ? target->get_page_width(docpos.page) / 2.0f
        : 0.0f;
    float doc_offset_x = -docpos.x + relative_window_x + page_half_width;
    float doc_offset_y = docpos.y + relative_window_y;
    int doc_page = docpos.page;
    return { doc_page, doc_offset_x, doc_offset_y };
}

void PdfViewWidget::toggle_highlight_words() {
    this->should_highlight_words = !this->should_highlight_words;
}

void PdfViewWidget::set_highlight_words(std::vector<DocumentRect>& rects) {
    word_rects = std::move(rects);
}

void PdfViewWidget::set_should_highlight_words(bool should_highlight) {
    this->should_highlight_words = should_highlight;
}

void PdfViewWidget::rotate_clockwise() {
    rotation_index = (rotation_index + 1) % 4;
}

void PdfViewWidget::rotate_counterclockwise() {
    rotation_index = (rotation_index - 1) % 4;
    if (rotation_index < 0) {
        rotation_index += 4;
    }
}

int PdfViewWidget::get_rotation_index() const {
    return rotation_index;
}

void PdfViewWidget::set_rotation_index(int index) {
    int normalized = index % 4;
    if (normalized < 0) normalized += 4;
    rotation_index = normalized;
}

bool PdfViewWidget::is_rotated() {
    return rotation_index != 0;
}

void PdfViewWidget::enable_stencil() {
    enable(Gpu::StencilTest);
    stencilMask(0xFF);
}

void PdfViewWidget::write_to_stencil() {
    stencilFunc(Gpu::Never, 1, 0xFF);
    stencilOp(Gpu::Replace, Gpu::Replace, Gpu::Replace);
}

void PdfViewWidget::use_stencil_to_write(bool eq) {
    //stencilFunc(Gpu::Equal, 1, 0xFF);
    if (eq) {
        stencilFunc(Gpu::Equal, 1, 0xFF);
    }
    else {
        stencilFunc(Gpu::NotEqual, 1, 0xFF);
    }
    stencilOp(Gpu::Keep, Gpu::Keep, Gpu::Keep);
}

void PdfViewWidget::disable_stencil() {
    disable(Gpu::StencilTest);
}

void PdfViewWidget::render_transparent_background() {

    float bar_data[] = {
        -1, -1,
        1, -1,
        -1, 1,
        1, 1
    };

    disable(Gpu::CullFace);
    useProgram(scene_resources.vertical_line_program);

    float background_color[4] = { 1.0f, 1.0f, 1.0f, 1 - FASTREAD_OPACITY };

    if (this->color_mode == ColorPalette::Normal) {
    }
    else if (this->color_mode == ColorPalette::Dark) {
        background_color[0] = background_color[1] = background_color[2] = 0;
    }
    else {
        background_color[0] = CUSTOM_BACKGROUND_COLOR[0];
        background_color[1] = CUSTOM_BACKGROUND_COLOR[1];
        background_color[2] = CUSTOM_BACKGROUND_COLOR[2];
    }

    uniform4fv(scene_resources.line_color_uniform_location,
        1,
        background_color);

    float time = -QDateTime::currentDateTime().msecsTo(creation_time);
    uniform1f(scene_resources.line_time_uniform_location, time);

    enableAttribute(0);
    enableAttribute(1);
    enable(Gpu::Blend);
    blendFunc(Gpu::SrcAlpha, Gpu::OneMinusSrcAlpha);

    bindBuffer(Gpu::ArrayBuffer, scene_resources.vertex_buffer_object);
    bufferData(Gpu::ArrayBuffer, sizeof(bar_data), bar_data, Gpu::DynamicDraw);
    drawArrays(Gpu::TriangleStrip, 0, 4);

    disableAttribute(0);
    disableAttribute(1);
    disable(Gpu::Blend);
}

void PdfViewWidget::draw_stencil_rects(const std::vector<NormalizedWindowRect>& rects) {
    std::vector<float> window_rects;

    for (auto rect : rects) {

        float triangle1[6] = {
            rect.x0, rect.y0,
            rect.x0, rect.y1,
            rect.x1, rect.y0
        };
        float triangle2[6] = {
            rect.x1, rect.y0,
            rect.x0, rect.y1,
            rect.x1, rect.y1
        };

        for (int i = 0; i < 6; i++) window_rects.push_back(triangle1[i]);
        for (int i = 0; i < 6; i++) window_rects.push_back(triangle2[i]);
    }

    useProgram(scene_resources.stencil_program);
    enableAttribute(0);
    bindBuffer(Gpu::ArrayBuffer, scene_resources.vertex_buffer_object);
    bufferData(Gpu::ArrayBuffer, window_rects.size() * sizeof(float), window_rects.data(), Gpu::DynamicDraw);
    drawArrays(Gpu::Triangles, 0, rects.size() * 6);
    disableAttribute(0);

}

void PdfViewWidget::draw_stencil_rects(int page, const std::vector<PagelessDocumentRect>& rects, bool in_overview) {
    std::vector<NormalizedWindowRect> normalized_rects;
    for (auto rect : rects) {
        if (in_overview) {
            normalized_rects.push_back(document_to_overview_rect(DocumentRect(rect, page)));
        }
        else {
            normalized_rects.push_back(DocumentRect(rect, page).to_window_normalized(document_view));
        }
    }
    draw_stencil_rects(normalized_rects);
}

void PdfViewWidget::toggle_fastread_mode() {
    fastread_mode = !fastread_mode;
}

void PdfViewWidget::get_overview_size(float* width, float* height) {
    *width = overview_half_width;
    *height = overview_half_height;
}

void PdfViewWidget::setup_text_painter() {

    int bgcolor[4];
    int textcolor[4];

    convert_color4(KEYBOARD_SELECT_BACKGROUND_COLOR, bgcolor);
    convert_color4(KEYBOARD_SELECT_TEXT_COLOR, textcolor);

    QBrush background_brush = QBrush(QColor(bgcolor[0], bgcolor[1], bgcolor[2], bgcolor[3]));
    QFont font(QString::fromStdWString(TAG_FONT_FACE));
    font.setStyleHint(QFont::Monospace);
    font.setPixelSize(KEYBOARD_SELECT_FONT_SIZE);
    overlayPainter()->setBackgroundMode(Qt::BGMode::OpaqueMode);
    overlayPainter()->setBackground(background_brush);
    overlayPainter()->setPen(QColor(textcolor[0], textcolor[1], textcolor[2], textcolor[3]));
    overlayPainter()->setFont(font);

}

void PdfViewWidget::get_overview_window_vertices(float out_vertices[2 * 4]) {

    out_vertices[0] = overview_offset_x - overview_half_width;
    out_vertices[1] = overview_offset_y + overview_half_height;
    out_vertices[2] = overview_offset_x - overview_half_width;
    out_vertices[3] = overview_offset_y - overview_half_height;
    out_vertices[4] = overview_offset_x + overview_half_width;
    out_vertices[5] = overview_offset_y - overview_half_height;
    out_vertices[6] = overview_offset_x + overview_half_width;
    out_vertices[7] = overview_offset_y + overview_half_height;
}

void PdfViewWidget::set_selected_rectangle(AbsoluteRect selected) {
    selected_rectangle = selected;
}

void PdfViewWidget::clear_selected_rectangle() {
    selected_rectangle = {};
}
std::optional<AbsoluteRect> PdfViewWidget::get_selected_rectangle() {
    return selected_rectangle;
}

void PdfViewWidget::set_typing_rect(DocumentRect highlight_rect, std::optional<DocumentRect> wrong_rect) {
    AbsoluteRect absrect = document_view->get_document()->document_to_absolute_rect(highlight_rect);
    character_highlight_rect = absrect;

    if (wrong_rect) {
        AbsoluteRect abswrong = document_view->get_document()->document_to_absolute_rect(wrong_rect.value());
        wrong_character_rect = abswrong;
    }
    else {
        wrong_character_rect = {};
    }

}

Document* PdfViewWidget::get_current_overview_document() {
    if (overview_page) {
        if (overview_page.value().doc) {
            return overview_page->doc;
        }
        else {
            return document_view->get_document();
        }
    }
    else {
        return document_view->get_document();
    }

}

float PdfViewWidget::get_overview_zoom_level(){
    if (!overview_page.has_value()) {
        return 1.0f;
    }
    if (overview_page->zoom_level > 0.0f){
        return overview_page->zoom_level;
    }
    Document* target_doc = doc(true);
    if (!target_doc || !document_view || target_doc->num_pages() <= 0) {
        return 1.0f;
    }
    DocumentPos docpos = target_doc->absolute_to_page_pos_uncentered({ 0, overview_page->absolute_offset_y });
    if (docpos.page < 0 || docpos.page >= target_doc->num_pages()) {
        return 1.0f;
    }
    float page_width = target_doc->get_page_width(docpos.page);
    int view_width = document_view->get_view_width();
    if (page_width <= 0.0f || view_width <= 0 || overview_half_width <= 0.0f) {
        return 1.0f;
    }
    float computed_zoom = (static_cast<float>(view_width) * overview_half_width) / page_width;
    if (!std::isfinite(computed_zoom) || computed_zoom <= 0.0f) {
        return 1.0f;
    }
    overview_page->zoom_level = computed_zoom;
    return overview_page->zoom_level;
}

NormalizedWindowPos PdfViewWidget::document_to_overview_pos(DocumentPos pos) {
    NormalizedWindowPos res{ 0.0f, 0.0f };

    if (overview_page && document_view) {
        OverviewState overview = overview_page.value();
        Document* target_doc = get_current_overview_document();
        if (!target_doc) return res;

        AbsoluteDocumentPos abspos = target_doc->document_to_absolute_pos(pos);

        int view_width = document_view->get_view_width();
        if (view_width <= 0) view_width = width();
        if (view_width <= 0) return res;

        float overview_zoom_level = get_overview_zoom_level() / static_cast<float>(view_width) * 2;

        float relative_x = abspos.x * overview_zoom_level + overview.absolute_offset_x * overview_zoom_level;
        float aspect = height() > 0 ? static_cast<float>(width()) / static_cast<float>(height()) : 1.0f;
        float relative_y = (abspos.y - overview.absolute_offset_y) * overview_zoom_level * aspect;
        float top = overview_offset_y;
        return { overview_offset_x + relative_x, top - relative_y };
    }
    return res;
}

NormalizedWindowRect PdfViewWidget::document_to_overview_rect(DocumentRect doc_rect) {
    DocumentPos top_left = doc_rect.top_left();
    DocumentPos bottom_right = doc_rect.bottom_right();
    NormalizedWindowPos top_left_pos = document_to_overview_pos(top_left);
    NormalizedWindowPos bottom_right_pos = document_to_overview_pos(bottom_right);
    return NormalizedWindowRect(top_left_pos, bottom_right_pos);
}

std::vector<int> PdfViewWidget::get_visible_search_results(std::vector<int>& visible_pages) {
    std::vector<int> res;

    int index = find_search_index_for_visible_pages(visible_pages);
    if (index == -1) return res;

    auto next_index = [&](int ind) {
        return (ind + 1) % search_results.size();
    };

    auto prev_index = [&](int ind) {
        int res = ind - 1;
        if (res == -1) {
            return static_cast<int>(search_results.size() - 1);
        }
        return res;
    };

    auto is_page_visible = [&](int page) {
        return std::find(visible_pages.begin(), visible_pages.end(), search_results[page].page) != visible_pages.end();
    };

    res.push_back(index);
    if (search_results.size() > 0) {
        int next = next_index(index);
        while ((next != index) && is_page_visible(next)) {
            res.push_back(next);
            next = next_index(next);
        }
        if (next != index) {
            int prev = prev_index(index);
            while (is_page_visible(prev)) {
                res.push_back(prev);
                prev = prev_index(prev);
            }

        }
    }

    return res;
}

int PdfViewWidget::find_search_index_for_visible_pages(std::vector<int>& visible_pages) {
    // finds some search index located in the visible pages

    int breakpoint = find_search_results_breakpoint();
    for (int page : visible_pages) {
        int index = find_search_index_for_visible_page(page, breakpoint);
        if (index != -1) {
            return index;
        }
    }
    return -1;
}

int PdfViewWidget::find_search_index_for_visible_page(int page, int breakpoint) {
    if (search_results.empty()) {
        return -1;
    }
    // array is sorted, only one binary search
    const int last_index = static_cast<int>(search_results.size()) - 1;
    if (breakpoint < 0 || breakpoint >= last_index || search_results.size() == 1) {
        return find_search_result_for_page_range(page, 0, last_index);
    }
    else {
        int index = find_search_result_for_page_range(page, 0, breakpoint);
        if (index != -1) return index;
        return find_search_result_for_page_range(page, breakpoint + 1, last_index);
    }
}

int PdfViewWidget::find_search_results_breakpoint() {
    if (search_results.size() > 0) {
        int begin_index = 0;
        int end_index = static_cast<int>(search_results.size()) - 1;
        return find_search_results_breakpoint_helper(begin_index, end_index);
    }
    else {
        return -1;
    }
}

int PdfViewWidget::find_search_result_for_page_range(int page, int range_begin, int range_end) {
    if (search_results.empty() || range_begin < 0 || range_end < 0) {
        return -1;
    }
    if (range_begin > range_end) {
        return find_search_result_for_page_range(page, range_end, range_begin);
    }
    const int max_index = static_cast<int>(search_results.size()) - 1;
    if (range_begin > max_index) {
        return -1;
    }
    if (range_end > max_index) {
        range_end = max_index;
    }

    int midpoint = (range_begin + range_end) / 2;
    if (midpoint == range_begin) {
        if (search_results[range_begin].page == page) {
            return range_begin;
        }
        if (search_results[range_end].page == page) {
            return range_end;
        }
        return -1;
    }
    else {
        if (search_results[midpoint].page >= page) {
            return find_search_result_for_page_range(page, range_begin, midpoint);
        }
        else {
            return find_search_result_for_page_range(page, midpoint, range_end);
        }
    }

}

int PdfViewWidget::find_search_results_breakpoint_helper(int begin_index, int end_index) {
    int midpoint = (begin_index + end_index) / 2;
    if (midpoint == begin_index) {
        if (search_results[end_index].page > search_results[begin_index].page) {
            return end_index;
        }
        else {
            return begin_index;
        }
    }
    else {
        if (search_results[midpoint].page >= search_results[begin_index].page) {
            return find_search_results_breakpoint_helper(midpoint, end_index);
        }
        else {
            return find_search_results_breakpoint_helper(begin_index, midpoint);
        }
    }
}

std::vector<DocumentRect> PdfViewWidget::get_highlight_word_rects() {
    return word_rects;
}

void PdfViewWidget::get_custom_color_transform_matrix(float matrix_data[16]) {
    if (!custom_color_matrix_valid ||
        cached_custom_contrast != CUSTOM_COLOR_CONTRAST ||
        cached_custom_bg[0] != CUSTOM_BACKGROUND_COLOR[0] ||
        cached_custom_bg[1] != CUSTOM_BACKGROUND_COLOR[1] ||
        cached_custom_bg[2] != CUSTOM_BACKGROUND_COLOR[2] ||
        cached_custom_fg[0] != CUSTOM_TEXT_COLOR[0] ||
        cached_custom_fg[1] != CUSTOM_TEXT_COLOR[1] ||
        cached_custom_fg[2] != CUSTOM_TEXT_COLOR[2]) {
        float inputs_inverse[16] = { 0, 1, 0, 0, -1, 1, -1, 1, 1, -1, 0, 0, 0, -1, 1, 0 };
        float outputs[16] = {
            CUSTOM_BACKGROUND_COLOR[0], CUSTOM_TEXT_COLOR[0], 1, 0,
            CUSTOM_BACKGROUND_COLOR[1], CUSTOM_TEXT_COLOR[1], CUSTOM_COLOR_CONTRAST * (1 - CUSTOM_BACKGROUND_COLOR[1]), CUSTOM_COLOR_CONTRAST * (1 - CUSTOM_BACKGROUND_COLOR[1]),
            CUSTOM_BACKGROUND_COLOR[2], CUSTOM_TEXT_COLOR[2], 0, 1,
            1, 1, 1, 1,
        };

        matmul<4, 4, 4>(outputs, inputs_inverse, cached_custom_color_matrix);
        cached_custom_bg[0] = CUSTOM_BACKGROUND_COLOR[0];
        cached_custom_bg[1] = CUSTOM_BACKGROUND_COLOR[1];
        cached_custom_bg[2] = CUSTOM_BACKGROUND_COLOR[2];
        cached_custom_fg[0] = CUSTOM_TEXT_COLOR[0];
        cached_custom_fg[1] = CUSTOM_TEXT_COLOR[1];
        cached_custom_fg[2] = CUSTOM_TEXT_COLOR[2];
        cached_custom_contrast = CUSTOM_COLOR_CONTRAST;
        custom_color_matrix_valid = true;
    }
    std::copy_n(cached_custom_color_matrix, 16, matrix_data);
}

void PdfViewWidget::get_background_color(float out_background[3]) {

    if (this->color_mode == ColorPalette::Normal) {
        out_background[0] = out_background[1] = out_background[2] = 1;
    }
    else if (this->color_mode == ColorPalette::Dark) {
        out_background[0] = out_background[1] = out_background[2] = 0;
    }
    else {
        out_background[0] = CUSTOM_BACKGROUND_COLOR[0];
        out_background[1] = CUSTOM_BACKGROUND_COLOR[1];
        out_background[2] = CUSTOM_BACKGROUND_COLOR[2];
    }
}

void PdfViewWidget::clear_all_selections() {
    cancel_search();
    document_view->selected_character_rects.clear();
}

void PdfViewWidget::set_underline(AbsoluteDocumentPos abspos) {
    underline = abspos;
}

void PdfViewWidget::clear_underline() {
    underline = {};
}

PdfViewWidget::ColorPalette PdfViewWidget::get_current_color_mode() {
    return color_mode;
}

std::map<int, std::vector<MarkedDataRect>> PdfViewWidget::get_marked_data_rect_map() {
    std::map<int, std::vector<MarkedDataRect>> res;
    for (auto mdr : marked_data_rects) {
        res[mdr.type].push_back(mdr);
    }
    return res;
}

void PdfViewWidget::bind_points(const std::vector<float>& points) {
    if (points.empty()) return;
    bindBuffer(Gpu::ArrayBuffer, scene_resources.line_points_buffer_object);
    bufferData(Gpu::ArrayBuffer, sizeof(points[0]) * points.size(), points.data(), Gpu::DynamicDraw);
    vertexAttribute(0, 2, Gpu::Float, false, 0, 0);
}

void PdfViewWidget::bind_default() {
    bindBuffer(Gpu::ArrayBuffer, scene_resources.vertex_buffer_object);
    vertexAttribute(0, 2, Gpu::Float, false, 0, 0);

    bindBuffer(Gpu::ArrayBuffer, scene_resources.uv_buffer_object);
    vertexAttribute(1, 2, Gpu::Float, false, 0, 0);
}

void PdfViewWidget::add_coordinates_for_window_point(DocumentView* dv, float window_x, float window_y, float r, int point_polygon_vertices, std::vector<float>& out_coordinates){
    if (width() <= 0 || height() <= 0) {
        return;
    }

    float thickness_x = dv->get_zoom_level() / width();
    float thickness_y = dv->get_zoom_level() / height();

    out_coordinates.push_back(window_x);
    out_coordinates.push_back(window_y);

    for (int i = 0; i <= point_polygon_vertices; i++) {
        out_coordinates.push_back(window_x + r * thickness_x * std::cos(2 * M_PI * i / point_polygon_vertices) / 2);
        out_coordinates.push_back(window_y + r * thickness_y * std::sin(2 * M_PI * i / point_polygon_vertices) / 2);
    }
}

template<typename T>
T lerp(T p1, T p2, float alpha) {
    float x = p1.x + alpha * (p2.x - p1.x);
    float y = p1.y + alpha * (p2.y - p1.y);
    return T{ x, y };
}

template<typename T>
T bezier_lerp(T p1, T p2, T p3, T p4, float alpha) {
    T q1 = lerp(p1, p2, alpha);
    T q2 = lerp(p2, p3, alpha);
    T q3 = lerp(p3, p4, alpha);

    T r1 = lerp(q1, q2, alpha);
    T r2 = lerp(q2, q3, alpha);
    return lerp(r1, r2, alpha);
}


FreehandDrawing smoothen_drawing(FreehandDrawing original) {
    if (original.points.size() < 3) {
        return original;
    }

    std::vector<Vec<float, 2>> velocities_at_points;
    velocities_at_points.reserve(original.points.size());

    velocities_at_points.push_back(original.points[1].pos - original.points[0].pos);

    for (int i = 1; i < original.points.size()-1; i++) {
        float alpha = 0.5f;
        velocities_at_points.push_back((original.points[i+1].pos - original.points[i - 1].pos) * alpha);
    }
    velocities_at_points.push_back(original.points[original.points.size()-1].pos - original.points[original.points.size()-2].pos);

    int N_POINTS = 4;
    FreehandDrawing smoothed_drawing;
    smoothed_drawing.creattion_time = original.creattion_time;
    smoothed_drawing.type = original.type;
    smoothed_drawing.alpha = original.alpha;
    smoothed_drawing.points.reserve((original.points.size()-1) * N_POINTS);

    for (int i = 0; i < original.points.size()-1; i++){
        generate_bezier_with_endpoints_and_velocity(
            original.points[i].pos,
            original.points[i + 1].pos,
            velocities_at_points[i],
            velocities_at_points[i + 1],
            N_POINTS,
            original.points[i].thickness,
            smoothed_drawing.points
        );
        /* for (auto p : bezier_curve) { */
        /*     smoothed_drawing.points.push_back(FreehandDrawingPoint{ AbsoluteDocumentPos{ p.x(), p.y() }, original.points[i].thickness}); */
        /* } */
    }
    return smoothed_drawing;

}

void PdfViewWidget::compile_drawings(DocumentView* dv, const std::vector<FreehandDrawing>& drawings) {
    if (scratchpad->cached_compiled_drawing_data) {
        bindBuffer(Gpu::ArrayBuffer, 0);
        bindVertexLayout(0);

        deleteBuffers(1, &scratchpad->cached_compiled_drawing_data->index_buffer);
        deleteBuffers(1, &scratchpad->cached_compiled_drawing_data->vertex_buffer);
        deleteBuffers(1, &scratchpad->cached_compiled_drawing_data->dots_index_buffer);
        deleteBuffers(1, &scratchpad->cached_compiled_drawing_data->dots_vertex_buffer);
        deleteBuffers(1, &scratchpad->cached_compiled_drawing_data->dots_uv_buffer);
        deleteBuffers(1, &scratchpad->cached_compiled_drawing_data->lines_type_index_buffer);
        deleteBuffers(1, &scratchpad->cached_compiled_drawing_data->dots_type_index_buffer);
        deleteVertexLayouts(1, &scratchpad->cached_compiled_drawing_data->vao);
        scratchpad->cached_compiled_drawing_data = {};
    }
    if (drawings.size() == 0) {
        scratchpad->on_compile();
        return;
    }


    //float thickness_x = dv->get_zoom_level() / width();
    //float thickness_y = dv->get_zoom_level() / height();

    float thickness_x = 0.5f;
    float thickness_y = 0.5f;

    std::vector<float> coordinates;
    std::vector<unsigned int> indices;
    std::vector<int> type_indices;
    /* std::vector<short> */ 

    std::vector<float> dot_coordinates;
    std::vector<unsigned int> dot_indices;
    std::vector<int> dot_type_indices;
    /* std::vector<short> */ 
    RenderHandle primitive_restart_index = 0xFFFFFFFF;

    int index = 0;
    int dot_index = 0;

    auto add_point_coords = [&](FreehandDrawingPoint p, char index) {
        dot_coordinates.push_back(p.pos.x - p.thickness / 2);
        dot_coordinates.push_back(p.pos.y - p.thickness / 2);
        dot_type_indices.push_back(index);
        dot_indices.push_back(dot_index++);

        dot_coordinates.push_back(p.pos.x - p.thickness / 2);
        dot_coordinates.push_back(p.pos.y + p.thickness / 2);
        dot_type_indices.push_back(index);
        dot_indices.push_back(dot_index++);

        dot_coordinates.push_back(p.pos.x + p.thickness / 2);
        dot_coordinates.push_back(p.pos.y - p.thickness / 2);
        dot_type_indices.push_back(index);
        dot_indices.push_back(dot_index++);

        dot_coordinates.push_back(p.pos.x + p.thickness / 2);
        dot_coordinates.push_back(p.pos.y + p.thickness / 2);
        dot_type_indices.push_back(index);
        dot_indices.push_back(dot_index++);

        dot_indices.push_back(0xFFFFFFFF);
    };

    for (auto drawing : drawings) {
        if (DEBUG_SMOOTH_FREEHAND_DRAWINGS) {
            drawing = smoothen_drawing(drawing);
        }

        if (drawing.points.size() <= 0) {
            continue;
        }
        const int type_idx = drawing.type - 'a';
        if (type_idx < 0 || type_idx >= 26) {
            continue;
        }
        if (!visible_drawing_mask[type_idx]) {
            continue;
        }
        if (drawing.points.size() == 1) {
            add_point_coords(drawing.points[0], type_idx);

            continue;

        }

        float first_line_x = (drawing.points[1].pos.x - drawing.points[0].pos.x) * width();
        float first_line_y = (drawing.points[1].pos.y - drawing.points[0].pos.y) * height();
        float first_line_size = sqrt(first_line_x * first_line_x + first_line_y * first_line_y);
        if (first_line_size > 1e-6f) {
            first_line_x = first_line_x / first_line_size;
            first_line_y = first_line_y / first_line_size;
        }
        else {
            first_line_x = 1.0f;
            first_line_y = 0.0f;
        }

        float first_ortho_x = -first_line_y * thickness_x * drawing.points[0].thickness;
        float first_ortho_y = first_line_x * thickness_y * drawing.points[0].thickness;


        coordinates.push_back(drawing.points[0].pos.x - first_ortho_x);
        coordinates.push_back(drawing.points[0].pos.y - first_ortho_y);
        type_indices.push_back(drawing.type - 'a');
        indices.push_back(index++);
        coordinates.push_back(drawing.points[0].pos.x + first_ortho_x);
        coordinates.push_back(drawing.points[0].pos.y + first_ortho_y);
        type_indices.push_back(drawing.type - 'a');
        indices.push_back(index++);

        float prev_line_x = first_line_x;
        float prev_line_y = first_line_y;

        add_point_coords(drawing.points[0], drawing.type - 'a');
        add_point_coords(drawing.points.back(), drawing.type - 'a');
        for (int line_index = 0; line_index < drawing.points.size() - 1; line_index++) {
            float line_direction_x = (drawing.points[line_index + 1].pos.x - drawing.points[line_index].pos.x);
            float line_direction_y = (drawing.points[line_index + 1].pos.y - drawing.points[line_index].pos.y);
            float line_size = sqrt(line_direction_x * line_direction_x + line_direction_y * line_direction_y);
            if (line_size > 1e-6f) {
                line_direction_x = line_direction_x / line_size;
                line_direction_y = line_direction_y / line_size;
            }
            else {
                line_direction_x = prev_line_x;
                line_direction_y = prev_line_y;
            }

            float ortho_x1 = -line_direction_y * thickness_x * drawing.points[line_index].thickness;
            float ortho_y1 = line_direction_x * thickness_y * drawing.points[line_index].thickness;

            float ortho_x2 = -line_direction_y * thickness_x * drawing.points[line_index + 1].thickness;
            float ortho_y2 = line_direction_x * thickness_y * drawing.points[line_index + 1].thickness;

            coordinates.push_back(drawing.points[line_index].pos.x - ortho_x1);
            coordinates.push_back(drawing.points[line_index].pos.y - ortho_y1);
            type_indices.push_back(drawing.type - 'a');
            indices.push_back(index++);

            coordinates.push_back(drawing.points[line_index].pos.x + ortho_x1);
            coordinates.push_back(drawing.points[line_index].pos.y + ortho_y1);
            type_indices.push_back(drawing.type - 'a');
            indices.push_back(index++);

            coordinates.push_back(drawing.points[line_index + 1].pos.x - ortho_x1);
            coordinates.push_back(drawing.points[line_index + 1].pos.y - ortho_y1);
            type_indices.push_back(drawing.type - 'a');
            indices.push_back(index++);

            coordinates.push_back(drawing.points[line_index + 1].pos.x + ortho_x2);
            coordinates.push_back(drawing.points[line_index + 1].pos.y + ortho_y2);
            type_indices.push_back(drawing.type - 'a');
            indices.push_back(index++);

        }
        indices.push_back(primitive_restart_index);

        //std::vector<int> indices;

        //bind_points(coordinates);
        //drawArrays(Gpu::TriangleStrip, 0, coordinates.size() / 2);
    }
    scratchpad->cached_compiled_drawing_data = compile_drawings_into_vertex_and_index_buffers(
        coordinates,
        indices,
        type_indices,
        dot_coordinates,
        dot_indices,
        dot_type_indices);
    scratchpad->on_compile();
}

//void PdfViewWidget::compile_drawings_into_vertex_and_index_buffers(std::vector<float>& line_coordinates) {

CompiledDrawingData PdfViewWidget::compile_drawings_into_vertex_and_index_buffers(const std::vector<float>& line_coordinates,
    const std::vector<unsigned int>& indices,
    const std::vector<int>& line_type_indices,
    const std::vector<float>& dot_coordinates,
    const std::vector<unsigned int>& dot_indices,
    const std::vector<int>& dot_type_indices){
    //std::vector<unsigned int> indices;
    //int num_rectangles = line_coordinates.size() / 

    std::vector<float> dot_uv_coordinates;
    dot_uv_coordinates.reserve(dot_coordinates.size());
    float uv_map[4 * 2] = { 0.0f, 0.0f,
                            1.0f, 0.0f,
                            0.0f, 1.0f,
                            1.0f, 1.0f
    };

    for (int i = 0; i < dot_coordinates.size(); i++) {
        dot_uv_coordinates.push_back(uv_map[i % 8]);
    }

    RenderHandle compiled_drawing_vao;
    createVertexLayouts(1, &compiled_drawing_vao);
    RenderHandle compiled_vertex_array,
        compiled_index_array,
        dots_vertex_buffer,
        dots_index_buffer,
        dots_uv_buffer,
        lines_type_index_buffer,
        dots_type_index_buffer;

    createBuffers(1, &compiled_vertex_array);
    createBuffers(1, &compiled_index_array);
    createBuffers(1, &dots_vertex_buffer);
    createBuffers(1, &dots_index_buffer);
    createBuffers(1, &dots_uv_buffer);
    createBuffers(1, &lines_type_index_buffer);
    createBuffers(1, &dots_type_index_buffer);

    bindVertexLayout(compiled_drawing_vao);

    bindBuffer(Gpu::ArrayBuffer, compiled_vertex_array);
    bufferData(Gpu::ArrayBuffer, line_coordinates.size() * sizeof(float), line_coordinates.data(), Gpu::StaticDraw);


    //vertexAttribute(0, 2, Gpu::Float, false, 2 * sizeof(float), (void*)0);
    //enableAttribute(0);

    bindBuffer(Gpu::ArrayBuffer, lines_type_index_buffer);
    bufferData(Gpu::ArrayBuffer, line_type_indices.size() * sizeof(int), line_type_indices.data(), Gpu::StaticDraw);

    //vertexAttribute(1, 1, Gpu::Int, false, 2 * sizeof(float), (void*)0);
    //enableAttribute(1);

    bindBuffer(Gpu::ArrayBuffer, dots_vertex_buffer);
    bufferData(Gpu::ArrayBuffer, dot_coordinates.size() * sizeof(float), dot_coordinates.data(), Gpu::StaticDraw);

    bindBuffer(Gpu::ArrayBuffer, dots_uv_buffer);
    bufferData(Gpu::ArrayBuffer, dot_uv_coordinates.size() * sizeof(float), dot_uv_coordinates.data(), Gpu::StaticDraw);

    bindBuffer(Gpu::ArrayBuffer, dots_type_index_buffer);
    bufferData(Gpu::ArrayBuffer, dot_type_indices.size() * sizeof(int), dot_type_indices.data(), Gpu::StaticDraw);

    bindBuffer(Gpu::ElementBuffer, compiled_index_array);
    bufferData(Gpu::ElementBuffer, indices.size() * sizeof(unsigned int), indices.data(), Gpu::StaticDraw);

    bindBuffer(Gpu::ElementBuffer, dots_index_buffer);
    bufferData(Gpu::ElementBuffer, dot_indices.size() * sizeof(unsigned int), dot_indices.data(), Gpu::StaticDraw);

    CompiledDrawingData res;
    res.vao = compiled_drawing_vao;
    res.vertex_buffer = compiled_vertex_array;
    res.index_buffer = compiled_index_array;
    res.dots_vertex_buffer = dots_vertex_buffer;
    res.dots_index_buffer = dots_index_buffer;
    res.dots_uv_buffer = dots_uv_buffer;
    res.lines_type_index_buffer = lines_type_index_buffer;
    res.dots_type_index_buffer = dots_type_index_buffer;
    res.n_elements = indices.size();
    res.n_dot_elements = dot_indices.size();
    return res;

}

void PdfViewWidget::render_compiled_drawings() {
    if (!scratchpad->cached_compiled_drawing_data.has_value() ||
        scratchpad->get_view_width() <= 0 ||
        scratchpad->get_view_height() <= 0) {
        return;
    }

    float mode_highlight_colors[26 * 3];
    for (int i = 0; i < 26; i++) {
        auto res = cc3(&HIGHLIGHT_COLORS[3 * i]);
        mode_highlight_colors[i * 3 + 0] = res[0];
        mode_highlight_colors[i * 3 + 1] = res[1];
        mode_highlight_colors[i * 3 + 2] = res[2];
    }

    float scale[] = {
        2 * scratchpad->get_zoom_level() / scratchpad->get_view_width(),
        2 * scratchpad->get_zoom_level() / scratchpad->get_view_height()
    };
    float offset[] = { scratchpad->get_offset_x() * scale[0], scratchpad->get_offset_y() * scale[1] };

    bindVertexLayout(scratchpad->cached_compiled_drawing_data->vao);

    if (scratchpad->cached_compiled_drawing_data->n_elements > 0) {
        bindBuffer(Gpu::ArrayBuffer, scratchpad->cached_compiled_drawing_data->vertex_buffer);
        vertexAttribute(0, 2, Gpu::Float, false, 0, 0);
        enableAttribute(0);

        bindBuffer(Gpu::ArrayBuffer, scratchpad->cached_compiled_drawing_data->lines_type_index_buffer);
        integerVertexAttribute(1, 1, Gpu::Int, 0, 0);
        enableAttribute(1);

        bindBuffer(Gpu::ElementBuffer, scratchpad->cached_compiled_drawing_data->index_buffer);

        useProgram(scene_resources.compiled_drawing_program);
        uniform2fv(scene_resources.compiled_drawing_offset_uniform_location, 1, offset);
        uniform2fv(scene_resources.compiled_drawing_scale_uniform_location, 1, scale);
        uniform3fv(scene_resources.compiled_drawing_colors_uniform_location, 26, mode_highlight_colors);
        enable(Gpu::PrimitiveRestart);
        drawElements(Gpu::TriangleStrip, scratchpad->cached_compiled_drawing_data->n_elements, Gpu::UnsignedInt, 0);
    }

    if (scratchpad->cached_compiled_drawing_data->n_dot_elements > 0) {
        bindBuffer(Gpu::ArrayBuffer, scratchpad->cached_compiled_drawing_data->dots_vertex_buffer);
        vertexAttribute(0, 2, Gpu::Float, false, 0, 0);
        enableAttribute(0);

        bindBuffer(Gpu::ArrayBuffer, scratchpad->cached_compiled_drawing_data->dots_uv_buffer);
        vertexAttribute(1, 2, Gpu::Float, false, 0, 0);
        enableAttribute(1);

        bindBuffer(Gpu::ArrayBuffer, scratchpad->cached_compiled_drawing_data->dots_type_index_buffer);
        integerVertexAttribute(2, 1, Gpu::Int, 0, 0);
        enableAttribute(2);

        bindBuffer(Gpu::ElementBuffer, scratchpad->cached_compiled_drawing_data->dots_index_buffer);

        useProgram(scene_resources.compiled_dots_program);
        uniform2fv(scene_resources.compiled_dot_offset_uniform_location, 1, offset);
        uniform2fv(scene_resources.compiled_dot_scale_uniform_location, 1, scale);
        uniform3fv(scene_resources.compiled_dot_color_uniform_location, 26, mode_highlight_colors);

        enable(Gpu::Blend);
        drawElements(Gpu::TriangleStrip, scratchpad->cached_compiled_drawing_data->n_dot_elements, Gpu::UnsignedInt, 0);
        disable(Gpu::Blend);
    }
}

void PdfViewWidget::render_drawings(DocumentView* dv, const std::vector<FreehandDrawing>& drawings, bool highlighted) {

    if (drawings.empty() || !dv || width() <= 0 || height() <= 0) return;

    enable(Gpu::Blend);
    blendFuncSeparate(Gpu::SrcAlpha, Gpu::OneMinusSrcAlpha, Gpu::One, Gpu::One);
    enable(Gpu::DepthTest);
    clear(Gpu::DepthBuffer);

    const int N_POINT_VERTICES = 10;
    const float widget_w = static_cast<float>(width());
    const float widget_h = static_cast<float>(height());
    const float thickness_x = dv->get_zoom_level() / widget_w;
    const float thickness_y = dv->get_zoom_level() / widget_h;
    const float max_thickness_scale = std::max(thickness_x, thickness_y);

    bool cached_color_valid[26] = {};
    float cached_colors[26][3] = {};

    for (int i = static_cast<int>(drawings.size()) - 1; i >= 0; i--) {
        const auto& drawing_ref = drawings[i];
        FreehandDrawing smoothed_drawing;
        const FreehandDrawing& drawing = DEBUG_SMOOTH_FREEHAND_DRAWINGS ? (smoothed_drawing = smoothen_drawing(drawing_ref)) : drawing_ref;

        if (drawing.points.empty()) {
            continue;
        }
        const int type_idx = drawing.type - 'a';
        if (type_idx < 0 || type_idx >= 26) {
            continue;
        }
        if (!visible_drawing_mask[type_idx]) {
            continue;
        }

        float current_drawing_color[4];
        if (highlighted) {
            current_drawing_color[0] = 1.0f;
            current_drawing_color[1] = 1.0f;
            current_drawing_color[2] = 0.0f;
        }
        else {
            if (!cached_color_valid[type_idx]) {
                get_color_for_current_mode(&HIGHLIGHT_COLORS[type_idx * 3], cached_colors[type_idx]);
                cached_color_valid[type_idx] = true;
            }
            current_drawing_color[0] = cached_colors[type_idx][0];
            current_drawing_color[1] = cached_colors[type_idx][1];
            current_drawing_color[2] = cached_colors[type_idx][2];
        }
        current_drawing_color[3] = drawing.alpha;

        if (drawing.points.size() == 1) {
            float thickness = drawing.points[0].thickness;
            NormalizedWindowPos window_pos = dv->absolute_to_window_pos({ drawing.points[0].pos.x, drawing.points[0].pos.y });
            const float radius_x = thickness * thickness_x;
            const float radius_y = thickness * thickness_y;
            if (window_pos.x + radius_x < -1.0f || window_pos.x - radius_x > 1.0f ||
                window_pos.y + radius_y < -1.0f || window_pos.y - radius_y > 1.0f) {
                continue;
            }
            scratch_drawing_coordinates.clear();
            add_coordinates_for_window_point(dv, window_pos.x, window_pos.y, thickness * 2, N_POINT_VERTICES, scratch_drawing_coordinates);

            bind_points(scratch_drawing_coordinates);
            uniform4fv(scene_resources.freehand_line_color_uniform_location, 1, current_drawing_color);
            drawArrays(Gpu::TriangleFan, 0, static_cast<int>(scratch_drawing_coordinates.size() / 2));
            continue;
        }

        if (DEBUG_DISPLAY_FREEHAND_POINTS) {
            float thickness = drawing.points[0].thickness;
            for (const auto& point : drawing.points) {
                scratch_drawing_coordinates.clear();
                NormalizedWindowPos window_pos = dv->absolute_to_window_pos({ point.pos.x, point.pos.y });
                add_coordinates_for_window_point(dv, window_pos.x, window_pos.y, thickness * 2, N_POINT_VERTICES, scratch_drawing_coordinates);

                bind_points(scratch_drawing_coordinates);
                uniform4fv(scene_resources.freehand_line_color_uniform_location, 1, current_drawing_color);
                drawArrays(Gpu::TriangleFan, 0, static_cast<int>(scratch_drawing_coordinates.size() / 2));
            }
            continue;
        }

        const float highlight_factor = highlighted ? 3.0f : 1.0f;

        scratch_drawing_window_positions.clear();
        scratch_drawing_window_positions.reserve(drawing.points.size());

        float min_wx = std::numeric_limits<float>::max();
        float max_wx = -std::numeric_limits<float>::max();
        float min_wy = std::numeric_limits<float>::max();
        float max_wy = -std::numeric_limits<float>::max();
        float max_thickness = 0.0f;

        for (const auto& p : drawing.points) {
            NormalizedWindowPos window_pos = dv->absolute_to_window_pos({ p.pos.x, p.pos.y });
            scratch_drawing_window_positions.push_back(window_pos);
            min_wx = std::min(min_wx, window_pos.x);
            max_wx = std::max(max_wx, window_pos.x);
            min_wy = std::min(min_wy, window_pos.y);
            max_wy = std::max(max_wy, window_pos.y);
            max_thickness = std::max(max_thickness, std::abs(p.thickness));
        }

        const float margin = max_thickness * max_thickness_scale * highlight_factor;
        if (max_wx + margin < -1.0f || min_wx - margin > 1.0f ||
            max_wy + margin < -1.0f || min_wy - margin > 1.0f) {
            continue;
        }

        uniform4fv(scene_resources.freehand_line_color_uniform_location, 1, current_drawing_color);

        const auto& window_positions = scratch_drawing_window_positions;
        auto& coordinates = scratch_drawing_coordinates;
        auto& begin_point_coordinates = scratch_drawing_begin_point_coords;
        auto& end_point_coordinates = scratch_drawing_end_point_coords;
        coordinates.clear();
        coordinates.reserve((drawing.points.size() - 1) * 8 + 4);
        begin_point_coordinates.clear();
        end_point_coordinates.clear();

        float first_line_x = (window_positions[1].x - window_positions[0].x) * widget_w;
        float first_line_y = (window_positions[1].y - window_positions[0].y) * widget_h;
        float first_line_size = std::sqrt(first_line_x * first_line_x + first_line_y * first_line_y);
        if (first_line_size > 1e-6f) {
            first_line_x /= first_line_size;
            first_line_y /= first_line_size;
        }
        else {
            first_line_x = 1.0f;
            first_line_y = 0.0f;
        }

        float first_ortho_x = -first_line_y * thickness_x * drawing.points[0].thickness * highlight_factor;
        float first_ortho_y = first_line_x * thickness_y * drawing.points[0].thickness * highlight_factor;

        coordinates.push_back(window_positions[0].x - first_ortho_x);
        coordinates.push_back(window_positions[0].y - first_ortho_y);
        coordinates.push_back(window_positions[0].x + first_ortho_x);
        coordinates.push_back(window_positions[0].y + first_ortho_y);
        add_coordinates_for_window_point(dv, window_positions[0].x, window_positions[0].y, drawing.points[0].thickness * 2, N_POINT_VERTICES, begin_point_coordinates);
        float prev_line_x = first_line_x;
        float prev_line_y = first_line_y;

        const size_t num_segments = drawing.points.size() - 1;
        for (size_t line_index = 0; line_index < num_segments; line_index++) {
            float line_direction_x = (window_positions[line_index + 1].x - window_positions[line_index].x) * widget_w;
            float line_direction_y = (window_positions[line_index + 1].y - window_positions[line_index].y) * widget_h;
            float line_size = std::sqrt(line_direction_x * line_direction_x + line_direction_y * line_direction_y);
            if (line_size > 1e-6f) {
                line_direction_x /= line_size;
                line_direction_y /= line_size;
            }
            else {
                line_direction_x = prev_line_x;
                line_direction_y = prev_line_y;
            }

            float ortho_x1 = -line_direction_y * thickness_x * drawing.points[line_index].thickness * highlight_factor;
            float ortho_y1 = line_direction_x * thickness_y * drawing.points[line_index].thickness * highlight_factor;

            float ortho_x2 = -line_direction_y * thickness_x * drawing.points[line_index + 1].thickness * highlight_factor;
            float ortho_y2 = line_direction_x * thickness_y * drawing.points[line_index + 1].thickness * highlight_factor;

            coordinates.push_back(window_positions[line_index].x - ortho_x1);
            coordinates.push_back(window_positions[line_index].y - ortho_y1);
            coordinates.push_back(window_positions[line_index].x + ortho_x1);
            coordinates.push_back(window_positions[line_index].y + ortho_y1);

            coordinates.push_back(window_positions[line_index + 1].x - ortho_x1);
            coordinates.push_back(window_positions[line_index + 1].y - ortho_y1);
            coordinates.push_back(window_positions[line_index + 1].x + ortho_x2);
            coordinates.push_back(window_positions[line_index + 1].y + ortho_y2);
        }

        add_coordinates_for_window_point(dv,
            window_positions[drawing.points.size() - 1].x,
            window_positions[drawing.points.size() - 1].y,
            drawing.points[drawing.points.size() - 1].thickness * 2 * highlight_factor,
            N_POINT_VERTICES,
            end_point_coordinates
        );

        //draw the lines
        bind_points(coordinates);
        drawArrays(Gpu::TriangleStrip, 0, static_cast<int>(coordinates.size() / 2));

        // draw a point at the start and end of drawing
        bind_points(begin_point_coordinates);
        drawArrays(Gpu::TriangleFan, 0, static_cast<int>(begin_point_coordinates.size() / 2));
        bind_points(end_point_coordinates);
        drawArrays(Gpu::TriangleFan, 0, static_cast<int>(end_point_coordinates.size() / 2));
    }
    disable(Gpu::DepthTest);
    disable(Gpu::Blend);
}


bool PdfViewWidget::is_normalized_y_in_window(float y) {
    return (y >= -1) && (y <= 1);
}

bool PdfViewWidget::is_normalized_y_range_in_window(float y0, float y1) {
    return range_intersects(y0, y1, -1.0f, 1.0f);
}

void PdfViewWidget::render_portal_rect(AbsoluteRect portal_rect, bool is_pending) {
    if (!document_view || document_view->get_view_width() <= 0 || document_view->get_view_height() <= 0) {
        return;
    }
    NormalizedWindowRect window_rect = portal_rect.to_window_normalized(document_view);

    if (rects_intersect(window_rect, NormalizedWindowRect({ -1.0f, -1.0f, 1.0f, 1.0f }))) {
        fz_irect portal_window_rect = document_view->normalized_to_window_rect(window_rect);
        QRect window_qrect = QRect(portal_window_rect.x0, portal_window_rect.y0, fz_irect_width(portal_window_rect), fz_irect_height(portal_window_rect));

        if (is_pending) {
            hourglass_icon.paint(overlayPainter(), window_qrect);
        }
        else {
            render_ui_icon_for_current_color_mode(portal_icon, portal_icon_white, window_qrect);
        }
    }
}

void PdfViewWidget::set_pending_download_portals(std::vector<AbsoluteRect>&& portal_rects){
    pending_download_portals = std::move(portal_rects);
}

bool PdfViewWidget::should_show_synxtex_highlights() {
    if (synctex_highlights.size() > 0) {
        if ((HIDE_SYNCTEX_HIGHLIGHT_TIMEOUT < 0) || (synctex_highlight_time.msecsTo(QTime::currentTime()) < (HIDE_SYNCTEX_HIGHLIGHT_TIMEOUT * 1000.0f))) {
            return true;
        }
    }
    return false;

}

bool PdfViewWidget::has_synctex_timed_out() {
    if (synctex_highlights.size() > 0 && (!should_show_synxtex_highlights())) {
        synctex_highlights.clear();
        return true;
    }
    return false;
}

struct UIRectDescriptor {
    UIRect* ui_rect;
    std::wstring* tap_command;
    std::wstring* hold_command;
    std::string name;
};

std::vector<std::pair<QRect, QString>> PdfViewWidget::get_hint_rect_and_texts() {
    std::vector<std::pair< QRect, QString>> res;

    std::vector<UIRectDescriptor> rect_descriptors;

    if (screen() && screen()->orientation() == Qt::PortraitOrientation) {
        rect_descriptors = {
            UIRectDescriptor {&PORTRAIT_BACK_UI_RECT, &BACK_RECT_TAP_COMMAND, &BACK_RECT_HOLD_COMMAND, "back"},
            UIRectDescriptor {&PORTRAIT_FORWARD_UI_RECT, &FORWARD_RECT_TAP_COMMAND, &FORWARD_RECT_HOLD_COMMAND, "forward"},
            UIRectDescriptor {&PORTRAIT_VISUAL_MARK_PREV, &VISUAL_MARK_PREV_TAP_COMMAND, &VISUAL_MARK_PREV_HOLD_COMMAND, "move_ruler_prev"},
            UIRectDescriptor {&PORTRAIT_VISUAL_MARK_NEXT, &VISUAL_MARK_NEXT_TAP_COMMAND, &VISUAL_MARK_NEXT_HOLD_COMMAND, "move_ruler_next"},
            UIRectDescriptor {&PORTRAIT_MIDDLE_LEFT_UI_RECT, &MIDDLE_LEFT_RECT_TAP_COMMAND, &MIDDLE_LEFT_RECT_HOLD_COMMAND, "middle_left"},
            UIRectDescriptor {&PORTRAIT_MIDDLE_RIGHT_UI_RECT, &MIDDLE_RIGHT_RECT_TAP_COMMAND, &MIDDLE_RIGHT_RECT_HOLD_COMMAND, "middle_right"},
            UIRectDescriptor {&PORTRAIT_EDIT_PORTAL_UI_RECT, &TOP_CENTER_TAP_COMMAND, &TOP_CENTER_HOLD_COMMAND, "edit_portal"},
        };
    }
    else {
        rect_descriptors = {
            UIRectDescriptor {&LANDSCAPE_BACK_UI_RECT, &BACK_RECT_TAP_COMMAND, &BACK_RECT_HOLD_COMMAND, "back"},
            UIRectDescriptor {&LANDSCAPE_FORWARD_UI_RECT, &FORWARD_RECT_TAP_COMMAND, &FORWARD_RECT_HOLD_COMMAND, "forward"},
            UIRectDescriptor {&LANDSCAPE_VISUAL_MARK_PREV, &VISUAL_MARK_PREV_TAP_COMMAND, &VISUAL_MARK_PREV_HOLD_COMMAND, "move_ruler_prev"},
            UIRectDescriptor {&LANDSCAPE_VISUAL_MARK_NEXT, &VISUAL_MARK_NEXT_TAP_COMMAND, &VISUAL_MARK_NEXT_HOLD_COMMAND, "move_ruler_next"},
            UIRectDescriptor {&LANDSCAPE_MIDDLE_LEFT_UI_RECT, &MIDDLE_LEFT_RECT_TAP_COMMAND, &MIDDLE_LEFT_RECT_HOLD_COMMAND, "middle_left"},
            UIRectDescriptor {&LANDSCAPE_MIDDLE_RIGHT_UI_RECT, &MIDDLE_RIGHT_RECT_TAP_COMMAND, &MIDDLE_RIGHT_RECT_HOLD_COMMAND, "middle_right"},
            UIRectDescriptor {&LANDSCAPE_EDIT_PORTAL_UI_RECT, &TOP_CENTER_TAP_COMMAND, &TOP_CENTER_HOLD_COMMAND, "edit_portal"},
        };
    }

    for (auto desc : rect_descriptors) {
        bool is_visual = QString::fromStdString(desc.name).startsWith("move_ruler");

        if (is_visual || (desc.ui_rect->enabled && ((desc.hold_command->size() > 0) || (desc.tap_command->size() > 0)))) {
            QString str = "";
            if (desc.tap_command->size() > 0) {
                str += "tap: " + QString::fromStdWString(*desc.tap_command);
            }
            if (desc.hold_command->size() > 0) {
                if (str.size() > 0) str += "\n";
                str += "hold: " + QString::fromStdWString(*desc.hold_command);
            }
            if (is_visual) {
                if (str.size() > 0) str += "\n";
                str += "visual: " + QString::fromStdString(desc.name);
            }
            res.push_back(std::make_pair(desc.ui_rect->to_window(width(), height()), str));
        }
    }
    return res;
} 

void PdfViewWidget::show_rect_hints() {
    should_show_rect_hints = true;
}

void PdfViewWidget::hide_rect_hints() {
    should_show_rect_hints = false;
}

bool PdfViewWidget::is_showing_rect_hints() {
    return should_show_rect_hints;
}

void PdfViewWidget::get_color_for_current_mode(const float* input_color, float* output_color) {
    if (!ADJUST_ANNOTATION_COLORS_FOR_DARK_MODE) {
        output_color[0] = input_color[0];
        output_color[1] = input_color[1];
        output_color[2] = input_color[2];
        return;
    }

    if (color_mode == ColorPalette::Dark) {
        float inverted_color[3];
        inverted_color[0] = (0.5f - input_color[0]) * DARK_MODE_CONTRAST + 0.5f;
        inverted_color[1] = (0.5f - input_color[1]) * DARK_MODE_CONTRAST + 0.5f;
        inverted_color[2] = (0.5f - input_color[2]) * DARK_MODE_CONTRAST + 0.5f;
        float hsv_color[3];
        rgb2hsv(inverted_color, hsv_color);
        float new_hue = fmod(hsv_color[0] + 0.5f, 1.0f);
        hsv_color[0] = new_hue;
        hsv2rgb(hsv_color, output_color);
    }
    else if (color_mode == ColorPalette::Custom) {
        float transform_matrix[16];
        float input_vector[4];
        float output_vector[4];
        input_vector[0] = input_color[0];
        input_vector[1] = input_color[1];
        input_vector[2] = input_color[2];
        input_vector[3] = 1.0f;

        get_custom_color_transform_matrix(transform_matrix);
        matmul<4, 4, 1>(transform_matrix, input_vector, output_vector);
        output_color[0] = fz_clamp(output_vector[0], 0, 1);
        output_color[1] = fz_clamp(output_vector[1], 0, 1);
        output_color[2] = fz_clamp(output_vector[2], 0, 1);
        return;
    }
    else {
        output_color[0] = input_color[0];
        output_color[1] = input_color[1];
        output_color[2] = input_color[2];
    }
}

std::array<float, 3> PdfViewWidget::cc3(const float* input_color) {
    std::array<float, 3> result;
    get_color_for_current_mode(input_color, &result[0]);
    return result;
}

std::array<float, 4> PdfViewWidget::cc4(const float* input_color) {
    std::array<float, 4> result;
    get_color_for_current_mode(input_color, &result[0]);
    result[3] = input_color[3];
    return result;
}

QColor PdfViewWidget::qcc3(const float* input_color) {
    std::array<float, 3> result;
    get_color_for_current_mode(input_color, &result[0]);
    return convert_float3_to_qcolor(&result[0]);
}

QColor PdfViewWidget::qcc4(const float* input_color) {
    std::array<float, 4> result;
    get_color_for_current_mode(input_color, &result[0]);
    return convert_float4_to_qcolor(&result[0]);
}

void PdfViewWidget::render_ui_icon_for_current_color_mode(const QIcon& icon_black, const QIcon& icon_white, QRect window_qrect, bool is_highlighted){

    float visible_annotation_icon_color[3] = {1, 1, 1};
    float mode_color[3] = {0};
    if (!is_highlighted) {
        get_color_for_current_mode(visible_annotation_icon_color, mode_color);
    }
    else {
        float visible_annotation_highlight_color[3] = {1, 1, 0};
        get_color_for_current_mode(visible_annotation_highlight_color, mode_color);
    }
    int num_adjust_pixels = static_cast<int>(window_qrect.width() * 0.065f);

    QPainter* painter = overlayPainter();
    painter->fillRect(window_qrect.adjusted(num_adjust_pixels, num_adjust_pixels, -num_adjust_pixels, -num_adjust_pixels), convert_float3_to_qcolor(mode_color));

    if (is_bright(mode_color)){
        icon_black.paint(painter, window_qrect);
    }
    else{
        icon_white.paint(painter, window_qrect);
    }
}

void PdfViewWidget::render_text_highlights(){

    std::array<float, 3> text_highlight_color = cc3(DEFAULT_TEXT_HIGHLIGHT_COLOR);
    uniform3fv(scene_resources.highlight_color_uniform_location, 1, &text_highlight_color[0]);
    uniform1f(scene_resources.highlight_opacity_uniform_location, 0.3f);
    std::vector<AbsoluteRect> bounding_rects;
    merge_selected_character_rects(*document_view->get_selected_character_rects(), bounding_rects);

    for (auto rect : bounding_rects) {
        if (INVERT_SELECTED_TEXT) {
            render_highlight_absolute(scene_resources.highlight_program, rect, HRF_FILL | HRF_INVERTED);
        }
        else {
            render_highlight_absolute(scene_resources.highlight_program, rect, HRF_FILL | HRF_BORDER);
        }
    }
}

void PdfViewWidget::render_highlight_annotations(){
    if (document_view->get_document()->can_use_highlights()) {
        const std::vector<Highlight>& highlights = document_view->get_document()->get_highlights();
        std::vector<int> visible_highlight_indices = document_view->get_visible_highlight_indices();
        if (visible_highlight_indices.empty()) return;

        uniform1f(scene_resources.highlight_opacity_uniform_location, 0.3f);
        bool has_last_type = false;
        char last_type = 0;

        for (size_t ind = 0; ind < visible_highlight_indices.size(); ind++) {
            int i = visible_highlight_indices[ind];
            if (i < 0 || static_cast<size_t>(i) >= highlights.size()) continue;
            const Highlight& hl = highlights[i];
            if (hl.highlight_rects.empty()) continue;

            if (!has_last_type || hl.type != last_type) {
                std::array<float, 3> adjusted_highlight_color;
                get_color_for_current_mode(get_highlight_type_color(hl.type), &adjusted_highlight_color[0]);
                uniform3fv(scene_resources.highlight_color_uniform_location, 1, &adjusted_highlight_color[0]);
                last_type = hl.type;
                has_last_type = true;
            }

            int flags = 0;
            if (std::isupper(static_cast<unsigned char>(hl.type))) {
                flags |= HRF_UNDERLINE;
            }
            if (hl.type == '_') {
                flags |= HRF_STRIKE;
            }
            if (flags == 0) {
                flags |= HRF_FILL;
                if (i == selected_highlight_index) {
                    flags |= HRF_BORDER;
                }
            }

            for (size_t j = 0; j < hl.highlight_rects.size(); j++) {
                render_highlight_absolute(scene_resources.highlight_program,
                        hl.highlight_rects[j],
                        flags);
            }
        }
    }
}

bool PdfViewWidget::on_vertical_scroll(){

    // returns true if the scroll even caused some change
    // in this widget
    bool res = false;

    if (should_highlight_words){
        should_highlight_words = false;
        res = true;
    }
    if (should_highlight_links && !SHOULD_HIGHLIGHT_LINKS){
        should_highlight_links = false;
        res = true;
    }
    return res;
}

void PdfViewWidget::set_overview_highlights(const std::vector<DocumentRect>& rects){
    overview_highlights = rects;
}

bool PdfViewWidget::needs_stencil_buffer() {
    return fastread_mode || selected_rectangle.has_value() || overview_page.has_value() || (PRESERVE_IMAGE_COLORS && color_mode != ColorPalette::Normal);
}

void PdfViewWidget::zoom_overview(float scale){
    if (overview_page){
        float new_zoom_level = overview_page->zoom_level * scale;
        float min_zoom_level = 1.0f;
        if (new_zoom_level < min_zoom_level) new_zoom_level = min_zoom_level;
        if (new_zoom_level > 6.0) new_zoom_level = 6.0;
        overview_page->zoom_level = new_zoom_level;
    }
}

void PdfViewWidget::zoom_in_overview(){
    zoom_overview(ZOOM_INC_FACTOR);
}

void PdfViewWidget::zoom_out_overview(){
    zoom_overview(1.0f / ZOOM_INC_FACTOR);
}

void PdfViewWidget::set_scratchpad(ScratchPad* pad) {
    scratchpad = pad;
}

ScratchPad* PdfViewWidget::get_scratchpad() {
    return scratchpad;
}

void PdfViewWidget::render_selected_rectangle() {

    if (selected_rectangle) {
        enable_stencil();

        write_to_stencil();
        float rectangle_color_[] = { 0.0f, 0.0f, 0.0f };
        auto rectangle_color = cc3(rectangle_color_);
        uniform3fv(scene_resources.highlight_color_uniform_location, 1, &rectangle_color[0]);
        uniform1f(scene_resources.highlight_opacity_uniform_location, 0.3f);
        if (!(selected_rectangle.value() == fz_empty_rect)) {
            render_highlight_absolute(scene_resources.highlight_program, selected_rectangle.value(), HRF_FILL | HRF_BORDER);
        }

        use_stencil_to_write(false);

        NormalizedWindowRect window_rect({ -1, -1, 1, 1 });
        render_highlight_window(scene_resources.highlight_program, window_rect, true);

        disable_stencil();
    }
}

bool PdfViewWidget::can_use_cached_scratchpad_framebuffer() {
    float current_offset_x = scratchpad->get_offset_x();
    float current_offset_y = scratchpad->get_offset_y();
    float current_zoom_level = scratchpad->get_zoom_level();
    if ((current_offset_x == last_cache_offset_x) && (current_offset_y == last_cache_offset_y) && (current_zoom_level == last_cache_zoom_level)){
        return true;
    }
    /* if (current_drawing.points.size() > 0 && cached_framebuffer.has_value()) { */
    /*     if (last_cache_num_drawings == scratchpad->drawings.size()) { */
    /*         return true; */
    /*     } */
    /* } */
    return false;
}

void PdfViewWidget::clear_background_color() {
    if (color_mode == ColorPalette::Dark) {
        clearColor(DARK_MODE_BACKGROUND_COLOR[0], DARK_MODE_BACKGROUND_COLOR[1], DARK_MODE_BACKGROUND_COLOR[2], 1.0f);
    }
    else if (color_mode == ColorPalette::Custom) {
        clearColor(CUSTOM_COLOR_MODE_EMPTY_BACKGROUND_COLOR[0], CUSTOM_COLOR_MODE_EMPTY_BACKGROUND_COLOR[1], CUSTOM_COLOR_MODE_EMPTY_BACKGROUND_COLOR[2], 1.0f);
    }
    else {
        clearColor(BACKGROUND_COLOR[0], BACKGROUND_COLOR[1], BACKGROUND_COLOR[2], 1.0f);
    }

    // for some reason clearing the stencil buffer tanks the performance on android 
    // so we only clear it if we absolutely need it
    if (needs_stencil_buffer()) {
        clear(Gpu::ColorBuffer | Gpu::StencilBuffer);
    }
    else {
        clear(Gpu::ColorBuffer);
    }
}

void PdfViewWidget::set_tag_prefix(std::wstring prefix) {
    tag_prefix = utf8_encode(prefix);
}

void PdfViewWidget::clear_tag_prefix() {
    tag_prefix = "";
}

void PdfViewWidget::set_selected_highlight_index(int index) {
    selected_highlight_index = index;
}

void PdfViewWidget::set_selected_bookmark_index(int index) {
    selected_bookmark_index = index;
}

void PdfViewWidget::set_highlighted_tags(std::vector<std::string> tags) {
    highlighted_tags = tags;
}
bool PdfViewWidget::is_tag_highlighted(const std::string& tag) {
    for (auto& htag : highlighted_tags) {
        if (tag == htag) return true;
    }
    return false;
}

void PdfViewWidget::set_pending_portal_position(std::optional<AbsoluteRect> rect) {
    pending_portal_rect = rect;
}
