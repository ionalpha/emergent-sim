#pragma once

#include "sim/compute.h"

#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>

#include <vector>

// SimComputeHost on Godot: buffers and kernels on a local RenderingDevice. This is the only GPU
// code the Godot host has; what to create and dispatch is decided by the simulation library.
class RdCompute
{
public:
    RdCompute() = default;
    ~RdCompute();
    RdCompute(const RdCompute&) = delete;
    RdCompute& operator=(const RdCompute&) = delete;

    // Returns false and sets `error` if no compute-capable device is available.
    bool init(godot::String& error);
    godot::String deviceName() const;

    // Valid while this object lives.
    SimComputeHost host();

private:
    struct Entry
    {
        godot::RID buffer;   // set for buffers
        godot::RID shader;   // set for kernels, with pipeline
        godot::RID pipeline;
        bool live = false;
    };

    Entry* entry(SimGpuHandle handle);
    SimGpuHandle add(const Entry& e);
    void freeEntry(Entry& e);

    static SimGpuHandle bufferCreate(void* user, const void* data, size_t size);
    static int32_t bufferRead(void* user, SimGpuHandle buffer, void* out, size_t size);
    static SimGpuHandle kernelCreate(void* user, const char* name, const uint8_t* spirv, size_t spirvSize,
                                     uint32_t bindingCount);
    static int32_t dispatch(void* user, SimGpuHandle kernel, const SimGpuHandle* buffers, uint32_t bufferCount,
                            uint32_t gx, uint32_t gy, uint32_t gz);
    static void release(void* user, SimGpuHandle handle);

    godot::RenderingDevice* m_device = nullptr;
    std::vector<Entry> m_entries; // handle = index + 1
};
