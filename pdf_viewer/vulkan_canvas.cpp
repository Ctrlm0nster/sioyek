#include "vulkan_canvas.h"

#include <rhi/qrhi.h>
#include <rhi/qshader.h>
#include <QFile>
#include <QMatrix4x4>
#include <QDebug>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <numeric>
#include <string_view>
#include <unordered_map>
#include <vector>

extern bool LINEAR_TEXTURE_FILTERING;

namespace {
enum Uniform { Contrast, HighlightColor, Opacity, LineColor, Time, Transform,
               BackgroundColor, Offset, Scale, TypeColors };

struct Vertex {
    float position[2] = {};
    float uv[2] = {};
    float color[4] = {1, 1, 1, 1};
};
struct alignas(16) ShaderUniforms {
    float correction[16] = {};
    float transform[16] = {};
    float color[4] = {1, 1, 1, 1};
    float params[4] = {}; // shader mode, contrast, unused, depth
};
static_assert(sizeof(ShaderUniforms) == 160);

struct ProgramUniforms {
    QMatrix4x4 transform;
    std::array<float, 4> color = {1, 1, 1, 1};
    std::array<float, 2> offset = {0, 0};
    std::array<float, 2> scale = {1, 1};
    std::array<float, 78> type_colors = {};
    float contrast = 1;
};
struct Attribute {
    RenderHandle buffer = 0;
    int components = 2;
    Gpu::Value type = Gpu::Float;
    std::size_t offset = 0;
    int stride = 0;
    bool enabled = false;
    bool operator==(const Attribute& other) const = default;
};
struct Layout {
    std::array<Attribute, 3> attributes;
    RenderHandle index_buffer = 0;
};
struct ExpandedIndexCache {
    Gpu::Value topology = Gpu::Triangles;
    std::uintptr_t start = 0;
    int count = 0;
    std::vector<std::uint32_t> indices;
};
struct BufferEntry {
    QByteArray data;
    Gpu::Value usage = Gpu::DynamicDraw;
    std::uint64_t version = 0;
    std::vector<ExpandedIndexCache> expanded_indices;
};
struct AttrView {
    const char* data = nullptr;
    std::size_t size = 0;
    std::size_t offset = 0;
    std::size_t stride = 0;
    int components = 0;
    Gpu::Value type = Gpu::Float;
    bool active = false;

    float read(std::uint32_t index, int component) const {
        if (!active) return 0.0f;
        const std::size_t byte_offset = offset + std::size_t(index) * stride + std::size_t(component) * sizeof(float);
        if (byte_offset > size || sizeof(float) > size - byte_offset)
            qFatal("Vertex attribute exceeds its geometry buffer");
        if (type == Gpu::Int) {
            std::int32_t value;
            std::memcpy(&value, data + byte_offset, sizeof(value));
            return float(value);
        }
        float value;
        std::memcpy(&value, data + byte_offset, sizeof(value));
        return value;
    }
};
struct BaseVertex {
    float pos[2] = {};
    float uv[2] = {};
    int type = -1;
};
struct StaticDrawKey {
    RenderHandle program = 0;
    Gpu::Value topology = Gpu::Triangles;
    RenderHandle index_buffer = 0;
    std::uintptr_t start = 0;
    int count = 0;
    RenderHandle attr0_buf = 0;
    RenderHandle attr1_buf = 0;
    RenderHandle attr2_buf = 0;
    bool operator==(const StaticDrawKey& other) const = default;
};
struct StaticDrawKeyHash {
    std::size_t operator()(const StaticDrawKey& k) const noexcept {
        std::size_t h = std::size_t(k.program) ^ (std::size_t(k.topology) << 8);
        auto mix = [&](std::size_t v) noexcept {
            h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        };
        mix(std::size_t(k.index_buffer));
        mix(std::size_t(k.start));
        mix(std::size_t(k.count));
        mix(std::size_t(k.attr0_buf));
        mix(std::size_t(k.attr1_buf));
        mix(std::size_t(k.attr2_buf));
        return h;
    }
};
struct StaticDrawCacheEntry {
    std::uint64_t index_version = 0;
    std::array<Attribute, 3> attributes;
    std::array<std::uint64_t, 3> attr_versions = {};
    std::vector<BaseVertex> base_vertices;
    std::vector<Vertex> transformed_vertices;
    std::unique_ptr<QRhiBuffer> gpu_buffer;
    quint32 gpu_capacity = 0;
    std::array<float, 2> last_offset = {0.0f, 0.0f};
    std::array<float, 2> last_scale = {1.0f, 1.0f};
    std::array<float, 78> last_type_colors = {};
    bool uniforms_valid = false;
    bool gpu_dirty = true;
    std::uint64_t last_frame_used = 0;
};
struct PipelineKey {
    bool lines = false;
    bool blend = false;
    bool depth = false;
    bool clear_depth = false;
    bool stencil = false;
    unsigned color_mask = 15;
    unsigned stencil_read = 255;
    unsigned stencil_write = 255;
    Gpu::Value src = Gpu::One, dst = Gpu::Zero;
    Gpu::Value src_alpha = Gpu::One, dst_alpha = Gpu::Zero;
    Gpu::Value compare = Gpu::Always;
    Gpu::Value fail = Gpu::Keep, depth_fail = Gpu::Keep, pass = Gpu::Keep;
    bool operator==(const PipelineKey& other) const = default;
};
struct PipelineKeyHash {
    std::size_t operator()(const PipelineKey& k) const noexcept {
        std::size_t h = std::size_t(k.lines)
                      | (std::size_t(k.blend) << 1)
                      | (std::size_t(k.depth) << 2)
                      | (std::size_t(k.clear_depth) << 3)
                      | (std::size_t(k.stencil) << 4)
                      | (std::size_t(k.color_mask & 0xFu) << 5)
                      | (std::size_t(k.stencil_read & 0xFFu) << 9)
                      | (std::size_t(k.stencil_write & 0xFFu) << 17);
        auto mix = [&](std::size_t v) noexcept {
            h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        };
        mix(static_cast<std::size_t>(k.src));
        mix(static_cast<std::size_t>(k.dst));
        mix(static_cast<std::size_t>(k.src_alpha));
        mix(static_cast<std::size_t>(k.dst_alpha));
        mix(static_cast<std::size_t>(k.compare));
        mix(static_cast<std::size_t>(k.fail));
        mix(static_cast<std::size_t>(k.depth_fail));
        mix(static_cast<std::size_t>(k.pass));
        return h;
    }
};
struct Draw {
    PipelineKey pipeline;
    ShaderUniforms uniforms;
    std::vector<Vertex> vertices;
    std::shared_ptr<StaticDrawCacheEntry> static_entry;
    std::size_t vertex_count = 0;
    RenderHandle image = 0;
    int overlay_slot = -1;
    unsigned stencil_ref = 1;
};

void expandIndices(Gpu::Value topology, const std::uint32_t* indices, std::size_t count,
                   std::vector<std::uint32_t>& segment, std::vector<std::uint32_t>& out) {
    out.clear();
    segment.clear();
    auto emitSegment = [&] {
        const auto n = segment.size();
        if (topology == Gpu::TriangleStrip || topology == Gpu::TriangleFan) {
            for (std::size_t i = 2; i < n; ++i) {
                out.push_back(segment[topology == Gpu::TriangleFan ? 0 : i - 2]);
                out.push_back(segment[i - 1]);
                out.push_back(segment[i]);
            }
        } else if (topology == Gpu::LineLoop) {
            for (std::size_t i = 0; i < n; ++i) {
                out.push_back(segment[i]);
                out.push_back(segment[(i + 1) % n]);
            }
        } else {
            out.insert(out.end(), segment.begin(), segment.end());
        }
        segment.clear();
    };
    for (std::size_t i = 0; i < count; ++i) {
        const auto index = indices[i];
        if (index == std::numeric_limits<std::uint32_t>::max()) emitSegment();
        else segment.push_back(index);
    }
    emitSegment();
}

void transformBaseVertices(const std::vector<BaseVertex>& base, bool is_compiled,
                           const ProgramUniforms& uniforms, std::vector<Vertex>& out) {
    out.resize(base.size());
    if (is_compiled) {
        const float sx = uniforms.scale[0];
        const float sy = uniforms.scale[1];
        const float ox = uniforms.offset[0];
        const float oy = uniforms.offset[1];
        const float* colors = uniforms.type_colors.data();
        for (std::size_t i = 0; i < base.size(); ++i) {
            const auto& b = base[i];
            auto& v = out[i];
            v.position[0] = b.pos[0] * sx + ox;
            v.position[1] = -b.pos[1] * sy + oy;
            v.uv[0] = b.uv[0];
            v.uv[1] = b.uv[1];
            const float* c = colors + b.type * 3;
            v.color[0] = c[0];
            v.color[1] = c[1];
            v.color[2] = c[2];
            v.color[3] = 1.0f;
        }
    } else {
        for (std::size_t i = 0; i < base.size(); ++i) {
            const auto& b = base[i];
            auto& v = out[i];
            v.position[0] = b.pos[0];
            v.position[1] = b.pos[1];
            v.uv[0] = b.uv[0];
            v.uv[1] = b.uv[1];
            v.color[0] = 1.0f;
            v.color[1] = 1.0f;
            v.color[2] = 1.0f;
            v.color[3] = 1.0f;
        }
    }
}

QShader loadShader(const char* path) {
    QFile file(QString::fromLatin1(path));
    if (!file.open(QIODevice::ReadOnly)) qFatal("Cannot open embedded Vulkan shader %s", path);
    auto shader = QShader::fromSerialized(file.readAll());
    if (!shader.isValid()) qFatal("Invalid embedded Vulkan shader %s", path);
    const auto variants = shader.availableShaders();
    if (variants.isEmpty() || std::any_of(variants.begin(), variants.end(), [](const QShaderKey& key) {
            return key.source() != QShader::SpirvShader;
        }))
        qFatal("Embedded Vulkan shader must contain only SPIR-V: %s", path);
    return shader;
}
template<typename T> void createResource(const std::unique_ptr<T>& resource) {
    if (!resource || !resource->create()) qFatal("Failed to create a Vulkan rendering resource");
}
QRhiGraphicsPipeline::BlendFactor blendFactor(Gpu::Value value) {
    switch (value) {
    case Gpu::Zero: return QRhiGraphicsPipeline::Zero;
    case Gpu::One: return QRhiGraphicsPipeline::One;
    case Gpu::SrcAlpha: return QRhiGraphicsPipeline::SrcAlpha;
    case Gpu::OneMinusSrcAlpha: return QRhiGraphicsPipeline::OneMinusSrcAlpha;
    case Gpu::OneMinusDstColor: return QRhiGraphicsPipeline::OneMinusDstColor;
    default: qFatal("Unsupported blend factor");
    }
}
QRhiGraphicsPipeline::CompareOp compareOp(Gpu::Value value) {
    switch (value) {
    case Gpu::Never: return QRhiGraphicsPipeline::Never;
    case Gpu::Equal: return QRhiGraphicsPipeline::Equal;
    case Gpu::NotEqual: return QRhiGraphicsPipeline::NotEqual;
    case Gpu::Always: return QRhiGraphicsPipeline::Always;
    default: qFatal("Unsupported stencil comparison");
    }
}
QRhiGraphicsPipeline::StencilOp stencilOperation(Gpu::Value value) {
    switch (value) {
    case Gpu::Keep: return QRhiGraphicsPipeline::Keep;
    case Gpu::Replace: return QRhiGraphicsPipeline::Replace;
    case Gpu::Increment: return QRhiGraphicsPipeline::IncrementAndClamp;
    case Gpu::Decrement: return QRhiGraphicsPipeline::DecrementAndClamp;
    default: qFatal("Unsupported stencil operation");
    }
}
}

struct VulkanCanvas::Impl {
    QRhi* device = nullptr;
    bool scene_initialized = false;
    QSize logical_size;
    QImage overlay;
    std::unique_ptr<QPainter> painter;
    bool painter_dirty = false;
    RenderHandle next_handle = 1;
    RenderHandle layout = 0, array_buffer = 0, texture = 0, program = Gpu::Page;
    Layout* active_layout = nullptr;
    BufferEntry* active_array_buffer = nullptr;
    std::unordered_map<RenderHandle, BufferEntry> buffers;
    std::unordered_map<RenderHandle, Layout> layouts;
    std::unordered_map<StaticDrawKey, std::shared_ptr<StaticDrawCacheEntry>, StaticDrawKeyHash> static_caches;
    std::array<ProgramUniforms, Gpu::Overlay + 1> programs;
    PipelineKey state;
    unsigned stencil_ref = 1;
    QColor background = Qt::black;
    std::vector<Draw> draws;
    struct OverlaySlot {
        QSize size;
        QByteArray staging_bytes;
        std::unique_ptr<QRhiTexture> texture;
        std::unique_ptr<QRhiShaderResourceBindings> bindings;
    };
    std::vector<OverlaySlot> overlay_slots;
    std::size_t active_overlay_slots = 0;
    std::uint64_t frame_counter = 0;
    QShader vertex_shader, fragment_shader;
    std::unique_ptr<QRhiBuffer> vertex_buffer, uniform_buffer;
    std::unique_ptr<QRhiSampler> sampler;
    int vertex_capacity = 0, uniform_capacity = 0;
    bool linear_filtering = true;
    struct Texture {
        std::unique_ptr<QRhiTexture> texture;
        std::unique_ptr<QRhiShaderResourceBindings> bindings;
    };
    struct CachedTexture {
        RenderHandle id = 0;
        std::unique_ptr<QRhiTexture> texture;
        std::unique_ptr<QRhiShaderResourceBindings> bindings;
    };
    Texture white_texture;
    std::vector<CachedTexture> texture_list;
    std::unordered_map<RenderHandle, std::size_t> texture_index;
    std::size_t texture_sweep_cursor = 0;
    std::unordered_map<PipelineKey, std::unique_ptr<QRhiGraphicsPipeline>, PipelineKeyHash> pipelines;
    std::vector<std::uint32_t> scratch_indices;
    std::vector<std::uint32_t> scratch_segment;

    Layout& currentLayout() {
        if (!active_layout) active_layout = &layouts[layout];
        return *active_layout;
    }
    ProgramUniforms& uniforms() { return programs.at(program); }
    AttrView makeAttrView(const Attribute& attr) const {
        AttrView view;
        if (!attr.enabled || !attr.buffer) return view;
        const auto& bytes = buffers.at(attr.buffer).data;
        view.data = bytes.constData();
        view.size = std::size_t(bytes.size());
        view.offset = attr.offset;
        view.stride = attr.stride ? std::size_t(attr.stride) : std::size_t(attr.components) * sizeof(float);
        view.components = attr.components;
        view.type = attr.type;
        view.active = true;
        return view;
    }
};

VulkanCanvas::VulkanCanvas(QWidget* parent) : QRhiWidget(parent), impl(std::make_unique<Impl>()) {
    setApi(Api::Vulkan);
    setSampleCount(4);
    // Enable with SIOYEK_VULKAN_VALIDATION=1 when the optional validation layer is installed.
    setDebugLayerEnabled(qEnvironmentVariableIntValue("SIOYEK_VULKAN_VALIDATION") != 0);
    connect(this, &QRhiWidget::renderFailed, this, [] {
        qFatal("Vulkan initialization/rendering failed. Check your Vulkan ICD and GPU driver.");
    });
}
VulkanCanvas::~VulkanCanvas() { VulkanCanvas::releaseResources(); }

void VulkanCanvas::releaseResources() {
    impl->pipelines.clear();
    impl->texture_list.clear();
    impl->texture_index.clear();
    impl->texture_sweep_cursor = 0;
    impl->white_texture = {};
    impl->overlay_slots.clear();
    impl->active_overlay_slots = 0;
    for (auto& [key, entry] : impl->static_caches) {
        if (entry) {
            entry->gpu_buffer.reset();
            entry->gpu_capacity = 0;
            entry->gpu_dirty = true;
        }
    }
    impl->sampler.reset();
    impl->uniform_buffer.reset();
    impl->vertex_buffer.reset();
    impl->vertex_capacity = impl->uniform_capacity = 0;
    impl->device = nullptr;
}

void VulkanCanvas::initialize(QRhiCommandBuffer*) {
    if (impl->device != rhi()) {
        releaseResources();
        impl->device = rhi();
        if (!rhi() || rhi()->backend() != QRhi::Vulkan)
            qFatal("Sioyek requires the Vulkan rendering backend");
        impl->vertex_shader = loadShader(":/sioyek/vulkan/canvas.vert.qsb");
        impl->fragment_shader = loadShader(":/sioyek/vulkan/canvas.frag.qsb");
        qInfo() << "Sioyek renderer: Vulkan, device:" << rhi()->driverInfo().deviceName;
    }
    // A render target can change on resize/reparent even with the same device.
    impl->pipelines.clear();
    if (!impl->scene_initialized) {
        initializeScene();
        impl->scene_initialized = true;
    }
    impl->logical_size = size();
    resizeScene(width(), height());
}

void VulkanCanvas::render(QRhiCommandBuffer* cb) {
    if (impl->logical_size != size()) {
        impl->logical_size = size();
        resizeScene(width(), height());
    }
    ++impl->frame_counter;
    impl->active_overlay_slots = 0;
    impl->draws.clear();
    const QSize pixel_size = renderTarget()->pixelSize();
    paintScene();
    impl->painter.reset();
    flushPainter();

    const int alignment = rhi()->ubufAligned(sizeof(ShaderUniforms));
    std::size_t total_vertices = 0;
    for (const auto& draw : impl->draws) {
        if (!draw.static_entry) total_vertices += draw.vertices.size();
    }
    const auto vertex_bytes = total_vertices * sizeof(Vertex);
    const auto uniform_bytes = impl->draws.size() * alignment;
    if (vertex_bytes > std::size_t(std::numeric_limits<int>::max()) ||
        uniform_bytes > std::size_t(std::numeric_limits<int>::max()))
        qFatal("Frame geometry exceeds Vulkan buffer limits");
    auto ensureBuffer = [&](auto& buffer, int& capacity, int needed, QRhiBuffer::UsageFlag usage) {
        if (capacity >= needed && buffer) return;
        capacity = std::max(needed, 4096);
        buffer.reset(rhi()->newBuffer(QRhiBuffer::Dynamic, usage, capacity));
        createResource(buffer);
    };
    auto invalidateAllBindings = [&] {
        impl->white_texture.bindings.reset();
        for (auto& tex : impl->texture_list) tex.bindings.reset();
        for (auto& slot : impl->overlay_slots) slot.bindings.reset();
    };
    if (int(uniform_bytes) > impl->uniform_capacity) {
        // Bindings reference the old uniform buffer; invalidate them before replacement.
        invalidateAllBindings();
        impl->pipelines.clear();
    }
    ensureBuffer(impl->vertex_buffer, impl->vertex_capacity, int(vertex_bytes), QRhiBuffer::VertexBuffer);
    ensureBuffer(impl->uniform_buffer, impl->uniform_capacity, int(uniform_bytes), QRhiBuffer::UniformBuffer);
    if (!impl->sampler || impl->linear_filtering != LINEAR_TEXTURE_FILTERING) {
        invalidateAllBindings();
        impl->linear_filtering = LINEAR_TEXTURE_FILTERING;
        const auto filter = LINEAR_TEXTURE_FILTERING ? QRhiSampler::Linear : QRhiSampler::Nearest;
        impl->sampler.reset(rhi()->newSampler(filter, filter, QRhiSampler::None,
                                             QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
        createResource(impl->sampler);
    }
    // Amortized sweep of cached page textures to release GPU memory for evicted CPU images.
    if (!impl->texture_list.empty()) {
        const std::size_t n = impl->texture_list.size();
        const std::size_t budget = std::min(n, std::max<std::size_t>(4, n / 16));
        for (std::size_t checked = 0; checked < budget && !impl->texture_list.empty(); ++checked) {
            if (impl->texture_sweep_cursor >= impl->texture_list.size()) {
                impl->texture_sweep_cursor = 0;
            }
            const RenderHandle h = impl->texture_list[impl->texture_sweep_cursor].id;
            if (!RenderImages::contains(h)) {
                impl->texture_index.erase(h);
                const std::size_t last = impl->texture_list.size() - 1;
                if (impl->texture_sweep_cursor != last) {
                    impl->texture_list[impl->texture_sweep_cursor] = std::move(impl->texture_list[last]);
                    impl->texture_index[impl->texture_list[impl->texture_sweep_cursor].id] = impl->texture_sweep_cursor;
                }
                impl->texture_list.pop_back();
            } else {
                ++impl->texture_sweep_cursor;
            }
        }
    }
    auto* updates = rhi()->nextResourceUpdateBatch();
    auto ensureBindings = [&](std::unique_ptr<QRhiTexture>& tex,
                              std::unique_ptr<QRhiShaderResourceBindings>& srb) -> QRhiShaderResourceBindings* {
        if (!srb) {
            srb.reset(rhi()->newShaderResourceBindings());
            srb->setBindings({
                QRhiShaderResourceBinding::uniformBufferWithDynamicOffset(
                    0, QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage,
                    impl->uniform_buffer.get(), sizeof(ShaderUniforms)),
                QRhiShaderResourceBinding::sampledTexture(
                    1, QRhiShaderResourceBinding::FragmentStage, tex.get(), impl->sampler.get())
            });
            createResource(srb);
        }
        return srb.get();
    };
    RenderHandle cached_image_id = std::numeric_limits<RenderHandle>::max();
    QRhiShaderResourceBindings* cached_image_bindings = nullptr;
    auto bindingsFor = [&](RenderHandle id) -> QRhiShaderResourceBindings* {
        if (id == 0) {
            if (!impl->white_texture.texture) {
                QImage image(1, 1, QImage::Format_RGBA8888);
                image.fill(Qt::white);
                impl->white_texture.texture.reset(rhi()->newTexture(QRhiTexture::RGBA8, image.size()));
                createResource(impl->white_texture.texture);
                updates->uploadTexture(impl->white_texture.texture.get(), image);
            }
            return ensureBindings(impl->white_texture.texture, impl->white_texture.bindings);
        }
        if (id == cached_image_id && cached_image_bindings) {
            return cached_image_bindings;
        }
        auto it = impl->texture_index.find(id);
        std::size_t slot_idx;
        if (it == impl->texture_index.end()) {
            slot_idx = impl->texture_list.size();
            impl->texture_list.push_back(Impl::CachedTexture{id, nullptr, nullptr});
            impl->texture_index.emplace(id, slot_idx);
        } else {
            slot_idx = it->second;
        }
        auto& entry = impl->texture_list[slot_idx];
        if (!entry.texture) {
            QImage image = RenderImages::get(id);
            if (image.isNull()) qFatal("Missing cached page image");
            if (image.format() == QImage::Format_RGBA8888_Premultiplied)
                image.reinterpretAsFormat(QImage::Format_RGBA8888);
            else if (image.format() != QImage::Format_RGBA8888)
                image = image.convertToFormat(QImage::Format_RGBA8888);
            entry.texture.reset(rhi()->newTexture(QRhiTexture::RGBA8, image.size()));
            createResource(entry.texture);
            updates->uploadTexture(entry.texture.get(), image);
        }
        cached_image_id = id;
        cached_image_bindings = ensureBindings(entry.texture, entry.bindings);
        return cached_image_bindings;
    };
    std::vector<QRhiShaderResourceBindings*> bindings;
    std::vector<QRhiGraphicsPipeline*> pipelines;
    bindings.reserve(impl->draws.size());
    pipelines.reserve(impl->draws.size());
    quint32 vertex_offset = 0, uniform_offset = 0;
    const QMatrix4x4 correction = rhi()->clipSpaceCorrMatrix();
    bool has_last_pkey = false;
    PipelineKey last_pkey;
    QRhiGraphicsPipeline* last_pkey_pipeline = nullptr;

    for (auto& draw : impl->draws) {
        std::memcpy(draw.uniforms.correction, correction.constData(), 64);
        if (draw.static_entry) {
            auto* sc = draw.static_entry.get();
            const std::size_t static_bytes_sz = sc->transformed_vertices.size() * sizeof(Vertex);
            if (static_bytes_sz > std::size_t(std::numeric_limits<int>::max()))
                qFatal("Frame geometry exceeds Vulkan buffer limits");
            const quint32 static_bytes = quint32(static_bytes_sz);
            if (!sc->gpu_buffer || sc->gpu_capacity < static_bytes) {
                sc->gpu_capacity = static_bytes;
                sc->gpu_buffer.reset(rhi()->newBuffer(QRhiBuffer::Static, QRhiBuffer::VertexBuffer, sc->gpu_capacity));
                createResource(sc->gpu_buffer);
                sc->gpu_dirty = true;
            }
            if (sc->gpu_dirty) {
                updates->uploadStaticBuffer(sc->gpu_buffer.get(), 0, static_bytes, sc->transformed_vertices.data());
                sc->gpu_dirty = false;
            }
        } else {
            const auto bytes = quint32(draw.vertices.size() * sizeof(Vertex));
            updates->updateDynamicBuffer(impl->vertex_buffer.get(), vertex_offset, bytes, draw.vertices.data());
            vertex_offset += bytes;
        }
        updates->updateDynamicBuffer(impl->uniform_buffer.get(), uniform_offset, sizeof(ShaderUniforms), &draw.uniforms);
        uniform_offset += alignment;

        QRhiShaderResourceBindings* binding = nullptr;
        if (draw.overlay_slot >= 0) {
            auto& slot = impl->overlay_slots[static_cast<std::size_t>(draw.overlay_slot)];
            if (!slot.texture || slot.texture->pixelSize() != slot.size) {
                slot.texture.reset(rhi()->newTexture(QRhiTexture::RGBA8, slot.size));
                createResource(slot.texture);
                slot.bindings.reset();
            }
            QImage upload_img(reinterpret_cast<const uchar*>(slot.staging_bytes.constData()),
                              slot.size.width(), slot.size.height(), slot.size.width() * 4,
                              QImage::Format_RGBA8888);
            updates->uploadTexture(slot.texture.get(), upload_img);
            binding = ensureBindings(slot.texture, slot.bindings);
        } else {
            binding = bindingsFor(draw.image);
        }
        bindings.push_back(binding);

        if (has_last_pkey && draw.pipeline == last_pkey && last_pkey_pipeline) {
            pipelines.push_back(last_pkey_pipeline);
            continue;
        }
        auto& pipeline = impl->pipelines[draw.pipeline];
        if (!pipeline) {
            pipeline.reset(rhi()->newGraphicsPipeline());
            const auto& key = draw.pipeline;
            pipeline->setShaderStages({{QRhiShaderStage::Vertex, impl->vertex_shader},
                                       {QRhiShaderStage::Fragment, impl->fragment_shader}});
            QRhiVertexInputLayout input;
            input.setBindings({{sizeof(Vertex)}});
            input.setAttributes({{0, 0, QRhiVertexInputAttribute::Float2, offsetof(Vertex, position)},
                                 {0, 1, QRhiVertexInputAttribute::Float2, offsetof(Vertex, uv)},
                                 {0, 2, QRhiVertexInputAttribute::Float4, offsetof(Vertex, color)}});
            pipeline->setVertexInputLayout(input);
            pipeline->setTopology(key.lines ? QRhiGraphicsPipeline::Lines : QRhiGraphicsPipeline::Triangles);
            pipeline->setCullMode(QRhiGraphicsPipeline::None);
            pipeline->setSampleCount(renderTarget()->sampleCount());
            QRhiGraphicsPipeline::TargetBlend blend;
            blend.enable = key.blend;
            blend.colorWrite = QRhiGraphicsPipeline::ColorMask(key.color_mask);
            blend.srcColor = blendFactor(key.src);
            blend.dstColor = blendFactor(key.dst);
            blend.srcAlpha = blendFactor(key.src_alpha);
            blend.dstAlpha = blendFactor(key.dst_alpha);
            pipeline->setTargetBlends({blend});
            pipeline->setDepthTest(key.depth || key.clear_depth);
            pipeline->setDepthWrite(key.depth || key.clear_depth);
            pipeline->setDepthOp(key.clear_depth ? QRhiGraphicsPipeline::Always : QRhiGraphicsPipeline::Less);
            pipeline->setStencilTest(key.stencil);
            QRhiGraphicsPipeline::StencilOpState stencil;
            stencil.compareOp = compareOp(key.compare);
            stencil.failOp = stencilOperation(key.fail);
            stencil.depthFailOp = stencilOperation(key.depth_fail);
            stencil.passOp = stencilOperation(key.pass);
            pipeline->setStencilFront(stencil);
            pipeline->setStencilBack(stencil);
            pipeline->setStencilReadMask(key.stencil_read);
            pipeline->setStencilWriteMask(key.stencil_write);
            pipeline->setFlags(QRhiGraphicsPipeline::UsesStencilRef | QRhiGraphicsPipeline::UsesScissor);
            pipeline->setShaderResourceBindings(binding);
            pipeline->setRenderPassDescriptor(renderTarget()->renderPassDescriptor());
            createResource(pipeline);
        }
        last_pkey = draw.pipeline;
        last_pkey_pipeline = pipeline.get();
        has_last_pkey = true;
        pipelines.push_back(pipeline.get());
    }
    cb->beginPass(renderTarget(), impl->background, {1.0f, 0}, updates);
    cb->setViewport(QRhiViewport(0, 0, pixel_size.width(), pixel_size.height()));
    cb->setScissor(QRhiScissor(0, 0, pixel_size.width(), pixel_size.height()));
    QRhiGraphicsPipeline* last_pipeline = nullptr;
    unsigned last_stencil_ref = std::numeric_limits<unsigned>::max();
    vertex_offset = uniform_offset = 0;
    for (std::size_t i = 0; i < impl->draws.size(); ++i) {
        const auto& draw = impl->draws[i];
        if (pipelines[i] != last_pipeline) {
            cb->setGraphicsPipeline(pipelines[i]);
            last_pipeline = pipelines[i];
            last_stencil_ref = std::numeric_limits<unsigned>::max();
        }
        const QRhiCommandBuffer::DynamicOffset offset(0, uniform_offset);
        cb->setShaderResources(bindings[i], 1, &offset);
        if (draw.stencil_ref != last_stencil_ref) {
            cb->setStencilRef(draw.stencil_ref);
            last_stencil_ref = draw.stencil_ref;
        }
        if (draw.static_entry) {
            const QRhiCommandBuffer::VertexInput input(draw.static_entry->gpu_buffer.get(), 0);
            cb->setVertexInput(0, 1, &input);
            cb->draw(quint32(draw.vertex_count));
        } else {
            const QRhiCommandBuffer::VertexInput input(impl->vertex_buffer.get(), vertex_offset);
            cb->setVertexInput(0, 1, &input);
            cb->draw(quint32(draw.vertices.size()));
            vertex_offset += quint32(draw.vertices.size() * sizeof(Vertex));
        }
        uniform_offset += alignment;
    }
    cb->endPass();
}

QPainter* VulkanCanvas::overlayPainter() {
    if (!impl->painter) {
        const QSize pixel_size = renderTarget()->pixelSize();
        if (impl->overlay.size() != pixel_size) {
            impl->overlay = QImage(pixel_size, QImage::Format_RGBA8888_Premultiplied);
            impl->overlay.fill(Qt::transparent);
        }
        impl->overlay.setDevicePixelRatio(devicePixelRatioF());
        impl->painter = std::make_unique<QPainter>(&impl->overlay);
        initializePainter(impl->painter.get());
    }
    impl->painter_dirty = true;
    return impl->painter.get();
}

namespace {
constexpr quint32 kOverlayAlphaMask = Q_BYTE_ORDER == Q_LITTLE_ENDIAN ? 0xff000000u : 0x000000ffu;
constexpr quint64 kOverlayAlphaMask64 = (quint64(kOverlayAlphaMask) << 32) | quint64(kOverlayAlphaMask);

int findFirstOpaquePixel(const quint32* row, int start_x, int end_x) {
    int x = start_x;
    while (x < end_x && (reinterpret_cast<std::uintptr_t>(row + x) & 7u) != 0) {
        if (row[x] & kOverlayAlphaMask) return x;
        ++x;
    }
    while (x + 2 <= end_x) {
        quint64 pair = 0;
        std::memcpy(&pair, row + x, sizeof(pair));
        if (pair & kOverlayAlphaMask64) {
            return (row[x] & kOverlayAlphaMask) ? x : x + 1;
        }
        x += 2;
    }
    if (x < end_x && (row[x] & kOverlayAlphaMask)) {
        return x;
    }
    return -1;
}

int findLastOpaquePixel(const quint32* row, int start_x, int end_x) {
    int x = end_x - 1;
    while (x >= start_x && (reinterpret_cast<std::uintptr_t>(row + x + 1) & 7u) != 0) {
        if (row[x] & kOverlayAlphaMask) return x;
        --x;
    }
    while (x - 1 >= start_x) {
        quint64 pair = 0;
        std::memcpy(&pair, row + x - 1, sizeof(pair));
        if (pair & kOverlayAlphaMask64) {
            return (row[x] & kOverlayAlphaMask) ? x : x - 1;
        }
        x -= 2;
    }
    while (x >= start_x) {
        if (row[x] & kOverlayAlphaMask) return x;
        --x;
    }
    return -1;
}
} // namespace

QRect VulkanCanvas::findOverlayOpaqueBounds(const QImage& overlay) {
    if (overlay.isNull() || overlay.width() <= 0 || overlay.height() <= 0) {
        return QRect();
    }
    const int width = overlay.width();
    const int height = overlay.height();
    int left = width;
    int top = height;
    int right = -1;
    int bottom = -1;

    for (int y = 0; y < height; ++y) {
        const auto* row = reinterpret_cast<const quint32*>(overlay.constScanLine(y));
        const int left_limit = std::min(left, width);
        const int first_left = findFirstOpaquePixel(row, 0, left_limit);
        if (first_left >= 0) {
            left = first_left;
            top = std::min(top, y);
            bottom = y;
            const int last_right = findLastOpaquePixel(row, std::max(right + 1, first_left), width);
            if (last_right >= 0) {
                right = last_right;
            }
            continue;
        }
        if (top == height) {
            continue;
        }
        const int last_right = findLastOpaquePixel(row, std::max(right + 1, 0), width);
        if (last_right >= 0) {
            right = last_right;
            bottom = y;
            continue;
        }
        if (findFirstOpaquePixel(row, left, right + 1) >= 0) {
            bottom = y;
        }
    }

    if (right < left) {
        return QRect();
    }
    return QRect(QPoint(left, top), QPoint(right, bottom));
}

void VulkanCanvas::beginGpuSection() { flushPainter(); }
void VulkanCanvas::flushPainter() {
    if (!impl->painter_dirty) return;
    impl->painter_dirty = false;
    // Rasterized labels/icons are composed at their original position in the
    // command stream, between GPU page/highlight/drawing passes. Most PDF
    // frames contain no painter content: do not copy/upload transparent layers.
    const QImage& overlay = impl->overlay;
    const QRect bounds = findOverlayOpaqueBounds(overlay);
    if (bounds.isNull()) return;
    const int left = bounds.left();
    const int top = bounds.top();
    const int right = bounds.right();
    const int bottom = bounds.bottom();
    const int w = bounds.width();
    const int h = bounds.height();
    const qsizetype row_bytes = qsizetype(w) * 4;
    const qsizetype total_bytes = row_bytes * h;
    if (impl->active_overlay_slots >= impl->overlay_slots.size()) {
        impl->overlay_slots.emplace_back();
    }
    const int slot_index = int(impl->active_overlay_slots++);
    auto& slot = impl->overlay_slots[static_cast<std::size_t>(slot_index)];
    slot.size = bounds.size();
    slot.staging_bytes.resize(total_bytes);
    uchar* dst = reinterpret_cast<uchar*>(slot.staging_bytes.data());
    if (left == 0 && w == overlay.width() && overlay.bytesPerLine() == row_bytes) {
        std::memcpy(dst, overlay.constScanLine(top), std::size_t(total_bytes));
    } else {
        for (int y = top; y <= bottom; ++y) {
            std::memcpy(dst, overlay.constScanLine(y) + left * 4, std::size_t(row_bytes));
            dst += row_bytes;
        }
    }
    Draw draw;
    draw.pipeline.blend = true;
    draw.pipeline.src = draw.pipeline.src_alpha = Gpu::One;
    draw.pipeline.dst = draw.pipeline.dst_alpha = Gpu::OneMinusSrcAlpha;
    draw.uniforms.params[0] = Gpu::Overlay;
    draw.overlay_slot = slot_index;
    // Bounds are physical pixels; use the full render-target size for NDC,
    // independent of logical widget size and fractional display scaling.
    const float x0 = 2.0f * left / overlay.width() - 1.0f;
    const float x1 = 2.0f * (right + 1) / overlay.width() - 1.0f;
    const float y0 = 1.0f - 2.0f * top / overlay.height();
    const float y1 = 1.0f - 2.0f * (bottom + 1) / overlay.height();
    draw.vertices = {{{x0, y0}, {0, 0}}, {{x0, y1}, {0, 1}}, {{x1, y0}, {1, 0}},
                     {{x1, y0}, {1, 0}}, {{x0, y1}, {0, 1}}, {{x1, y1}, {1, 1}}};
    impl->draws.push_back(std::move(draw));
    // The rest of the image is already transparent. Keep painter state intact
    // across GPU boundaries while clearing only the pixels just composed.
    for (int y = top; y <= bottom; ++y)
        std::memset(impl->overlay.scanLine(y) + left * 4, 0, std::size_t(row_bytes));
}

void VulkanCanvas::createBuffers(int count, RenderHandle* handles) {
    for (int i = 0; i < count; ++i) {
        handles[i] = impl->next_handle++;
        impl->buffers.emplace(handles[i], BufferEntry{});
    }
}
void VulkanCanvas::deleteBuffers(int count, const RenderHandle* handles) {
    for (int i = 0; i < count; ++i) {
        const RenderHandle h = handles[i];
        if (h == impl->array_buffer) {
            impl->array_buffer = 0;
            impl->active_array_buffer = nullptr;
        }
        for (auto it = impl->static_caches.begin(); it != impl->static_caches.end();) {
            const auto& k = it->first;
            if (k.index_buffer == h || k.attr0_buf == h || k.attr1_buf == h || k.attr2_buf == h) {
                it = impl->static_caches.erase(it);
            } else {
                ++it;
            }
        }
        impl->buffers.erase(h);
    }
}
void VulkanCanvas::createVertexLayouts(int count, RenderHandle* handles) {
    for (int i = 0; i < count; ++i) handles[i] = impl->next_handle++;
}
void VulkanCanvas::deleteVertexLayouts(int count, const RenderHandle* handles) {
    for (int i = 0; i < count; ++i) {
        if (handles[i] == impl->layout) {
            impl->layout = 0;
            impl->active_layout = nullptr;
        }
        impl->layouts.erase(handles[i]);
    }
}
void VulkanCanvas::bindVertexLayout(RenderHandle handle) {
    impl->layout = handle;
    impl->active_layout = &impl->layouts[handle];
}
void VulkanCanvas::bindBuffer(Gpu::Value target, RenderHandle handle) {
    if (target == Gpu::ArrayBuffer) {
        impl->array_buffer = handle;
        auto it = impl->buffers.find(handle);
        impl->active_array_buffer = (it != impl->buffers.end()) ? &it->second : nullptr;
    } else {
        impl->currentLayout().index_buffer = handle;
    }
}
void VulkanCanvas::bufferData(Gpu::Value target, std::size_t size, const void* data, Gpu::Value usage) {
    if (size > std::size_t(std::numeric_limits<qsizetype>::max())) qFatal("Geometry buffer too large");
    BufferEntry* entry = nullptr;
    if (target == Gpu::ArrayBuffer) {
        entry = impl->active_array_buffer ? impl->active_array_buffer : &impl->buffers.at(impl->array_buffer);
    } else {
        entry = &impl->buffers.at(impl->currentLayout().index_buffer);
    }
    entry->data.resize(qsizetype(size));
    if (size > 0 && data) {
        std::memcpy(entry->data.data(), data, size);
    }
    entry->usage = usage;
    ++entry->version;
    entry->expanded_indices.clear();
}
void VulkanCanvas::vertexAttribute(unsigned index, int size, Gpu::Value type, bool, int stride, const void* offset) {
    auto& attr = impl->currentLayout().attributes.at(index);
    attr.buffer = impl->array_buffer;
    attr.components = size;
    attr.type = type;
    attr.stride = stride;
    attr.offset = reinterpret_cast<std::uintptr_t>(offset);
}
void VulkanCanvas::integerVertexAttribute(unsigned index, int size, Gpu::Value type, int stride, const void* offset) {
    vertexAttribute(index, size, type, false, stride, offset);
}
void VulkanCanvas::enableAttribute(unsigned index) { impl->currentLayout().attributes.at(index).enabled = true; }
void VulkanCanvas::disableAttribute(unsigned index) { impl->currentLayout().attributes.at(index).enabled = false; }
void VulkanCanvas::bindTexture(Gpu::Value, RenderHandle handle) { impl->texture = handle; }
void VulkanCanvas::useProgram(RenderHandle program) { impl->program = program; }
int VulkanCanvas::uniformLocation(RenderHandle, const char* name) {
    if (!name) return -1;
    static const std::unordered_map<std::string_view, int> names = {
        {"contrast", Contrast}, {"highlight_color", HighlightColor},
        {"opacity", Opacity}, {"line_color", LineColor}, {"time", Time}, {"transform_matrix", Transform},
        {"background_color", BackgroundColor}, {"offset", Offset}, {"scale", Scale}, {"type_colors", TypeColors}
    };
    auto it = names.find(name);
    return it != names.end() ? it->second : -1;
}
void VulkanCanvas::uniform1f(int location, float value) {
    if (location == Contrast) impl->uniforms().contrast = value;
    else if (location == Opacity) impl->uniforms().color[3] = value;
}
void VulkanCanvas::uniform2fv(int location, int count, const float* value) {
    if (count != 1) qFatal("Invalid vector uniform count");
    auto& destination = location == Offset ? impl->uniforms().offset : impl->uniforms().scale;
    std::copy_n(value, 2, destination.begin());
}
void VulkanCanvas::uniform3fv(int location, int count, const float* value) {
    if (location == TypeColors) {
        if (count != 26) qFatal("Invalid drawing palette size");
        std::copy_n(value, 78, impl->uniforms().type_colors.begin());
    } else {
        if (count != 1) qFatal("Invalid color uniform count");
        std::copy_n(value, 3, impl->uniforms().color.begin());
    }
}
void VulkanCanvas::uniform4fv(int, int count, const float* value) {
    if (count != 1) qFatal("Invalid color uniform count");
    std::copy_n(value, 4, impl->uniforms().color.begin());
}
void VulkanCanvas::uniformMatrix4fv(int, int count, bool transpose, const float* value) {
    if (count != 1) qFatal("Invalid color transform");
    // Document color transforms are row-major; shader uniforms are column-major.
    if (transpose) impl->uniforms().transform = QMatrix4x4(value);
    else std::copy_n(value, 16, impl->uniforms().transform.data());
}
void VulkanCanvas::enable(Gpu::Value capability) {
    if (capability == Gpu::Blend) impl->state.blend = true;
    if (capability == Gpu::StencilTest) impl->state.stencil = true;
    if (capability == Gpu::DepthTest) impl->state.depth = true;
}
void VulkanCanvas::disable(Gpu::Value capability) {
    if (capability == Gpu::Blend) impl->state.blend = false;
    if (capability == Gpu::StencilTest) impl->state.stencil = false;
    if (capability == Gpu::DepthTest) impl->state.depth = false;
}
void VulkanCanvas::blendFunc(Gpu::Value source, Gpu::Value destination) {
    blendFuncSeparate(source, destination, source, destination);
}
void VulkanCanvas::blendFuncSeparate(Gpu::Value source, Gpu::Value destination,
                                    Gpu::Value source_alpha, Gpu::Value destination_alpha) {
    impl->state.src = source; impl->state.dst = destination;
    impl->state.src_alpha = source_alpha; impl->state.dst_alpha = destination_alpha;
}
void VulkanCanvas::stencilFunc(Gpu::Value compare, int reference, unsigned mask) {
    impl->state.compare = compare; impl->state.stencil_read = mask; impl->stencil_ref = reference;
}
void VulkanCanvas::stencilOp(Gpu::Value fail, Gpu::Value depth_fail, Gpu::Value pass) {
    impl->state.fail = fail; impl->state.depth_fail = depth_fail; impl->state.pass = pass;
}
void VulkanCanvas::stencilMask(unsigned mask) { impl->state.stencil_write = mask; }
void VulkanCanvas::colorMask(bool red, bool green, bool blue, bool alpha) {
    impl->state.color_mask = unsigned(red) | (unsigned(green) << 1) | (unsigned(blue) << 2) | (unsigned(alpha) << 3);
}
void VulkanCanvas::clearColor(float red, float green, float blue, float alpha) {
    impl->background = QColor::fromRgbF(red, green, blue, alpha);
}
void VulkanCanvas::clear(unsigned buffers) {
    // Mid-frame stencil/depth clears use a full-screen masked Vulkan draw so
    // color contents survive. This also handles nested overview/image masks.
    Draw draw;
    draw.vertices = {{{-1, -1}}, {{3, -1}}, {{-1, 3}}};
    draw.pipeline.color_mask = (buffers & Gpu::ColorBuffer) ? 15 : 0;
    draw.pipeline.clear_depth = buffers & Gpu::DepthBuffer;
    draw.pipeline.stencil = buffers & Gpu::StencilBuffer;
    draw.pipeline.pass = Gpu::Replace;
    draw.stencil_ref = 0;
    draw.uniforms.params[0] = Gpu::Highlight;
    draw.uniforms.params[3] = (buffers & Gpu::DepthBuffer) ? 1 : 0;
    draw.uniforms.color[0] = impl->background.redF();
    draw.uniforms.color[1] = impl->background.greenF();
    draw.uniforms.color[2] = impl->background.blueF();
    draw.uniforms.color[3] = impl->background.alphaF();
    impl->draws.push_back(std::move(draw));
}
void VulkanCanvas::drawArrays(Gpu::Value topology, int first, int count) {
    if (first < 0 || count < 0) qFatal("Invalid vertex range");
    if (count == 0) return;
    Draw draw;
    draw.pipeline = impl->state;
    draw.pipeline.lines = topology == Gpu::Lines || topology == Gpu::LineLoop;
    draw.stencil_ref = impl->stencil_ref;
    const auto& uniforms = impl->uniforms();
    std::copy_n(uniforms.transform.constData(), 16, draw.uniforms.transform);
    std::copy(uniforms.color.begin(), uniforms.color.end(), draw.uniforms.color);
    draw.uniforms.params[0] = impl->program;
    draw.uniforms.params[1] = uniforms.contrast;
    if (impl->program == Gpu::Page || impl->program == Gpu::DarkPage || impl->program == Gpu::CustomPage)
        draw.image = impl->texture;

    const auto& attributes = impl->currentLayout().attributes;
    const AttrView v0 = impl->makeAttrView(attributes[0]);
    const bool is_compiled = impl->program == Gpu::CompiledLine || impl->program == Gpu::CompiledDot;
    const bool needs_uv = impl->program == Gpu::Page || impl->program == Gpu::DarkPage ||
        impl->program == Gpu::CustomPage || impl->program == Gpu::Placeholder ||
        impl->program == Gpu::CompiledDot;
    const bool read_uv = needs_uv && attributes[1].components == 2;
    const AttrView v1 = (read_uv || impl->program == Gpu::CompiledLine) ? impl->makeAttrView(attributes[1]) : AttrView{};
    const AttrView v2 = (impl->program == Gpu::CompiledDot) ? impl->makeAttrView(attributes[2]) : AttrView{};

    auto appendVertex = [&](std::uint32_t index) {
        Vertex result;
        result.position[0] = v0.read(index, 0);
        result.position[1] = v0.read(index, 1);
        if (is_compiled) {
            result.position[0] = result.position[0] * uniforms.scale[0] + uniforms.offset[0];
            result.position[1] = -result.position[1] * uniforms.scale[1] + uniforms.offset[1];
            const int type = int((impl->program == Gpu::CompiledLine ? v1 : v2).read(index, 0));
            if (type < 0 || type >= 26) qFatal("Invalid freehand drawing color index");
            std::copy_n(uniforms.type_colors.data() + type * 3, 3, result.color);
        }
        if (read_uv) {
            result.uv[0] = v1.read(index, 0);
            result.uv[1] = v1.read(index, 1);
        }
        draw.vertices.push_back(result);
    };

    const std::uint32_t ufirst = static_cast<std::uint32_t>(first);
    const std::size_t ucount = static_cast<std::size_t>(count);
    if (topology == Gpu::TriangleStrip || topology == Gpu::TriangleFan) {
        if (ucount >= 3) {
            draw.vertices.reserve((ucount - 2) * 3);
            for (std::size_t i = 2; i < ucount; ++i) {
                appendVertex(ufirst + static_cast<std::uint32_t>(topology == Gpu::TriangleFan ? 0 : i - 2));
                appendVertex(ufirst + static_cast<std::uint32_t>(i - 1));
                appendVertex(ufirst + static_cast<std::uint32_t>(i));
            }
        }
    } else if (topology == Gpu::LineLoop) {
        draw.vertices.reserve(ucount * 2);
        for (std::size_t i = 0; i < ucount; ++i) {
            appendVertex(ufirst + static_cast<std::uint32_t>(i));
            appendVertex(ufirst + static_cast<std::uint32_t>((i + 1) % ucount));
        }
    } else {
        draw.vertices.reserve(ucount);
        for (std::size_t i = 0; i < ucount; ++i) {
            appendVertex(ufirst + static_cast<std::uint32_t>(i));
        }
    }
    if (!draw.vertices.empty()) impl->draws.push_back(std::move(draw));
}
void VulkanCanvas::drawElements(Gpu::Value topology, int count, Gpu::Value type, const void* offset) {
    if (type != Gpu::UnsignedInt || count < 0) qFatal("Invalid index format");
    if (count == 0) return;
    const auto& layout = impl->currentLayout();
    const RenderHandle index_handle = layout.index_buffer;
    auto& index_entry = impl->buffers.at(index_handle);
    const auto start = reinterpret_cast<std::uintptr_t>(offset);
    const auto size = std::size_t(count) * sizeof(std::uint32_t);
    if (start > std::size_t(index_entry.data.size()) || size > std::size_t(index_entry.data.size()) - start)
        qFatal("Index range exceeds geometry buffer");

    auto getExpandedIndices = [&]() -> const std::vector<std::uint32_t>& {
        if (index_entry.usage == Gpu::StaticDraw) {
            for (const auto& cached : index_entry.expanded_indices) {
                if (cached.topology == topology && cached.start == start && cached.count == count) {
                    return cached.indices;
                }
            }
            impl->scratch_indices.resize(static_cast<std::size_t>(count));
            std::memcpy(impl->scratch_indices.data(), index_entry.data.constData() + start, size);
            ExpandedIndexCache cached;
            cached.topology = topology;
            cached.start = start;
            cached.count = count;
            expandIndices(topology, impl->scratch_indices.data(), impl->scratch_indices.size(),
                          impl->scratch_segment, cached.indices);
            index_entry.expanded_indices.push_back(std::move(cached));
            return index_entry.expanded_indices.back().indices;
        }
        impl->scratch_indices.resize(static_cast<std::size_t>(count));
        std::memcpy(impl->scratch_indices.data(), index_entry.data.constData() + start, size);
        return impl->scratch_indices;
    };

    const auto& attributes = layout.attributes;
    const bool is_compiled = impl->program == Gpu::CompiledLine || impl->program == Gpu::CompiledDot;
    const bool needs_uv = impl->program == Gpu::Page || impl->program == Gpu::DarkPage ||
        impl->program == Gpu::CustomPage || impl->program == Gpu::Placeholder ||
        impl->program == Gpu::CompiledDot;
    const bool read_uv = needs_uv && attributes[1].components == 2;
    const bool attr1_used = read_uv || impl->program == Gpu::CompiledLine;
    const bool attr2_used = impl->program == Gpu::CompiledDot;

    auto bufferIfStatic = [&](const Attribute& attr, std::uint64_t& out_version) -> const BufferEntry* {
        if (!attr.enabled || !attr.buffer) {
            out_version = 0;
            return nullptr;
        }
        const auto& entry = impl->buffers.at(attr.buffer);
        if (entry.usage != Gpu::StaticDraw) return nullptr;
        out_version = entry.version;
        return &entry;
    };

    std::uint64_t v0_ver = 0, v1_ver = 0, v2_ver = 0;
    bool all_static = (index_entry.usage == Gpu::StaticDraw);
    if (all_static && attributes[0].enabled && attributes[0].buffer) {
        if (!bufferIfStatic(attributes[0], v0_ver)) all_static = false;
    }
    if (all_static && attr1_used && attributes[1].enabled && attributes[1].buffer) {
        if (!bufferIfStatic(attributes[1], v1_ver)) all_static = false;
    }
    if (all_static && attr2_used && attributes[2].enabled && attributes[2].buffer) {
        if (!bufferIfStatic(attributes[2], v2_ver)) all_static = false;
    }

    if (all_static) {
        StaticDrawKey key;
        key.program = impl->program;
        key.topology = topology;
        key.index_buffer = index_handle;
        key.start = start;
        key.count = count;
        key.attr0_buf = attributes[0].enabled ? attributes[0].buffer : 0;
        key.attr1_buf = (attr1_used && attributes[1].enabled) ? attributes[1].buffer : 0;
        key.attr2_buf = (attr2_used && attributes[2].enabled) ? attributes[2].buffer : 0;

        auto cache_it = impl->static_caches.find(key);
        std::shared_ptr<StaticDrawCacheEntry> sc;
        const bool cache_hit = cache_it != impl->static_caches.end() && cache_it->second &&
            cache_it->second->index_version == index_entry.version &&
            cache_it->second->attributes[0] == attributes[0] &&
            cache_it->second->attr_versions[0] == v0_ver &&
            (!attr1_used || (cache_it->second->attributes[1] == attributes[1] && cache_it->second->attr_versions[1] == v1_ver)) &&
            (!attr2_used || (cache_it->second->attributes[2] == attributes[2] && cache_it->second->attr_versions[2] == v2_ver));

        const auto& uniforms = impl->uniforms();

        if (cache_hit) {
            sc = cache_it->second;
            if (sc->base_vertices.empty()) return;
            const bool uniforms_match = sc->uniforms_valid &&
                (!is_compiled || (sc->last_offset == uniforms.offset &&
                                  sc->last_scale == uniforms.scale &&
                                  sc->last_type_colors == uniforms.type_colors));
            if (sc->last_frame_used == impl->frame_counter && !uniforms_match) {
                // Same static mesh drawn again in the same frame with different uniforms:
                // emit a dynamic Draw from pre-expanded base_vertices without clobbering gpu_buffer.
                Draw draw;
                draw.pipeline = impl->state;
                draw.pipeline.lines = topology == Gpu::Lines || topology == Gpu::LineLoop;
                draw.stencil_ref = impl->stencil_ref;
                std::copy_n(uniforms.transform.constData(), 16, draw.uniforms.transform);
                std::copy(uniforms.color.begin(), uniforms.color.end(), draw.uniforms.color);
                draw.uniforms.params[0] = impl->program;
                draw.uniforms.params[1] = uniforms.contrast;
                if (impl->program == Gpu::Page || impl->program == Gpu::DarkPage || impl->program == Gpu::CustomPage)
                    draw.image = impl->texture;
                transformBaseVertices(sc->base_vertices, is_compiled, uniforms, draw.vertices);
                impl->draws.push_back(std::move(draw));
                return;
            }
            sc->last_frame_used = impl->frame_counter;
            if (!uniforms_match) {
                transformBaseVertices(sc->base_vertices, is_compiled, uniforms, sc->transformed_vertices);
                sc->last_offset = uniforms.offset;
                sc->last_scale = uniforms.scale;
                sc->last_type_colors = uniforms.type_colors;
                sc->uniforms_valid = true;
                sc->gpu_dirty = true;
            }
        } else {
            const auto& expanded = getExpandedIndices();
            sc = std::make_shared<StaticDrawCacheEntry>();
            sc->index_version = index_entry.version;
            sc->attributes = attributes;
            sc->attr_versions = {v0_ver, v1_ver, v2_ver};
            sc->base_vertices.reserve(expanded.size());

            const AttrView v0 = impl->makeAttrView(attributes[0]);
            const AttrView v1 = attr1_used ? impl->makeAttrView(attributes[1]) : AttrView{};
            const AttrView v2 = attr2_used ? impl->makeAttrView(attributes[2]) : AttrView{};

            for (const auto idx : expanded) {
                BaseVertex bv;
                bv.pos[0] = v0.read(idx, 0);
                bv.pos[1] = v0.read(idx, 1);
                if (read_uv) {
                    bv.uv[0] = v1.read(idx, 0);
                    bv.uv[1] = v1.read(idx, 1);
                }
                if (is_compiled) {
                    const int ctype = int((impl->program == Gpu::CompiledLine ? v1 : v2).read(idx, 0));
                    if (ctype < 0 || ctype >= 26) qFatal("Invalid freehand drawing color index");
                    bv.type = ctype;
                }
                sc->base_vertices.push_back(bv);
            }
            impl->static_caches[key] = sc;
            if (sc->base_vertices.empty()) return;
            transformBaseVertices(sc->base_vertices, is_compiled, uniforms, sc->transformed_vertices);
            sc->last_offset = uniforms.offset;
            sc->last_scale = uniforms.scale;
            sc->last_type_colors = uniforms.type_colors;
            sc->uniforms_valid = true;
            sc->gpu_dirty = true;
            sc->last_frame_used = impl->frame_counter;
        }

        Draw draw;
        draw.pipeline = impl->state;
        draw.pipeline.lines = topology == Gpu::Lines || topology == Gpu::LineLoop;
        draw.stencil_ref = impl->stencil_ref;
        std::copy_n(uniforms.transform.constData(), 16, draw.uniforms.transform);
        std::copy(uniforms.color.begin(), uniforms.color.end(), draw.uniforms.color);
        draw.uniforms.params[0] = impl->program;
        draw.uniforms.params[1] = uniforms.contrast;
        if (impl->program == Gpu::Page || impl->program == Gpu::DarkPage || impl->program == Gpu::CustomPage)
            draw.image = impl->texture;
        draw.vertex_count = sc->base_vertices.size();
        draw.static_entry = std::move(sc);
        impl->draws.push_back(std::move(draw));
        return;
    }

    const auto& indices = getExpandedIndices();
    if (index_entry.usage == Gpu::StaticDraw) {
        // Indices are already expanded into flat triangle/line vertices.
        const Gpu::Value flat_topology = (topology == Gpu::Lines || topology == Gpu::LineLoop) ? Gpu::Lines : Gpu::Triangles;
        recordDraw(flat_topology, indices);
    } else {
        recordDraw(topology, indices);
    }
}

void VulkanCanvas::recordDraw(Gpu::Value topology, const std::vector<std::uint32_t>& indices) {
    if (indices.empty()) return;
    Draw draw;
    draw.pipeline = impl->state;
    draw.pipeline.lines = topology == Gpu::Lines || topology == Gpu::LineLoop;
    draw.stencil_ref = impl->stencil_ref;
    const auto& uniforms = impl->uniforms();
    std::copy_n(uniforms.transform.constData(), 16, draw.uniforms.transform);
    std::copy(uniforms.color.begin(), uniforms.color.end(), draw.uniforms.color);
    draw.uniforms.params[0] = impl->program;
    draw.uniforms.params[1] = uniforms.contrast;
    if (impl->program == Gpu::Page || impl->program == Gpu::DarkPage || impl->program == Gpu::CustomPage)
        draw.image = impl->texture;
    const auto& attributes = impl->currentLayout().attributes;
    const AttrView v0 = impl->makeAttrView(attributes[0]);
    const bool is_compiled = impl->program == Gpu::CompiledLine || impl->program == Gpu::CompiledDot;
    const bool needs_uv = impl->program == Gpu::Page || impl->program == Gpu::DarkPage ||
        impl->program == Gpu::CustomPage || impl->program == Gpu::Placeholder ||
        impl->program == Gpu::CompiledDot;
    const bool read_uv = needs_uv && attributes[1].components == 2;
    const AttrView v1 = (read_uv || impl->program == Gpu::CompiledLine) ? impl->makeAttrView(attributes[1]) : AttrView{};
    const AttrView v2 = (impl->program == Gpu::CompiledDot) ? impl->makeAttrView(attributes[2]) : AttrView{};

    auto appendVertex = [&](std::uint32_t index) {
        Vertex result;
        result.position[0] = v0.read(index, 0);
        result.position[1] = v0.read(index, 1);
        if (is_compiled) {
            result.position[0] = result.position[0] * uniforms.scale[0] + uniforms.offset[0];
            result.position[1] = -result.position[1] * uniforms.scale[1] + uniforms.offset[1];
            const int type = int((impl->program == Gpu::CompiledLine ? v1 : v2).read(index, 0));
            if (type < 0 || type >= 26) qFatal("Invalid freehand drawing color index");
            std::copy_n(uniforms.type_colors.data() + type * 3, 3, result.color);
        }
        if (read_uv) {
            result.uv[0] = v1.read(index, 0);
            result.uv[1] = v1.read(index, 1);
        }
        draw.vertices.push_back(result);
    };
    // Expand fans/strips/primitive restarts into portable triangle/line lists.
    // This preserves the original geometry on drivers without triangle fans.
    auto& segment = impl->scratch_segment;
    segment.clear();
    auto emitSegment = [&] {
        const auto n = segment.size();
        if (topology == Gpu::TriangleStrip || topology == Gpu::TriangleFan) {
            for (std::size_t i = 2; i < n; ++i) {
                appendVertex(segment[topology == Gpu::TriangleFan ? 0 : i - 2]);
                appendVertex(segment[i - 1]);
                appendVertex(segment[i]);
            }
        } else if (topology == Gpu::LineLoop) {
            for (std::size_t i = 0; i < n; ++i) {
                appendVertex(segment[i]);
                appendVertex(segment[(i + 1) % n]);
            }
        } else {
            for (std::size_t i = 0; i < n; ++i) appendVertex(segment[i]);
        }
        segment.clear();
    };
    for (auto index : indices) {
        if (index == std::numeric_limits<std::uint32_t>::max()) emitSegment();
        else segment.push_back(index);
    }
    emitSegment();
    if (!draw.vertices.empty()) impl->draws.push_back(std::move(draw));
}
