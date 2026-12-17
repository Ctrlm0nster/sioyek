#include "pdf_renderer.h"
#include <iostream>
#include "utils.h"
#include <qdatetime.h>
#include <QThread>
#include <algorithm>
#include <pthread.h>

extern bool LINEAR_TEXTURE_FILTERING;
extern int NUM_V_SLICES;
extern int NUM_H_SLICES;
extern bool TOUCH_MODE;
//extern bool AUTO_EMBED_ANNOTATIONS;
extern bool CASE_SENSITIVE_SEARCH;
extern bool SMARTCASE_SEARCH;
extern float GAMMA;
extern float DARK_MODE_CONTRAST;
extern float CUSTOM_BACKGROUND_COLOR[3];
extern float CUSTOM_TEXT_COLOR[3];
extern float CUSTOM_COLOR_CONTRAST;
extern int MAX_PENDING_REQUESTS;
extern unsigned int CACHE_INVALID_MILIES;

PdfRenderer::PdfRenderer(int num_threads, fz_context* context_to_clone) : context_to_clone(context_to_clone),
pixmaps_to_drop(static_cast<size_t>(std::max(0, num_threads))),
thread_rendering_mutex(static_cast<size_t>(std::max(0, num_threads))),
thread_contexts(static_cast<size_t>(std::max(0, num_threads)) + 1, nullptr),
num_threads(std::max(0, num_threads))
{

    // this interval must be less than cache invalidation time
    garbage_collect_timer.setInterval(1000);

    for (int i = 0; i < this->num_threads; i++) {
        thread_busy_status.push_back(false);
    }
    QObject::connect(&garbage_collect_timer, &QTimer::timeout, [&]() {
        delete_old_pages();
        });
    QObject::connect(this, &PdfRenderer::render_advance, this, &PdfRenderer::update_gc_timer_state, Qt::QueuedConnection);
}

fz_context* PdfRenderer::init_context() {
    return fz_clone_context(context_to_clone);
}


void PdfRenderer::start_threads() {

    for (int i = 0; i < num_threads; i++) {
        worker_threads.push_back(std::thread([&, i]() {
            pthread_setname_np(pthread_self(), "sioyek-raster");
            run(i);
            }));
    }
    search_thread = std::thread([&]() {
        pthread_setname_np(pthread_self(), "sioyek-search");
        run_search(num_threads);
        });
}

void PdfRenderer::join_threads()
{
    // Change the predicate under both wait mutexes: a notification cannot be
    // lost between a worker checking it and entering its condition-variable wait.
    {
        std::scoped_lock lock(pending_requests_mutex, search_request_mutex);
        stopping = true;
    }
    render_work_ready.notify_all();
    search_work_ready.notify_all();
    for (auto& worker : worker_threads) {
        if (worker.joinable()) worker.join();
    }
    if (search_thread.joinable()) search_thread.join();
}


void PdfRenderer::add_request(const std::wstring& document_path, int page, bool should_render_annotations, float zoom_level, float display_scale, int index, int num_h_slices, int num_v_slices) {
    //fz_document* doc = get_document_with_path(document_path);
    if (document_path.size() > 0) {
        RenderRequest req;
        req.path = document_path;
        req.gamma = GAMMA;
        req.page = page;
        req.zoom_level = zoom_level;
        req.slice_index = index;
        req.num_h_slices = num_h_slices;
        req.num_v_slices = num_v_slices;
        req.display_scale = display_scale;
        req.should_render_annotations = should_render_annotations;
        req.enqueue_ns = timing_diag_now_ns();
        req.enqueue_us = req.enqueue_ns / 1000;
        if (is_timing_diag_enabled()) {
            std::ostringstream ss;
            ss << "enqueue page=" << req.page
               << " slice=" << req.slice_index
               << " t_ns=" << req.enqueue_ns
               << " t_us=" << req.enqueue_us;
            log_timing_diag(ss.str());
        }

        bool should_add = true;
        {
            std::lock_guard lock(pending_requests_mutex);
            // Promote matching speculative request and discard stale-zoom speculative requests in one pass.
            size_t spec_write = 0;
            for (size_t spec_read = 0; spec_read < pending_speculative_requests.size(); ++spec_read) {
                auto& item = pending_speculative_requests[spec_read];
                if ((item.path == req.path && item.page == req.page && item.zoom_level != zoom_level) ||
                    item == req) {
                    continue;
                }
                if (spec_write != spec_read) {
                    pending_speculative_requests[spec_write] = std::move(item);
                }
                ++spec_write;
            }
            if (spec_write != pending_speculative_requests.size()) {
                pending_speculative_requests.resize(spec_write);
            }

            // Drop stale-zoom requests for the same page and check for duplicates in one pass.
            size_t req_write = 0;
            for (size_t req_read = 0; req_read < pending_render_requests.size(); ++req_read) {
                auto& item = pending_render_requests[req_read];
                if (item.path == req.path && item.page == req.page && item.zoom_level != zoom_level) {
                    continue;
                }
                if (item == req) {
                    should_add = false;
                }
                if (req_write != req_read) {
                    pending_render_requests[req_write] = std::move(item);
                }
                ++req_write;
            }
            if (req_write != pending_render_requests.size()) {
                pending_render_requests.resize(req_write);
            }

            if (should_add) {
                pending_render_requests.push_back(std::move(req));
            }
            const size_t max_pending = static_cast<size_t>(std::max(0, MAX_PENDING_REQUESTS));
            while (pending_render_requests.size() > max_pending) {
                pending_render_requests.pop_front();
            }
        }
        if (should_add) render_work_ready.notify_one();
    }
    else {
        std::wcout << "Error: could not find document" << std::endl;
    }
}

void PdfRenderer::add_speculative_request(const std::wstring& document_path, int page, bool should_render_annotations, float zoom_level, float display_scale, int index, int num_h_slices, int num_v_slices) {
    if (document_path.size() > 0) {
        RenderRequest req;
        req.path = document_path;
        req.gamma = GAMMA;
        req.page = page;
        req.zoom_level = zoom_level;
        req.slice_index = index;
        req.num_h_slices = num_h_slices;
        req.num_v_slices = num_v_slices;
        req.display_scale = display_scale;
        req.should_render_annotations = should_render_annotations;
        req.speculative = true;
        req.enqueue_ns = timing_diag_now_ns();
        req.enqueue_us = req.enqueue_ns / 1000;

        bool should_add = true;
        {
            std::lock_guard lock(pending_requests_mutex);
            for (const auto& r : pending_render_requests) {
                if (r == req) {
                    should_add = false;
                    break;
                }
            }
            if (should_add) {
                for (const auto& r : pending_speculative_requests) {
                    if (r == req) {
                        should_add = false;
                        break;
                    }
                }
            }
            if (should_add) {
                pending_speculative_requests.push_back(req);
                if (pending_speculative_requests.size() > 16) {
                    pending_speculative_requests.pop_front();
                }
            }
        }
        if (should_add) {
            if (is_timing_diag_enabled()) {
                std::ostringstream ss;
                ss << "speculative_enqueue page=" << req.page
                   << " slice=" << req.slice_index
                   << " t_ns=" << req.enqueue_ns
                   << " t_us=" << req.enqueue_us;
                log_timing_diag(ss.str());
            }
            render_work_ready.notify_one();
        }
    }
}
void PdfRenderer::add_request(std::wstring document_path,
    int page,
    std::wstring term,
    bool is_regex,
    std::vector<SearchResult>* out,
    float* percent_done,
    bool* is_searching,
    std::mutex* mut,
    std::optional<std::pair<int, int>> range) {

    //fz_document* doc = get_document_with_path(document_path);
    if (document_path.size() > 0) {

        SearchRequest req;
        req.path = document_path;
        req.start_page = page;
        req.search_term = term;
        req.search_results_mutex = mut;
        req.search_results = out;
        req.percent_done = percent_done;
        req.is_searching = is_searching;
        req.range = range;
        req.is_regex = is_regex;
        req.case_sensitive = CASE_SENSITIVE_SEARCH;
        req.smart_case = SMARTCASE_SEARCH;

        {
            std::lock_guard lock(search_request_mutex);
            pending_search_request = req;
        }
        search_work_ready.notify_one();
    }
    else {
        std::wcout << "Error: could not find document" << std::endl;
    }
}

//should only be called from the main thread

void PdfRenderer::add_cache_index_entry_locked(const RenderRequest& req, size_t index) {
    const RenderPageBucketKeyView view{req.path, req.page, req.slice_index, req.num_h_slices, req.num_v_slices};
    auto it = cached_page_index.find(view);
    if (it != cached_page_index.end()) {
        it->second.push_back(index);
    }
    else {
        cached_page_index.emplace(
            RenderPageBucketKey{req.path, req.page, req.slice_index, req.num_h_slices, req.num_v_slices},
            std::vector<size_t>{index});
    }
}

void PdfRenderer::rebuild_cache_index_locked() {
    cached_page_index.clear();
    for (size_t i = 0; i < cached_responses.size(); ++i) {
        add_cache_index_entry_locked(cached_responses[i].request, i);
    }
}

int PdfRenderer::find_pending_index_locked(const RenderRequest& request, int owner) const {
    const RenderPageBucketKeyView view{
        request.path, request.page, request.slice_index, request.num_h_slices, request.num_v_slices};
    auto it = cached_page_index.find(view);
    if (it == cached_page_index.end()) return -1;
    for (size_t idx : it->second) {
        const auto& response = cached_responses[idx];
        if (response.pending && !response.invalid && response.thread == owner && response.request == request) {
            return static_cast<int>(idx);
        }
    }
    return -1;
}

bool PdfRenderer::is_request_cached_or_pending_locked(const RenderRequest& request) const {
    const RenderPageBucketKeyView view{
        request.path, request.page, request.slice_index, request.num_h_slices, request.num_v_slices};
    auto it = cached_page_index.find(view);
    if (it == cached_page_index.end()) return false;
    for (size_t idx : it->second) {
        const auto& response = cached_responses[idx];
        if (!response.invalid && response.request == request) {
            return true;
        }
    }
    return false;
}

RenderHandle PdfRenderer::find_rendered_page(const std::wstring& path, int page, bool should_render_annotations,
                                             int index, int num_h_slices, int num_v_slices, float zoom_level,
                                             float display_scale, int* page_width, int* page_height,
                                             bool* exact_match) {
    if (exact_match) *exact_match = false;
    if (path.size() > 0) {
        const float gamma = GAMMA;
        RenderHandle result = 0;
        bool has_cached_raster = false;

        fz_pixmap* upload_pixmap = nullptr;
        int upload_thread = -1;
        size_t exact_idx = 0;

        RenderHandle closest_texture = 0;
        int closest_width = -1;
        int closest_height = -1;
        bool has_excess_cached = false;

        const bool can_select_closest = std::isfinite(zoom_level) && zoom_level > 0 &&
                                        std::isfinite(display_scale) && display_scale > 0;
        const RenderPageBucketKeyView bucket_view{path, page, index, num_h_slices, num_v_slices};

        {
            std::lock_guard lock(cached_response_mutex);
            has_excess_cached = cached_responses.size() > cache_capacity_entries();
            auto bucket_it = cached_page_index.find(bucket_view);
            if (bucket_it != cached_page_index.end()) {
                float best_distance = std::numeric_limits<float>::infinity();
                float best_zoom = -1.0f;
                std::optional<size_t> closest_idx;

                for (size_t i : bucket_it->second) {
                    auto& cached_resp = cached_responses[i];
                    if (cached_resp.invalid) continue;

                    const auto& cached_req = cached_resp.request;
                    if (cached_req.should_render_annotations != should_render_annotations ||
                        cached_req.gamma != gamma ||
                        cached_req.display_scale != display_scale) {
                        continue;
                    }

                    if (cached_req.zoom_level == zoom_level) {
                        has_cached_raster = true;
                        if (cached_resp.pending) {
                            continue;
                        }
                        cached_resp.last_access_time = static_cast<unsigned int>(QDateTime::currentMSecsSinceEpoch());
                        exact_idx = i;

                        if (cached_resp.texture != 0) {
                            result = cached_resp.texture;
                            if (page_width) *page_width = cached_resp.width;
                            if (page_height) *page_height = cached_resp.height;
                        }
                        else if (!cached_resp.image.isNull()) {
                            RenderHandle inserted = RenderImages::insert(cached_resp.image);
                            cached_resp.texture = inserted;
                            cached_resp.image = QImage();
                            result = inserted;
                            if (page_width) *page_width = cached_resp.width;
                            if (page_height) *page_height = cached_resp.height;
                        }
                        else {
                            upload_pixmap = cached_resp.pixmap;
                            upload_thread = cached_resp.thread;
                        }
                        break;
                    }

                    if (can_select_closest && result == 0 && upload_pixmap == nullptr &&
                        !cached_resp.pending &&
                        (cached_resp.texture != 0 || !cached_resp.image.isNull()) &&
                        cached_resp.width > 0 && cached_resp.height > 0 &&
                        std::isfinite(cached_req.zoom_level) && cached_req.zoom_level > 0) {
                        const float candidate_distance = std::abs(cached_req.zoom_level - zoom_level);
                        if (candidate_distance < best_distance ||
                            (candidate_distance == best_distance && cached_req.zoom_level > best_zoom)) {
                            const double scale = static_cast<double>(zoom_level) / cached_req.zoom_level;
                            const double w = cached_resp.width * scale;
                            const double h = cached_resp.height * scale;
                            if (w <= std::numeric_limits<int>::max() && h <= std::numeric_limits<int>::max()) {
                                best_distance = candidate_distance;
                                best_zoom = cached_req.zoom_level;
                                closest_texture = cached_resp.texture;
                                closest_idx = i;
                                closest_width = static_cast<int>(w);
                                closest_height = static_cast<int>(h);
                            }
                        }
                    }
                }

                if (result == 0 && upload_pixmap == nullptr && closest_texture == 0 && closest_idx.has_value()) {
                    auto& closest_resp = cached_responses[*closest_idx];
                    if (!closest_resp.image.isNull()) {
                        RenderHandle inserted = RenderImages::insert(closest_resp.image);
                        closest_resp.texture = inserted;
                        closest_resp.image = QImage();
                        closest_texture = inserted;
                    }
                }
            }
        }

        if (has_excess_cached && !garbage_collect_timer.isActive() && QThread::currentThread() == thread()) {
            garbage_collect_timer.start();
        }

        if (upload_pixmap != nullptr) {
            // Fallback path if a response still carries a raw pixmap: convert outside cached_response_mutex.
            const QImage image = QImage(upload_pixmap->samples, upload_pixmap->w, upload_pixmap->h,
                                        upload_pixmap->stride, QImage::Format_RGB888).convertToFormat(QImage::Format_RGBA8888);
            if (!image.isNull()) {
                RenderHandle inserted = RenderImages::insert(image);
                bool queued_drop = false;
                {
                    std::lock_guard lock(cached_response_mutex);
                    if (exact_idx < cached_responses.size() &&
                        cached_responses[exact_idx].pixmap == upload_pixmap &&
                        !cached_responses[exact_idx].invalid) {
                        cached_responses[exact_idx].texture = inserted;
                        cached_responses[exact_idx].pixmap = nullptr;
                        result = inserted;
                        if (page_width) *page_width = cached_responses[exact_idx].width;
                        if (page_height) *page_height = cached_responses[exact_idx].height;
                        queued_drop = true;
                    }
                }
                if (queued_drop) {
                    queue_pixmap_drop(upload_thread, upload_pixmap);
                }
                else {
                    RenderImages::remove(inserted);
                }
            }
        }

        if (result == 0) {
            if (!has_cached_raster && (!TOUCH_MODE || !no_rerender)) {
                add_request(path, page, should_render_annotations, zoom_level, display_scale, index, num_h_slices, num_v_slices);
            }
            if (closest_texture != 0) {
                if (page_width) *page_width = closest_width;
                if (page_height) *page_height = closest_height;
            }
            return closest_texture;
        }
        if (exact_match) *exact_match = true;
        return result;
    }
    return 0;
}

void PdfRenderer::delete_old_pages(bool force_all, bool invalidate_all) {
    /*
    Deletes old cached pages. This function should only be called from the main thread.
    Cached images are released immediately but pixmaps should be freed from the thread
    that created them, so we add old pixmaps to pixmaps_to_delete and delete them later from the worker thread
    */

    if (no_rerender && !force_all && !invalidate_all) {
        // don't release periodic LRU entries while resizing/pinching, can cause a blank screen
        return;
    }

    std::vector<std::pair<int, fz_pixmap*>> to_drop;
    bool has_excess_cached = false;
    {
        std::lock_guard lock(cached_response_mutex);
        std::vector<size_t> indices_to_delete;
        const unsigned int now = static_cast<unsigned int>(QDateTime::currentMSecsSinceEpoch());
        std::vector<unsigned int> cached_response_times;
        cached_response_times.reserve(cached_responses.size());

        for (size_t i = 0; i < cached_responses.size(); i++) {
            cached_response_times.push_back(now - cached_responses[i].last_access_time);
        }

        const size_t N = cache_capacity_entries();

        if (invalidate_all || force_all) {
            cancel_speculative_requests();
        }

        if (invalidate_all) {
            for (size_t i = 0; i < cached_responses.size(); i++) {
                cached_responses[i].invalid = true;
            }
            are_documents_invalidated = true;
        }

        if (force_all) {
            are_documents_invalidated = true;
            to_drop.reserve(cached_responses.size());
            for (auto& resp : cached_responses) {
                if (resp.texture == 0 && resp.pixmap != nullptr) {
                    to_drop.emplace_back(resp.thread, resp.pixmap);
                }
                if (resp.texture != 0) {
                    RenderImages::remove(resp.texture);
                }
            }
            cached_responses.clear();
            cached_page_index.clear();
        }
        else if (cached_response_times.size() > N) {
            // we never delete N most recent pages
            // todo: make this configurable
            unsigned int max_keep_age = 0;
            if (N > 0) {
                std::nth_element(cached_response_times.begin(),
                                 cached_response_times.begin() + static_cast<std::ptrdiff_t>(N - 1),
                                 cached_response_times.end());
                max_keep_age = cached_response_times[N - 1];
            }

            for (size_t i = 0; i < cached_responses.size(); i++) {
                if (cached_responses[i].pending && !cached_responses[i].invalid) {
                    continue;
                }
                const unsigned int age = now - cached_responses[i].last_access_time;
                if ((N == 0 || age > max_keep_age) && (age > CACHE_INVALID_MILIES)) {
                    indices_to_delete.push_back(i);
                }
            }

            if (!indices_to_delete.empty()) {
                to_drop.reserve(indices_to_delete.size());

                // Swap with back from back-to-front so O(K * N) vector shifts are avoided.
                for (size_t j = indices_to_delete.size(); j > 0; --j) {
                    const size_t index_to_delete = indices_to_delete[j - 1];
                    RenderResponse& resp = cached_responses[index_to_delete];

                    if (resp.texture == 0 && resp.pixmap != nullptr) {
                        to_drop.emplace_back(resp.thread, resp.pixmap);
                    }

                    if (resp.texture != 0) {
                        RenderImages::remove(resp.texture);
                    }

                    if (index_to_delete + 1 < cached_responses.size()) {
                        cached_responses[index_to_delete] = std::move(cached_responses.back());
                    }
                    cached_responses.pop_back();
                }
                rebuild_cache_index_locked();
            }
        }

        has_excess_cached = cached_responses.size() > N;
    }

    if (QThread::currentThread() == thread()) {
        if (has_excess_cached && !garbage_collect_timer.isActive()) {
            garbage_collect_timer.start();
        }
        else if (!has_excess_cached && garbage_collect_timer.isActive()) {
            garbage_collect_timer.stop();
        }
    }

    if (!to_drop.empty()) {
        {
            std::lock_guard lock(pending_requests_mutex);
            for (const auto& [thread_id, pixmap] : to_drop) {
                if (thread_id >= 0 && static_cast<size_t>(thread_id) < pixmaps_to_drop.size()) {
                    pixmaps_to_drop[static_cast<size_t>(thread_id)].push_back(pixmap);
                }
            }
        }
        render_work_ready.notify_all();
    }
}

void PdfRenderer::run_search(int thread_index)
{
    fz_context* mupdf_context = init_context();
    thread_contexts[thread_index] = mupdf_context;

    while (true) {
        SearchRequest req;
        {
            std::unique_lock lock(search_request_mutex);
            search_work_ready.wait(lock, [this] { return stopping || pending_search_request.has_value(); });
            if (stopping) break;
            req = std::move(*pending_search_request);
            pending_search_request.reset();
            search_is_busy = true;
            active_search_results = req.search_results;
            search_cancelled = false;
        }

        SearchCaseSensitivity search_case_sensitivity = SearchCaseSensitivity::CaseInsensitive;
        if (req.case_sensitive) search_case_sensitivity = SearchCaseSensitivity::CaseSensitive;
        if (req.smart_case) search_case_sensitivity = SearchCaseSensitivity::SmartCase;

        {
            std::unique_lock search_lock(searching_mutex);
            fz_document* doc = get_document_with_path(thread_index, mupdf_context, req.path);
            if (!doc) {
                std::cerr << "Error: could not search document" << std::endl;
            }
            else {
                struct DocGuard {
                    fz_context* ctx;
                    fz_document* doc;
                    ~DocGuard() { fz_drop_document(ctx, doc); }
                } doc_guard{mupdf_context, doc};

                // Keep all non-trivial C++ objects strictly outside fz_try so MuPDF longjmp never skips destructors.
                int num_pages_in_document = 0;
                bool count_ok = false;
                fz_var(num_pages_in_document);
                fz_var(count_ok);
                fz_try(mupdf_context) {
                    num_pages_in_document = fz_count_pages(mupdf_context, doc);
                    count_ok = true;
                }
                fz_catch(mupdf_context) {
                    count_ok = false;
                }

                if (!count_ok) {
                    std::cerr << "Error: could not search document" << std::endl;
                }
                else if (num_pages_in_document > 0) {
                    int page_begin = 0;
                    int page_end = num_pages_in_document - 1;

                    if (req.range) {
                        page_begin = req.range.value().first - 1;
                        page_end = req.range.value().second - 1;
                    }
                    // make sure page range is valid {
                    if (page_begin < 0) page_begin = 0;
                    if (page_begin > num_pages_in_document - 1) page_begin = num_pages_in_document - 1;
                    if (page_end < 0) page_end = 0;
                    if (page_end > num_pages_in_document - 1) page_end = num_pages_in_document - 1;
                    //}

                    int num_pages = page_end - page_begin + 1;

                    if (req.search_results_mutex) {
                        std::lock_guard lock(*req.search_results_mutex);
                        if (req.search_results) req.search_results->clear();
                        if (req.is_searching) *req.is_searching = true;
                    }

                    if (req.start_page > page_end || req.start_page < page_begin) {
                        req.start_page = page_begin;
                    }

                    bool regex_valid = true;
                    std::wregex precompiled_regex;
                    if (req.is_regex) {
                        try {
                            if (search_case_sensitivity != SearchCaseSensitivity::CaseSensitive) {
                                precompiled_regex = std::wregex(req.search_term, std::regex_constants::icase);
                            }
                            else {
                                precompiled_regex = std::wregex(req.search_term);
                            }
                        }
                        catch (const std::regex_error&) {
                            regex_valid = false;
                        }
                    }

                    int num_handled_pages = 0;
                    int i = req.start_page;
                    std::vector<fz_stext_char*> flat_chars;
                    std::wstring page_text;
                    std::vector<int> page_begin_indices;
                    std::vector<SearchResult> page_results;
                    while (regex_valid && num_handled_pages < num_pages && !should_cancel_search()) {
                        num_handled_pages++;

                        fz_stext_page* stext_page = nullptr;
                        bool page_ok = false;
                        fz_var(stext_page);
                        fz_var(page_ok);
                        fz_try(mupdf_context) {
                            stext_page = fz_new_stext_page_from_page_number(mupdf_context, doc, i, nullptr);
                            page_ok = true;
                        }
                        fz_catch(mupdf_context) {
                            page_ok = false;
                        }

                        if (!page_ok || !stext_page) {
                            if (stext_page) {
                                fz_drop_stext_page(mupdf_context, stext_page);
                            }
                            std::cerr << "Error: could not search document" << std::endl;
                            break;
                        }

                        {
                            struct StextGuard {
                                fz_context* ctx;
                                fz_stext_page* page;
                                ~StextGuard() { fz_drop_stext_page(ctx, page); }
                            } stext_guard{mupdf_context, stext_page};

                            flat_chars.clear();
                            get_flat_chars_from_stext_page(stext_page, flat_chars, false);
                            page_text.clear();
                            page_begin_indices.clear();
                            flat_char_prism2(flat_chars, i, page_text, page_begin_indices);
                            page_results.clear();
                            if (req.is_regex == false) {
                                page_results = search_text_with_index(page_text, page_begin_indices, req.search_term, search_case_sensitivity, 0, 0, 0);
                            }
                            else {
                                page_results = search_regex_with_index(page_text, page_begin_indices, precompiled_regex, 0, 0, 0);
                            }
                        }

                        for (auto& pr : page_results) {
                            pr.page = i;
                        }

                        if (req.search_results_mutex) {
                            std::lock_guard lock(*req.search_results_mutex);
                            if (req.search_results) {
                                req.search_results->insert(req.search_results->end(), page_results.begin(), page_results.end());
                            }
                            if (req.percent_done) {
                                *req.percent_done = static_cast<float>(num_handled_pages) / num_pages;
                            }
                        }
                        if (num_handled_pages % 16 == 0) emit search_advance();

                        i++;
                        if (i > page_end) {
                            i = page_begin;
                        }
                    }
                }
                else if (req.search_results_mutex) {
                    std::lock_guard lock(*req.search_results_mutex);
                    if (req.search_results) req.search_results->clear();
                }
            }
        }
        if (req.search_results_mutex) {
            std::lock_guard lock(*req.search_results_mutex);
            if (req.is_searching) *req.is_searching = false;
            emit search_advance();
        }
        else {
            if (req.is_searching) *req.is_searching = false;
            emit search_advance();
        }
        {
            std::lock_guard lock(search_request_mutex);
            search_is_busy = false;
            active_search_results = nullptr;
        }
        search_work_ready.notify_all();
    }
}

bool PdfRenderer::should_cancel_search() {
    std::lock_guard lock(search_request_mutex);
    return stopping || search_cancelled || pending_search_request.has_value();
}

void PdfRenderer::cancel_search(std::vector<SearchResult>* results) {
    std::unique_lock lock(search_request_mutex);
    if (pending_search_request && pending_search_request->search_results == results)
        pending_search_request.reset();
    if (active_search_results == results) {
        search_cancelled = true;
        search_work_ready.wait(lock, [this, results] { return active_search_results != results; });
    }
}

PdfRenderer::~PdfRenderer() {
    join_threads();
    // main joins all workers before destroying the renderer. Their cloned
    // contexts share the allocator/store locks with context_to_clone.
    garbage_collect_timer.stop();
    for (const auto& response : cached_responses) {
        if (response.texture)
            RenderImages::remove(response.texture);
        else
            fz_drop_pixmap(context_to_clone, response.pixmap);
    }
    for (const auto& deferred : pixmaps_to_drop)
        for (auto* pixmap : deferred)
            fz_drop_pixmap(context_to_clone, pixmap);
    for (const auto& [key, document] : opened_documents)
        fz_drop_document(context_to_clone, document);
    for (auto* context : thread_contexts)
        fz_drop_context(context);
}

fz_document* PdfRenderer::get_document_with_path(int thread_index, fz_context* mupdf_context, const std::wstring& path) {
    const auto document_id = std::make_pair(thread_index, path);
    std::uint64_t epoch;
    std::string password;
    {
        std::lock_guard lock(opened_documents_mutex);
        auto found = opened_documents.find(document_id);
        if (found != opened_documents.end())
            return fz_keep_document(mupdf_context, found->second);
        epoch = document_epoch;
        auto secret = document_passwords.find(path);
        if (secret != document_passwords.end()) password = secret->second;
    }

    fz_document* document = open_document_with_file_name(mupdf_context, path);
    if (!document) {
        std::cerr << "Error: could not open document" << std::endl;
        return nullptr;
    }
    const char* password_cstr = password.empty() ? nullptr : password.c_str();
    fz_var(document);
    fz_try(mupdf_context) {
        if (fz_needs_password(mupdf_context, document) && password_cstr != nullptr)
            fz_authenticate_password(mupdf_context, document, password_cstr);
    }
    fz_catch(mupdf_context) {
        fz_drop_document(mupdf_context, document);
        std::cerr << "Error: could not open document" << std::endl;
        return nullptr;
    }

    {
        std::lock_guard lock(opened_documents_mutex);
        // An invalidation during I/O must not repopulate the cache with an old
        // document. The caller still owns its independent in-flight reference.
        if (epoch == document_epoch)
            opened_documents.emplace(document_id, fz_keep_document(mupdf_context, document));
    }
    return document;
}

void PdfRenderer::queue_pixmap_drop(int thread_index, fz_pixmap* pixmap) {
    if (!pixmap || thread_index < 0 || static_cast<size_t>(thread_index) >= pixmaps_to_drop.size()) return;
    {
        std::lock_guard lock(pending_requests_mutex);
        pixmaps_to_drop[static_cast<size_t>(thread_index)].push_back(pixmap);
    }
    // The owning worker must wake even if no PDF render is queued. A shared
    // condition variable needs notify_all here so the right owner sees its work.
    render_work_ready.notify_all();
}

void PdfRenderer::delete_old_pixmaps(int thread_index, fz_context* mupdf_context) {
    std::vector<fz_pixmap*> deferred;
    {
        std::lock_guard lock(pending_requests_mutex);
        deferred.swap(pixmaps_to_drop[thread_index]);
    }
    for (auto* pixmap : deferred) {
        fz_try(mupdf_context) {
            fz_drop_pixmap(mupdf_context, pixmap);
        }
        fz_catch(mupdf_context) {
            std::wcout << "Error: could not drop pixmap" << std::endl;
        }
    }
}
void PdfRenderer::clear_cache() {
    delete_old_pages(false, true);
}

void PdfRenderer::run(int thread_index) {
    fz_context* mupdf_context = init_context();
    thread_contexts[thread_index] = mupdf_context;

    while (true) {
        RenderRequest req;
        bool has_request = false;
        {
            std::unique_lock lock(pending_requests_mutex);
            thread_busy_status[thread_index] = false;
            render_work_ready.wait(lock, [this, thread_index] {
                return stopping || !pending_render_requests.empty() ||
                       !pending_speculative_requests.empty() ||
                       !pixmaps_to_drop[thread_index].empty();
            });
            if (stopping) break;
            if (!pending_render_requests.empty()) {
                req = std::move(pending_render_requests.back());
                pending_render_requests.pop_back();
                thread_busy_status[thread_index] = true;
                has_request = true;
            } else if (!pending_speculative_requests.empty()) {
                req = std::move(pending_speculative_requests.back());
                pending_speculative_requests.pop_back();
                thread_busy_status[thread_index] = true;
                has_request = true;
            }
        }
        delete_old_pixmaps(thread_index, mupdf_context);
        if (!has_request) continue;

        int64_t worker_start_ns = timing_diag_now_ns();
        int64_t worker_start_us = worker_start_ns / 1000;
        if (is_timing_diag_enabled()) {
            std::ostringstream ss;
            ss << "worker_start page=" << req.page
               << " slice=" << req.slice_index
               << " thread=" << thread_index
               << (req.speculative ? " speculative=1" : "")
               << " t_ns=" << worker_start_ns
               << " t_us=" << worker_start_us
               << " queue_wait_ms=" << ((worker_start_ns - req.enqueue_ns) / 1000000.0);
            log_timing_diag(ss.str());
        }

        // if the request is already rendered, just return the previous result
        bool is_already_rendered = false;
        {
            std::lock_guard<std::mutex> cache_lock(cached_response_mutex);

            if (are_documents_invalidated) {
                std::lock_guard<std::mutex> lock(opened_documents_mutex);
                for (auto [_, document] : opened_documents) {
                    fz_drop_document(mupdf_context, document);
                }
                opened_documents.clear();
                ++document_epoch;
                are_documents_invalidated = false;
            }

            is_already_rendered = is_request_cached_or_pending_locked(req);

            if (!is_already_rendered) {
                RenderResponse resp;
                resp.thread = thread_index;
                resp.request = req;
                resp.last_access_time = static_cast<unsigned int>(QDateTime::currentMSecsSinceEpoch());
                resp.texture = 0;
                resp.invalid = false;
                resp.pending = true;
                const size_t new_index = cached_responses.size();
                cached_responses.push_back(std::move(resp));
                add_cache_index_entry_locked(cached_responses[new_index].request, new_index);
            }
        }

        {
            std::lock_guard<std::mutex> render_lock(thread_rendering_mutex[thread_index]);
            if (!is_already_rendered) {
                const float scale = req.zoom_level * req.display_scale;
                fz_document* doc = nullptr;
                if (std::isfinite(scale) && scale > 0) {
                    doc = get_document_with_path(thread_index, mupdf_context, req.path);
                }

                if (!doc) {
                    std::cerr << "Error: could not render page" << std::endl;
                    std::lock_guard lock(cached_response_mutex);
                    const int index = find_pending_index_locked(req, thread_index);
                    if (index >= 0) cached_responses[index].fail();
                }
                else {
                    struct DocGuard {
                        fz_context* ctx;
                        fz_document* doc;
                        ~DocGuard() { fz_drop_document(ctx, doc); }
                    } doc_guard{mupdf_context, doc};

                    fz_pixmap* rendered_pixmap = nullptr;
                    fz_page* page = nullptr;
                    fz_device* draw_device = nullptr;
                    bool render_ok = false;
                    fz_var(rendered_pixmap);
                    fz_var(page);
                    fz_var(draw_device);
                    fz_var(render_ok);
                    fz_try(mupdf_context) {
                        fz_matrix transform_matrix = fz_pre_scale(fz_identity, scale, scale);

                        if (req.slice_index == -1) {
                            if (req.should_render_annotations) {
                                rendered_pixmap = fz_new_pixmap_from_page_number(mupdf_context, doc, req.page, transform_matrix, fz_device_rgb(mupdf_context), 0);
                            }
                            else {
                                page = fz_load_page(mupdf_context, doc, req.page);
                                rendered_pixmap = fz_new_pixmap_from_page_contents(mupdf_context, page, transform_matrix, fz_device_rgb(mupdf_context), 0);
                            }
                        }
                        else {
                            page = fz_load_page(mupdf_context, doc, req.page);
                            fz_rect rect = fz_bound_page(mupdf_context, page);

                            fz_irect bbox = get_index_irect(rect, req.slice_index, transform_matrix, req.num_h_slices, req.num_v_slices);

                            rendered_pixmap = fz_new_pixmap_with_bbox(mupdf_context, fz_device_rgb(mupdf_context), bbox, nullptr, 0); // todo: use alpha

                            fz_clear_pixmap_with_value(mupdf_context, rendered_pixmap, 0xFF);
                            draw_device = fz_new_draw_device(mupdf_context, transform_matrix, rendered_pixmap);

                            fz_try(mupdf_context) {
                                if (req.should_render_annotations) {
                                    fz_run_page(mupdf_context, page, draw_device, fz_identity, nullptr); // todo: use cookie to report progress
                                }
                                else {
                                    fz_run_page_contents(mupdf_context, page, draw_device, fz_identity, nullptr); // todo: use cookie to report progress
                                }
                            }
                            fz_always(mupdf_context) {
                                fz_close_device(mupdf_context, draw_device);
                            }
                            fz_catch(mupdf_context) {
                                fz_rethrow(mupdf_context);
                            }

                        }

                        if (!rendered_pixmap || !rendered_pixmap->samples || rendered_pixmap->w <= 0 || rendered_pixmap->h <= 0) {
                            fz_throw(mupdf_context, FZ_ERROR_GENERIC, "empty page raster");
                        }
                        if (req.gamma != 1.0f) {
                            fz_gamma_pixmap(mupdf_context, rendered_pixmap, req.gamma);
                        }
                        render_ok = true;
                    }
                    fz_always(mupdf_context) {
                        fz_drop_device(mupdf_context, draw_device);
                        fz_drop_page(mupdf_context, page);
                    }
                    fz_catch(mupdf_context) {
                        fz_drop_pixmap(mupdf_context, rendered_pixmap);
                        rendered_pixmap = nullptr;
                        render_ok = false;
                        std::cerr << "Error: could not render page" << std::endl;
                        std::lock_guard lock(cached_response_mutex);
                        const int index = find_pending_index_locked(req, thread_index);
                        if (index >= 0) cached_responses[index].fail();
                    }

                    if (render_ok && rendered_pixmap) {
                        // Convert RGB888 -> RGBA8888 on the worker thread so the main GUI thread
                        // never blocks on synchronous pixel format conversion, then drop the pixmap immediately.
                        QImage converted_image;
                        if (rendered_pixmap->n == 3 && rendered_pixmap->alpha == 0) {
                            converted_image = QImage(rendered_pixmap->samples, rendered_pixmap->w, rendered_pixmap->h,
                                                     rendered_pixmap->stride, QImage::Format_RGB888)
                                                  .convertToFormat(QImage::Format_RGBA8888);
                        }
                        else if (rendered_pixmap->n == 4 && rendered_pixmap->alpha == 1) {
                            converted_image = QImage(rendered_pixmap->samples, rendered_pixmap->w, rendered_pixmap->h,
                                                     rendered_pixmap->stride, QImage::Format_RGBA8888).copy();
                        }
                        const int rendered_w = rendered_pixmap->w;
                        const int rendered_h = rendered_pixmap->h;
                        fz_drop_pixmap(mupdf_context, rendered_pixmap);
                        rendered_pixmap = nullptr;

                        {
                            std::lock_guard lock(cached_response_mutex);
                            const int index = find_pending_index_locked(req, thread_index);
                            if (index >= 0) {
                                if (!converted_image.isNull()) {
                                    cached_responses[index].last_access_time = static_cast<unsigned int>(QDateTime::currentMSecsSinceEpoch());
                                    cached_responses[index].image = std::move(converted_image);
                                    cached_responses[index].pixmap = nullptr;
                                    cached_responses[index].width = rendered_w;
                                    cached_responses[index].height = rendered_h;
                                    cached_responses[index].pending = false;
                                }
                                else {
                                    cached_responses[index].fail();
                                }
                            }
                        }

                        if (is_timing_diag_enabled()) {
                            const int64_t raster_done_ns = timing_diag_now_ns();
                            const int64_t raster_done_us = raster_done_ns / 1000;
                            std::ostringstream ss;
                            ss << "raster_done page=" << req.page
                               << " slice=" << req.slice_index
                               << " thread=" << thread_index
                               << " t_ns=" << raster_done_ns
                               << " t_us=" << raster_done_us
                               << " raster_ms=" << ((raster_done_ns - worker_start_ns) / 1000000.0);
                            log_timing_diag(ss.str());
                        }

                        emit render_advance();
                    }
                }
            }
        }
        {
            std::lock_guard lock(pending_requests_mutex);
            thread_busy_status[thread_index] = false;
        }
    }
}

void PdfRenderer::add_password(std::wstring path, std::string password) {
    {
        std::lock_guard lock(opened_documents_mutex);
        document_passwords[path] = std::move(password);
    }
    delete_old_pages(true, false);
}

bool PdfRenderer::is_search_busy() {
    std::lock_guard lock(search_request_mutex);
    return pending_search_request.has_value() || search_is_busy;
}

bool PdfRenderer::is_busy() {
    std::lock_guard lock(pending_requests_mutex);
    for (bool busy : thread_busy_status) {
        if (busy) return true;
    }
    return !pending_render_requests.empty();
}

bool PdfRenderer::has_idle_worker() {
    std::lock_guard lock(pending_requests_mutex);
    if (!pending_render_requests.empty()) return false;
    for (bool busy : thread_busy_status) {
        if (!busy) return true;
    }
    return false;
}

bool PdfRenderer::has_pending_normal_requests() {
    std::lock_guard lock(pending_requests_mutex);
    return !pending_render_requests.empty();
}

void PdfRenderer::cancel_speculative_requests() {
    std::lock_guard lock(pending_requests_mutex);
    pending_speculative_requests.clear();
}

bool PdfRenderer::is_page_rendered(std::wstring path, int page, bool should_render_annotations, int index, int num_h_slices, int num_v_slices, float zoom_level, float display_scale) {
    if (path.empty()) return true;

    const float gamma = GAMMA;
    const RenderPageBucketKeyView bucket_view{path, page, index, num_h_slices, num_v_slices};

    std::lock_guard lock(cached_response_mutex);
    auto it = cached_page_index.find(bucket_view);
    if (it == cached_page_index.end()) return false;
    for (size_t idx : it->second) {
        const auto& cached_resp = cached_responses[idx];
        if (!cached_resp.pending && !cached_resp.invalid &&
            cached_resp.request.should_render_annotations == should_render_annotations &&
            cached_resp.request.gamma == gamma &&
            cached_resp.request.zoom_level == zoom_level &&
            cached_resp.request.display_scale == display_scale) {
            return true;
        }
    }
    return false;
}

void PdfRenderer::free_all_resources_for_document(std::wstring doc_path) {
    searching_mutex.lock();
    for (int i = 0; i < num_threads; i++) {
        thread_rendering_mutex[i].lock();
    }

    delete_old_pages(true, true); // todo: this is overkill, just delete the pixmaps for the document

    {
        std::lock_guard lock(pending_requests_mutex);
        for (auto it = pending_speculative_requests.begin(); it != pending_speculative_requests.end(); ) {
            if (it->path == doc_path) {
                it = pending_speculative_requests.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = pending_render_requests.begin(); it != pending_render_requests.end(); ) {
            if (it->path == doc_path) {
                it = pending_render_requests.erase(it);
            } else {
                ++it;
            }
        }
    }

    {
        std::lock_guard lock(opened_documents_mutex);
        ++document_epoch;
        // Include the search worker. All worker-operation locks are held here.
        for (int i = 0; i <= num_threads; ++i) {
            auto found = opened_documents.find(std::make_pair(i, doc_path));
            if (found != opened_documents.end()) {
                fz_drop_document(context_to_clone, found->second);
                opened_documents.erase(found);
            }
        }
    }

    for (int i = 0; i < num_threads; i++) {
        thread_rendering_mutex[i].unlock();
    }
    searching_mutex.unlock();
}

void PdfRenderer::debug() {
    cached_response_mutex.lock();
    for (auto resp : cached_responses) {
        std::wcout << resp.request.path << L" " << resp.request.page << " " << resp.request.slice_index << L" " << resp.request.zoom_level << "(" << resp.width << "*" << resp.height << ")" << std::endl;
    }
    std::wcout << "________________________________________\n";
    cached_response_mutex.unlock();
}

size_t PdfRenderer::cache_capacity_entries() const {
    return static_cast<size_t>(std::max(0, num_cached_pages)) *
           static_cast<size_t>(std::max(1, NUM_V_SLICES)) *
           static_cast<size_t>(std::max(1, NUM_H_SLICES));
}

void PdfRenderer::update_gc_timer_state() {
    if (QThread::currentThread() != thread()) {
        return;
    }
    bool has_excess_cached = false;
    {
        std::lock_guard lock(cached_response_mutex);
        has_excess_cached = cached_responses.size() > cache_capacity_entries();
    }
    if (has_excess_cached && !garbage_collect_timer.isActive()) {
        garbage_collect_timer.start();
    }
    else if (!has_excess_cached && garbage_collect_timer.isActive()) {
        garbage_collect_timer.stop();
    }
}

void PdfRenderer::set_num_cached_pages(int n_cached_pages) {
    num_cached_pages = n_cached_pages;
    update_gc_timer_state();
}
