#include "rd_compute.hpp"

#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/typed_array.hpp>

#include <cstring>

using namespace godot;

namespace
{
PackedByteArray toBytes(const void* data, std::size_t size)
{
    PackedByteArray bytes;
    bytes.resize(static_cast<int64_t>(size));
    if (size)
        std::memcpy(bytes.ptrw(), data, size);
    return bytes;
}
} // namespace

RdCompute::~RdCompute()
{
    if (!m_device)
        return;
    for (Entry& e : m_entries)
        freeEntry(e);
    memdelete(m_device);
    m_device = nullptr;
}

bool RdCompute::init(String& error)
{
    m_device = RenderingServer::get_singleton()->create_local_rendering_device();
    if (!m_device)
    {
        error = "no RenderingDevice (the Compatibility renderer and headless mode have none)";
        return false;
    }
    return true;
}

String RdCompute::deviceName() const
{
    return m_device ? m_device->get_device_name() : String("none");
}

SimComputeHost RdCompute::host()
{
    SimComputeHost h{};
    h.user = this;
    h.buffer_create = &RdCompute::bufferCreate;
    h.buffer_read = &RdCompute::bufferRead;
    h.kernel_create = &RdCompute::kernelCreate;
    h.dispatch = &RdCompute::dispatch;
    h.release = &RdCompute::release;
    return h;
}

RdCompute::Entry* RdCompute::entry(SimGpuHandle handle)
{
    if (handle == 0 || handle > m_entries.size())
        return nullptr;
    Entry& e = m_entries[static_cast<std::size_t>(handle - 1)];
    return e.live ? &e : nullptr;
}

SimGpuHandle RdCompute::add(const Entry& e)
{
    m_entries.push_back(e);
    m_entries.back().live = true;
    return static_cast<SimGpuHandle>(m_entries.size());
}

void RdCompute::freeEntry(Entry& e)
{
    if (!e.live)
        return;
    if (e.pipeline.is_valid())
        m_device->free_rid(e.pipeline);
    if (e.shader.is_valid())
        m_device->free_rid(e.shader);
    if (e.buffer.is_valid())
        m_device->free_rid(e.buffer);
    e = Entry{};
}

SimGpuHandle RdCompute::bufferCreate(void* user, const void* data, size_t size)
{
    auto* self = static_cast<RdCompute*>(user);
    if (!self->m_device || !data || size == 0)
        return 0;
    Entry e;
    e.buffer = self->m_device->storage_buffer_create(static_cast<uint32_t>(size), toBytes(data, size));
    return e.buffer.is_valid() ? self->add(e) : 0;
}

int32_t RdCompute::bufferRead(void* user, SimGpuHandle buffer, void* out, size_t size)
{
    auto* self = static_cast<RdCompute*>(user);
    Entry* e = self->entry(buffer);
    if (!e || !e->buffer.is_valid() || !out)
        return 0;
    const PackedByteArray data = self->m_device->buffer_get_data(e->buffer);
    if (static_cast<size_t>(data.size()) < size)
        return 0;
    std::memcpy(out, data.ptr(), size);
    return 1;
}

SimGpuHandle RdCompute::kernelCreate(void* user, const char* name, const uint8_t* spirv, size_t spirvSize,
                                     uint32_t /*bindingCount: read from the SPIR-V by Godot*/)
{
    auto* self = static_cast<RdCompute*>(user);
    if (!self->m_device || !spirv || spirvSize == 0)
        return 0;
    Ref<RDShaderSPIRV> source;
    source.instantiate();
    source->set_stage_bytecode(RenderingDevice::SHADER_STAGE_COMPUTE, toBytes(spirv, spirvSize));
    Entry e;
    e.shader = self->m_device->shader_create_from_spirv(source, name ? String(name) : String("kernel"));
    if (!e.shader.is_valid())
        return 0;
    e.pipeline = self->m_device->compute_pipeline_create(e.shader);
    if (!e.pipeline.is_valid())
    {
        self->m_device->free_rid(e.shader);
        return 0;
    }
    return self->add(e);
}

int32_t RdCompute::dispatch(void* user, SimGpuHandle kernel, const SimGpuHandle* buffers, uint32_t bufferCount,
                            uint32_t gx, uint32_t gy, uint32_t gz)
{
    auto* self = static_cast<RdCompute*>(user);
    Entry* k = self->entry(kernel);
    if (!k || !k->pipeline.is_valid() || (bufferCount > 0 && !buffers))
        return 0;

    TypedArray<RDUniform> uniforms;
    for (uint32_t i = 0; i < bufferCount; ++i)
    {
        Entry* b = self->entry(buffers[i]);
        if (!b || !b->buffer.is_valid())
            return 0;
        Ref<RDUniform> u;
        u.instantiate();
        u->set_uniform_type(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER);
        u->set_binding(static_cast<int32_t>(i));
        u->add_id(b->buffer);
        uniforms.push_back(u);
    }
    // A uniform set per dispatch keeps the interface stateless. Cache them by buffer list if
    // this ever shows up in a profile.
    const RID set = self->m_device->uniform_set_create(uniforms, k->shader, 0);
    if (!set.is_valid())
        return 0;

    const int64_t list = self->m_device->compute_list_begin();
    self->m_device->compute_list_bind_compute_pipeline(list, k->pipeline);
    self->m_device->compute_list_bind_uniform_set(list, set, 0);
    self->m_device->compute_list_dispatch(list, gx, gy, gz);
    self->m_device->compute_list_end();
    self->m_device->submit();
    self->m_device->sync();
    self->m_device->free_rid(set);
    return 1;
}

void RdCompute::release(void* user, SimGpuHandle handle)
{
    auto* self = static_cast<RdCompute*>(user);
    if (Entry* e = self->entry(handle))
        self->freeEntry(*e);
}
