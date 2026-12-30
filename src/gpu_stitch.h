#pragma once
// Optional D3D11 shader stitching path. Samples hardware-decoded NV12 lens
// frames directly on the GPU and downloads limited-range NV12 panoramas.
#include "projection.h"
#include "recording.h"

#include <cstdint>
#include <string>

struct AVBufferRef;
struct AVFrame;

namespace vlc360 {

class GpuStitcher {
public:
    GpuStitcher();
    ~GpuStitcher();
    GpuStitcher(const GpuStitcher&) = delete;
    GpuStitcher& operator=(const GpuStitcher&) = delete;

    bool init(AVBufferRef* hw_device, int width, int height, bool is_max, std::string& error);
    void shutdown();
    bool available() const;
    bool stitch(const AVFrame* first, const AVFrame* second, const Recording& rec,
                const Seam& seam, Ray gravity, bool full, uint8_t* dst, std::string& error);

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

}  // namespace vlc360
