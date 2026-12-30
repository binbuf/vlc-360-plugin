#pragma once
// Frame sampling, seam alignment and equirectangular stitching.
// Ported from vr-theater-360 src/camera/camera_io.h and src/camera/import.cpp
// (MIT License, Copyright (c) 2027 binbuf). See third_party/ATTRIBUTION.md.
#include "projection.h"
#include "recording.h"

extern "C" {
#include <libavutil/frame.h>
#include <libavutil/pixfmt.h>
}

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <thread>
#include <vector>

namespace vlc360 {

template<bool KnownNV12 = false>
inline double sample(const AVFrame& f, int plane, Pixel p) {
    const int shift = plane ? 1 : 0;
    const bool nv12 = KnownNV12 || f.format == AV_PIX_FMT_NV12;
    const bool p010 = !KnownNV12 && f.format == AV_PIX_FMT_P010LE;
    const bool planar10 = !KnownNV12 && f.format == AV_PIX_FMT_YUV420P10LE;
    const bool interleaved = nv12 || p010;
    const double siting = plane && f.chroma_location == AVCHROMA_LOC_LEFT ? 0.5 : 0.0;
    const int cw = f.width >> shift;
    const int ch = f.height >> shift;
    const double x = std::clamp((p.x + siting + 0.5) / (1 << shift) - 0.5, 0.0, cw - 1.001);
    const double y = std::clamp((p.y + 0.5) / (1 << shift) - 0.5, 0.0, ch - 1.001);
    const int i = int(x), j = int(y);
    const double a = x - i, b = y - j;

    auto fetch = [&](int xx, int yy) -> double {
        if (interleaved) {
            if (plane == 0) {
                if (p010) {
                    const auto* row = reinterpret_cast<const std::uint16_t*>(
                        f.data[0] + yy * f.linesize[0]);
                    return double(row[xx] >> 6) * 0.25;
                }
                return f.data[0][yy * f.linesize[0] + xx];
            }
            const int stride = f.linesize[1];
            if (p010) {
                const auto* row = reinterpret_cast<const std::uint16_t*>(
                    f.data[1] + yy * stride);
                return double(row[xx * 2 + (plane == 2)] >> 6) * 0.25;
            }
            return f.data[1][yy * stride + xx * 2 + (plane == 2)];
        }
        if (planar10) {
            const auto* row = reinterpret_cast<const std::uint16_t*>(
                f.data[plane] + yy * f.linesize[plane]);
            return std::min(255.0, double(row[xx]) * 0.25);
        }
        return f.data[plane][yy * f.linesize[plane] + xx];
    };

    return (1 - b) * ((1 - a) * fetch(i, j) + a * fetch(i + 1, j))
         + b * ((1 - a) * fetch(i, j + 1) + a * fetch(i + 1, j + 1));
}

inline float luma_at(const AVFrame& f, int x, int y) {
    x = std::clamp(x, 0, f.width - 1);
    y = std::clamp(y, 0, f.height - 1);
    if (f.format == AV_PIX_FMT_P010LE) {
        const auto* line = f.data[0] + y * f.linesize[0];
        return float(line[2 * x + 1]); // high byte
    }
    if (f.format == AV_PIX_FMT_YUV420P10LE) {
        const auto* line = reinterpret_cast<const std::uint16_t*>(f.data[0] + y * f.linesize[0]);
        return float(line[x]) * 0.25f;
    }
    return float(f.data[0][y * f.linesize[0] + x]);
}

inline const Seam& align_seam(SeamMatcher& matcher, const Recording& rec,
                              const AVFrame& a, const AVFrame& b) {
    matcher.observe([&](int track, double x, double y) {
        const auto& frame = track ? b : a;
        return luma_at(frame,int(x*frame.width),int(y*frame.height));
    });
    const auto luma = [&](Pixel p) {
        const AVFrame& f = p.track ? b : a;
        return luma_at(f, int(p.x + 0.5), int(p.y + 0.5));
    };
    return matcher.match(rec.max, rec.osmo, [&](int row, auto& left, auto& right) {
        const int half = int(left.size() / 2);
        if (rec.max) {
            const int tile = (row % Seam::rows) / Seam::tile_rows;
            const double y = SeamMatcher::tile_y(row);
            for (int i = -half; i <= half; ++i) {
                const double x = (tile % 2 ? 2720 : 0) + 655.5
                               + std::clamp(i * 2.0, -31.5, 31.5);
                left[i + half] = luma({x, y, tile / 2});
                right[i + half] = luma({x + 64, y, tile / 2});
            }
            return;
        }
        const double angle = rec.osmo ? row * Seam::arc : SeamMatcher::patch_angle(row);
        const Ray center{std::cos(angle), std::sin(angle), 0};
        for (int track = 0; track < 2; ++track) {
            auto project = [&](double z) {
                const Ray ray = Seam::shift(center, z);
                return rec.osmo ? rec.osmo_lenses[track].project(ray, track)
                                : rec.lenses[track].project(ray, track);
            };
            const auto mid = project(0);
            const auto lo = project(-half * Seam::pitch);
            const auto hi = project(half * Seam::pitch);
            auto& values = track ? right : left;
            for (int i = -half; i <= half; ++i) {
                const double t = double(i) / half;
                const double u = t * (t - 1) * 0.5;
                const double v = t * (t + 1) * 0.5;
                const double x = mid.x + u * (lo.x - mid.x) + v * (hi.x - mid.x);
                const double y = mid.y + u * (lo.y - mid.y) + v * (hi.y - mid.y);
                values[i + half] = luma({x, y, track});
            }
        }
    }, [&](const Seam& field, int row, double d) {
        Pixel left{}, right{};
        if (rec.max) {
            const int tile = row / Seam::tile_rows;
            const double x = (tile % 2 ? 2720 : 0) + 655.5 + d;
            const double y = SeamMatcher::tile_y(row);
            const double weight = 1-Seam::smooth(std::abs(d)/128);
            const double shift = field.offset[row]*weight;
            const double arc = field.tangent[row]*weight;
            left = {x+shift,y+arc,tile/2};
            right = {x+64-shift,y-arc,tile/2};
        } else if (!rec.osmo) {
            const double angle = SeamMatcher::patch_angle(row);
            const Ray ray = Seam::shift({std::cos(angle),std::sin(angle),0},d);
            left = rec.lenses[0].project(field.aligned(ray,0,row),0);
            right = rec.lenses[1].project(field.aligned(ray,1,row),1);
        } else {
            return std::array<float,2>{};
        }
        const auto delta = [&](int plane) {
            return float(sample(right.track ? b : a,plane,right)-sample(left.track ? b : a,plane,left));
        };
        return std::array{delta(1),delta(2)};
    });
}

inline void refine_lenses(Recording& rec, const AVFrame& front, const AVFrame& rear) {
    refine_x4(rec.lenses, [&](Pixel p) {
        return sample(p.track ? rear : front, 0, p);
    });
}

// Convert a paired lens frame set into a limited-range BT.709 NV12 panorama.
inline void stitch_nv12(const Recording& rec, const AVFrame* const frames[2],
                        const Seam& seam, Ray gravity, int width, int height,
                        uint8_t* dst, bool level, const std::vector<Ray>& longitude,
                        int threads) {
    const bool full = frames[0]->color_range == AVCOL_RANGE_JPEG
                   || frames[0]->format == AV_PIX_FMT_YUVJ420P;
    const Horizon horizon(gravity);

    auto render = [&]<bool nv12>(int begin, int end) {
        for (int y = begin; y < end; ++y) {
            const double lat = std::numbers::pi * ((y + 0.5) / height - 0.5);
            const double c = std::cos(lat), s = std::sin(lat);
            const Ray right_c{horizon.right.x * c, horizon.right.y * c, horizon.right.z * c};
            const Ray down_s{horizon.down.x * s, horizon.down.y * s, horizon.down.z * s};
            const Ray forward_c{horizon.forward.x * c, horizon.forward.y * c, horizon.forward.z * c};
            uint8_t* yrow = dst + std::size_t(y) * width;
            uint8_t* uvrow = (y & 1) == 0
                ? dst + std::size_t(width) * height + std::size_t(y >> 1) * width
                : nullptr;

            for (int x = 0; x < width; ++x) {
                const Ray& lon = longitude[x];
                const Ray ray{
                    right_c.x * lon.x + down_s.x + forward_c.x * lon.z,
                    right_c.y * lon.x + down_s.y + forward_c.y * lon.z,
                    right_c.z * lon.x + down_s.z + forward_c.z * lon.z};
                const Footprint map = rec.max ? max_eac(ray, seam)
                                              : dual_lens(ray, rec.lenses, seam);
                auto evaluate = [&](int plane, double correction) -> double {
                    double pixel = sample<nv12>(*frames[map.first.track], plane, map.first);
                    if (map.blend > 0)
                        pixel += map.blend * (sample<nv12>(*frames[map.second.track], plane, map.second)
                                              - pixel);
                    pixel = std::clamp(pixel + correction, 0.0, 255.0);
                    if (full)
                        pixel = plane ? 128 + (pixel - 128) * 224 / 255
                                      : 16 + pixel * 219 / 255;
                    return std::clamp(pixel + 0.5, 0.0, 255.0);
                };
                yrow[x] = std::uint8_t(evaluate(0,map.luma));
                if (uvrow && (x & 1) == 0) {
                    uvrow[x] = std::uint8_t(evaluate(1,map.u));
                    uvrow[x + 1] = std::uint8_t(evaluate(2,map.v));
                }
            }
        }
    };

    // The hardware download has a known layout. Select the sampler once
    // per worker to avoid checking the pixel format for each bilinear tap.
    const bool both_nv12 = frames[0]->format == AV_PIX_FMT_NV12 && frames[1]->format == AV_PIX_FMT_NV12;
    auto process_rows = [&](int begin, int end) {
        if (both_nv12) render.template operator()<true>(begin,end);
        else render.template operator()<false>(begin,end);
    };
    if (threads <= 1) {
        process_rows(0, height);
        return;
    }
    const int workers = std::min(threads, height);
    std::vector<std::thread> pool;
    pool.reserve(workers - 1);
    for (int i = 1; i < workers; ++i) {
        const int begin = height * i / workers;
        const int end = height * (i + 1) / workers;
        pool.emplace_back(process_rows, begin, end);
    }
    process_rows(0, height / workers);
    for (auto& t : pool) t.join();
}

}  // namespace vlc360
