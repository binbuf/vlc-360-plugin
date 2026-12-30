// VLC 3.x demux module for raw Insta360 X4 INSV and GoPro MAX .360 files.
// Decodes both lenses, stitches to equirectangular NV12, and lets VLC's
// built-in spherical renderer handle interactive 360 playback.
#include "compat.h"

#ifdef _WIN32
#include <d3d11.h>
#endif

#ifndef __PLUGIN__
#define __PLUGIN__ 1
#endif

#include <vlc_common.h>
#include <vlc_plugin.h>
#include <vlc_demux.h>
#include <vlc_block.h>
#include <vlc_es.h>
#include <vlc_meta.h>

#include "recording.h"
#include "projection.h"
#include "stitcher.h"
#include "gpu_stitch.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/hwcontext.h>
#ifdef _WIN32
#include <libavutil/hwcontext_d3d11va.h>
#endif
#include <libavutil/pixfmt.h>
}

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <exception>
#include <filesystem>
#include <fstream>
#include <limits>
#include <numbers>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using namespace vlc360;

#define CFG_PREFIX "insv360-"
#define WIDTH_TEXT N_("Output panorama width")
#define WIDTH_LONGTEXT N_("Stitched equirectangular output width in pixels (height is half). Default 3840.")
#define FOV_TEXT N_("Initial horizontal field of view")
#define FOV_LONGTEXT N_("Horizontal field of view in degrees when playback starts. Use Page Up and Page Down to zoom.")
#define LEVEL_TEXT N_("Level horizon")
#define LEVEL_LONGTEXT N_("Use the embedded gyro or GPMF gravity data to level the horizon.")
#define SEAM_TEXT N_("Seam correction")
#define SEAM_LONGTEXT N_("Estimate and correct the lens join from the current frame pair.")
#define HW_TEXT N_("Hardware decoding")
#define HW_LONGTEXT N_("Use D3D11VA hardware decoding when available, falling back to software HEVC.")
#define GPU_TEXT N_("GPU stitching")
#define GPU_LONGTEXT N_("Stitch hardware-decoded frames with a D3D11 shader when available.")
#define REFINE_TEXT N_("Refine X4 calibration")
#define REFINE_LONGTEXT N_("Refine the factory X4 lens pose from the first decoded frame pair.")
#define THREADS_TEXT N_("Stitch threads")
#define THREADS_LONGTEXT N_("Worker threads for panorama stitching. 0 selects all CPU cores.")

static int Open(vlc_object_t*);
static void Close(vlc_object_t*);

vlc_module_begin()
    set_shortname("INSV/360")
    set_description(N_("Insta360 X4 INSV and GoPro MAX .360 stitched 360 demuxer"))
    set_capability("demux", 300)
    set_category(CAT_INPUT)
    set_subcategory(SUBCAT_INPUT_DEMUX)
    set_callbacks(Open, Close)
    add_shortcut("insv360")
    add_integer(CFG_PREFIX "width", 3840, WIDTH_TEXT, WIDTH_LONGTEXT, false)
    add_integer_with_range(CFG_PREFIX "fov", 110, FIELD_OF_VIEW_DEGREES_MIN,
                           FIELD_OF_VIEW_DEGREES_MAX, FOV_TEXT, FOV_LONGTEXT, false)
    add_bool(CFG_PREFIX "level", true, LEVEL_TEXT, LEVEL_LONGTEXT, false)
    add_bool(CFG_PREFIX "seam", true, SEAM_TEXT, SEAM_LONGTEXT, false)
    add_bool(CFG_PREFIX "hw", true, HW_TEXT, HW_LONGTEXT, false)
    add_bool(CFG_PREFIX "gpu", true, GPU_TEXT, GPU_LONGTEXT, false)
    add_bool(CFG_PREFIX "refine", true, REFINE_TEXT, REFINE_LONGTEXT, false)
    add_integer(CFG_PREFIX "threads", 0, THREADS_TEXT, THREADS_LONGTEXT, false)
vlc_module_end()

namespace {
static bool load_ffmpeg_dlls(vlc_object_t* log) {
#ifdef _WIN32
    static bool attempted = false;
    static bool ok = false;
    if (attempted) return ok;
    attempted = true;
    const wchar_t* names[] = {
        L"avutil-61.dll", L"swresample-7.dll", L"swscale-10.dll",
        L"avcodec-63.dll", L"avformat-63.dll"
    };
    std::vector<std::wstring> dirs;
    wchar_t env[MAX_PATH]{};
    if (GetEnvironmentVariableW(L"INSV360_FFMPEG_DIR", env, MAX_PATH) > 0 &&
        GetEnvironmentVariableW(L"INSV360_FFMPEG_DIR", env, MAX_PATH) < MAX_PATH)
        dirs.emplace_back(env);
    wchar_t exe[MAX_PATH]{};
    const DWORD exeLen = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (exeLen > 0 && exeLen < MAX_PATH) {
        std::wstring d(exe, exeLen);
        const size_t slash = d.find_last_of(L"\\/");
        if (slash != std::wstring::npos) dirs.push_back(d.substr(0, slash));
    }
    HMODULE self = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&load_ffmpeg_dlls), &self)) {
        wchar_t path[MAX_PATH]{};
        const DWORD n = GetModuleFileNameW(self, path, MAX_PATH);
        if (n > 0 && n < MAX_PATH) {
            std::wstring d(path, n);
            const size_t slash = d.find_last_of(L"\\/");
            if (slash != std::wstring::npos) dirs.push_back(d.substr(0, slash));
        }
    }
    for (const auto& dir : dirs) {
        bool complete = true;
        for (const wchar_t* name : names) {
            const std::wstring full = dir + L"\\" + name;
            if (GetFileAttributesW(full.c_str()) == INVALID_FILE_ATTRIBUTES) {
                complete = false;
                break;
            }
        }
        if (!complete) continue;
        bool loaded = true;
        for (const wchar_t* name : names) {
            const std::wstring full = dir + L"\\" + name;
            HMODULE h = LoadLibraryExW(full.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
            if (!h) {
                msg_Warn(log, "insv360: cannot load %ls from %ls (error %lu)",
                         name, dir.c_str(), GetLastError());
                loaded = false;
                break;
            }
        }
        if (loaded) {
            msg_Info(log, "insv360: loaded FFmpeg runtime from %ls", dir.c_str());
            ok = true;
            return true;
        }
    }
    msg_Warn(log, "insv360: FFmpeg runtime DLLs not found (set INSV360_FFMPEG_DIR or install them beside vlc.exe)");
    return false;
#else
    (void)log;
    return true;
#endif
}
constexpr double kInf = std::numeric_limits<double>::infinity();

struct DecodedFrame {
    AVFrame* frame = nullptr;
    double pts = 0;
    bool full = false;
};

struct insv_sys_t {
    AVFormatContext* fmt = nullptr;
    AVPacket* pkt = nullptr;
    Recording rec;
    int vstream[2] = {-1, -1};
    int astream = -1;
    int mstream = -1;
    AVCodecContext* vdec[2] = {nullptr, nullptr};
    AVBufferRef* hw_device = nullptr;
    bool hw = false;
    bool hw_fallback_done = false;

    std::deque<DecodedFrame> lens[2];
    std::deque<AVPacket*> audio;

    bool read_eof = false;
    bool drained = false;
    bool failed = false;
    bool tail_logged = false;

    int width = 3840;
    int height = 1920;
    int threads = 4;
    bool level_horizon = true;
    bool seam_enabled = true;
    bool hw_preferred = true;
    bool gpu_preferred = true;
    bool refine_enabled = true;
    bool use_gpu = false;
    std::unique_ptr<GpuStitcher> gpu;
    double gpu_ms = 0;
    double transfer_ms = 0;

    double duration = 0;
    double fps = 30000.0 / 1001.0;
    double skip_before = -1e9;
    int64_t cur_us = 0;
    int64_t last_pcr_us = -1;
    bool refined = false;
    bool missing_gravity_logged = false;
    bool missing_gravity = false;

    SeamMatcher matcher;
    std::vector<Ray> longitude;

    es_out_id_t* ves = nullptr;
    es_out_id_t* aes = nullptr;
    int64_t frames_emitted = 0;
    int64_t audio_emitted = 0;
    int64_t start_ticks = 0;
    double open_ms = 0;
    double refine_ms = 0;
    double seam_ms = 0;
    double stitch_ms = 0;
    double read_ms = 0;
    double audio_ms = 0;
};

static inline vlc_tick_t to_tick(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0) seconds = 0;
    return VLC_TS_0 + (vlc_tick_t)std::llround(seconds * 1e6);
}

static double packet_seconds(const AVPacket* pkt, AVRational tb) {
    int64_t ts = pkt->pts != AV_NOPTS_VALUE ? pkt->pts : pkt->dts;
    if (ts == AV_NOPTS_VALUE) return std::numeric_limits<double>::quiet_NaN();
    return double(ts) * av_q2d(tb);
}

static void free_frame(DecodedFrame& df) {
    if (df.frame) av_frame_free(&df.frame);
}

static void clear_queues(insv_sys_t* s) {
    for (auto& q : s->lens) {
        for (auto& f : q) free_frame(f);
        q.clear();
    }
    for (auto* p : s->audio) av_packet_free(&p);
    s->audio.clear();
}

static void close_decoders(insv_sys_t* s) {
    for (auto& dec : s->vdec) {
        if (dec) avcodec_free_context(&dec);
    }
    if (s->hw_device) av_buffer_unref(&s->hw_device);
    s->hw = false;
}

static void destroy_sys(insv_sys_t* s) {
    if (!s) return;
    clear_queues(s);
    if (s->gpu) {
        s->gpu->shutdown();
        s->gpu.reset();
    }
    s->use_gpu = false;
    close_decoders(s);
    if (s->pkt) av_packet_free(&s->pkt);
    if (s->fmt) avformat_close_input(&s->fmt);
    delete s;
}

static enum AVPixelFormat get_hw_format(AVCodecContext*, const enum AVPixelFormat* fmts) {
#ifdef _WIN32
    for (const enum AVPixelFormat* p = fmts; *p != AV_PIX_FMT_NONE; ++p) {
        if (*p == AV_PIX_FMT_D3D11) return *p;
    }
#endif
    return fmts[0];
}

static bool open_one_decoder(insv_sys_t* s, int lens, bool hw, vlc_object_t* log) {
    const AVStream* st = s->fmt->streams[s->vstream[lens]];
    const AVCodec* codec = avcodec_find_decoder(AV_CODEC_ID_HEVC);
    if (!codec) {
        msg_Err(log, "insv360: HEVC decoder unavailable");
        return false;
    }
    AVCodecContext* dec = avcodec_alloc_context3(codec);
    if (!dec) return false;
    int pr = avcodec_parameters_to_context(dec, st->codecpar);
    if (pr < 0) {
        avcodec_free_context(&dec);
        return false;
    }
    dec->pkt_timebase = st->time_base;
    if (hw) {
        dec->get_format = get_hw_format;
        dec->hw_device_ctx = av_buffer_ref(s->hw_device);
    } else {
        dec->thread_count = std::clamp(s->threads / 2, 2, 6);
    }
    int r = avcodec_open2(dec, codec, nullptr);
    if (r < 0) {
        char err[AV_ERROR_MAX_STRING_SIZE]{};
        av_strerror(r, err, sizeof(err));
        msg_Warn(log, "insv360: cannot open HEVC decoder (%s): %s", hw ? "D3D11VA" : "software", err);
        avcodec_free_context(&dec);
        return false;
    }
    s->vdec[lens] = dec;
    return true;
}

static bool open_decoders(insv_sys_t* s, bool try_hw, vlc_object_t* log) {
#ifdef _WIN32
    if (try_hw) {
        if (av_hwdevice_ctx_create(&s->hw_device, AV_HWDEVICE_TYPE_D3D11VA,
                                   nullptr, nullptr, 0) >= 0) {
            auto* dev_ctx = reinterpret_cast<AVHWDeviceContext*>(s->hw_device->data);
            if (dev_ctx && dev_ctx->hwctx) {
                auto* d3d = reinterpret_cast<AVD3D11VADeviceContext*>(dev_ctx->hwctx);
                d3d->BindFlags |= D3D11_BIND_SHADER_RESOURCE;
            }
            if (open_one_decoder(s, 0, true, log) && open_one_decoder(s, 1, true, log)) {
                s->hw = true;
                msg_Info(log, "insv360: using D3D11VA hardware HEVC decoding");
                return true;
            }
            for (auto& dec : s->vdec) {
                if (dec) avcodec_free_context(&dec);
            }
            if (s->hw_device) av_buffer_unref(&s->hw_device);
        } else {
            msg_Warn(log, "insv360: D3D11VA device unavailable, using software HEVC decoding");
        }
    }
#else
    (void)try_hw;
#endif
    if (!open_one_decoder(s, 0, false, log) || !open_one_decoder(s, 1, false, log)) {
        for (auto& dec : s->vdec) {
            if (dec) avcodec_free_context(&dec);
        }
        return false;
    }
    s->hw = false;
    msg_Info(log, "insv360: using software HEVC decoding");
    return true;
}

static bool receive_frames(insv_sys_t* s, int lens, vlc_object_t* log) {
    AVCodecContext* dec = s->vdec[lens];
    const AVStream* st = s->fmt->streams[s->vstream[lens]];
    for (;;) {
        AVFrame* raw = av_frame_alloc();
        if (!raw) return false;
        int r = avcodec_receive_frame(dec, raw);
        if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) {
            av_frame_free(&raw);
            return true;
        }
        if (r < 0) {
            char err[AV_ERROR_MAX_STRING_SIZE]{};
            av_strerror(r, err, sizeof(err));
            msg_Err(log, "insv360: HEVC decode failed on lens %d: %s", lens, err);
            av_frame_free(&raw);
            return false;
        }
        if (raw->decode_error_flags) {
            msg_Warn(log, "insv360: skipping corrupted frame on lens %d", lens);
            av_frame_free(&raw);
            continue;
        }
        int64_t ts = raw->best_effort_timestamp != AV_NOPTS_VALUE
                   ? raw->best_effort_timestamp : raw->pts;
        if (ts == AV_NOPTS_VALUE) {
            msg_Err(log, "insv360: missing frame timestamp on lens %d", lens);
            av_frame_free(&raw);
            return false;
        }
        const double pts = double(ts) * av_q2d(st->time_base);
        const bool full = raw->color_range == AVCOL_RANGE_JPEG
                       || st->codecpar->color_range == AVCOL_RANGE_JPEG
                       || raw->format == AV_PIX_FMT_YUVJ420P;
        AVFrame* use = raw;
        if (raw->hw_frames_ctx && !s->use_gpu) {
            AVFrame* cpu = av_frame_alloc();
            if (!cpu) {
                av_frame_free(&raw);
                return false;
            }
            int tr = av_hwframe_transfer_data(cpu, raw, 0);
            if (tr < 0) {
                char err[AV_ERROR_MAX_STRING_SIZE]{};
                av_strerror(tr, err, sizeof(err));
                msg_Err(log, "insv360: cannot download hardware frame: %s", err);
                av_frame_free(&cpu);
                av_frame_free(&raw);
                return false;
            }
            cpu->color_range = full ? AVCOL_RANGE_JPEG : AVCOL_RANGE_MPEG;
            cpu->colorspace = raw->colorspace;
            cpu->color_primaries = raw->color_primaries;
            cpu->color_trc = raw->color_trc;
            cpu->chroma_location = raw->chroma_location;
            cpu->best_effort_timestamp = raw->best_effort_timestamp;
            cpu->pts = raw->pts;
            use = cpu;
            av_frame_free(&raw);
        }
        if (pts < s->skip_before) {
            av_frame_free(&use);
            continue;
        }
        if (s->lens[lens].size() >= 64) {
            msg_Err(log, "insv360: lens %d frame queue overflow", lens);
            av_frame_free(&use);
            return false;
        }
        s->lens[lens].push_back({use, pts, full});
    }
}

static bool drain_decoder(insv_sys_t* s, int lens, vlc_object_t* log) {
    int r = avcodec_send_packet(s->vdec[lens], nullptr);
    if (r < 0 && r != AVERROR_EOF) {
        char err[AV_ERROR_MAX_STRING_SIZE]{};
        av_strerror(r, err, sizeof(err));
        msg_Err(log, "insv360: HEVC drain failed on lens %d: %s", lens, err);
        return false;
    }
    return receive_frames(s, lens, log);
}

static bool read_one_packet(insv_sys_t* s, vlc_object_t* log) {
    if (s->read_eof) return true;
    int r = av_read_frame(s->fmt, s->pkt);
    if (r == AVERROR_EOF) {
        s->read_eof = true;
        s->drained = true;
        bool ok = drain_decoder(s, 0, log);
        ok = drain_decoder(s, 1, log) && ok;
        return ok;
    }
    if (r < 0) {
        char err[AV_ERROR_MAX_STRING_SIZE]{};
        av_strerror(r, err, sizeof(err));
        msg_Err(log, "insv360: read error: %s", err);
        s->failed = true;
        return false;
    }
    const int idx = s->pkt->stream_index;
    if (idx == s->vstream[0] || idx == s->vstream[1]) {
        const int lens = idx == s->vstream[0] ? 0 : 1;
        int sr = avcodec_send_packet(s->vdec[lens], s->pkt);
        av_packet_unref(s->pkt);
        if (sr < 0 && sr != AVERROR(EAGAIN)) {
            char err[AV_ERROR_MAX_STRING_SIZE]{};
            av_strerror(sr, err, sizeof(err));
            msg_Warn(log, "insv360: send packet failed on lens %d: %s", lens, err);
            return false;
        }
        return receive_frames(s, lens, log);
    }
    if (idx == s->astream) {
        const AVRational tb = s->fmt->streams[idx]->time_base;
        const double t = packet_seconds(s->pkt, tb);
        const double dur = s->pkt->duration > 0 ? double(s->pkt->duration) * av_q2d(tb) : 0.0;
        if (!std::isnan(t) && t + dur > s->skip_before && s->pkt->size > 0) {
            AVPacket* clone = av_packet_clone(s->pkt);
            if (!clone) {
                av_packet_unref(s->pkt);
                return false;
            }
            s->audio.push_back(clone);
        }
        av_packet_unref(s->pkt);
        return true;
    }
    av_packet_unref(s->pkt);
    return true;
}

static bool pair_ready(insv_sys_t* s, double& time) {
    while (!s->lens[0].empty() && !s->lens[1].empty()) {
        const double a = s->lens[0].front().pts;
        const double b = s->lens[1].front().pts;
        if (std::abs(a - b) * s->fps <= 0.5) {
            time = a;
            return true;
        }
        if (a < b) {
            free_frame(s->lens[0].front());
            s->lens[0].pop_front();
        } else {
            free_frame(s->lens[1].front());
            s->lens[1].pop_front();
        }
    }
    return false;
}

static double audio_pts(insv_sys_t* s) {
    if (s->audio.empty()) return kInf;
    const double t = packet_seconds(s->audio.front(), s->fmt->streams[s->astream]->time_base);
    return std::isnan(t) ? 0.0 : std::max(0.0, t);
}

static block_t* make_audio_block(insv_sys_t* s) {
    if (s->audio.empty()) return nullptr;
    AVPacket* pkt = s->audio.front();
    s->audio.pop_front();
    const AVRational tb = s->fmt->streams[s->astream]->time_base;
    double t = packet_seconds(pkt, tb);
    if (std::isnan(t) || t < 0) t = 0;
    block_t* b = block_Alloc(std::size_t(pkt->size));
    if (!b) {
        av_packet_free(&pkt);
        return nullptr;
    }
    std::memcpy(b->p_buffer, pkt->data, std::size_t(pkt->size));
    b->i_pts = b->i_dts = to_tick(t);
    if (pkt->duration > 0) b->i_length = to_tick(double(pkt->duration) * av_q2d(tb)) - VLC_TS_0;
    b->i_flags = 0;
    av_packet_free(&pkt);
    s->cur_us = std::max(s->cur_us, int64_t(std::llround(t * 1e6)));
    ++s->audio_emitted;
    return b;
}

static AVFrame* download_cpu_frame(const AVFrame* src, bool full, std::string& error) {
    AVFrame* cpu = av_frame_alloc();
    if (!cpu) {
        error = "out of memory";
        return nullptr;
    }
    int tr = av_hwframe_transfer_data(cpu, src, 0);
    if (tr < 0) {
        char err[AV_ERROR_MAX_STRING_SIZE]{};
        av_strerror(tr, err, sizeof(err));
        error = std::string("cannot download hardware frame: ") + err;
        av_frame_free(&cpu);
        return nullptr;
    }
    cpu->color_range = full ? AVCOL_RANGE_JPEG : AVCOL_RANGE_MPEG;
    cpu->colorspace = src->colorspace;
    cpu->color_primaries = src->color_primaries;
    cpu->color_trc = src->color_trc;
    cpu->chroma_location = src->chroma_location;
    cpu->best_effort_timestamp = src->best_effort_timestamp;
    cpu->pts = src->pts;
    return cpu;
}

static bool ensure_cpu_frame(DecodedFrame& df, std::string& error) {
#ifdef _WIN32
    if (!df.frame || df.frame->format != AV_PIX_FMT_D3D11) return true;
#else
    if (!df.frame || !df.frame->hw_frames_ctx) return true;
#endif
    AVFrame* cpu = download_cpu_frame(df.frame, df.full, error);
    if (!cpu) return false;
    av_frame_free(&df.frame);
    df.frame = cpu;
    return true;
}

static block_t* make_video_block(insv_sys_t* s, double time, vlc_object_t* log) {
    if (!pair_ready(s, time)) return nullptr;
    DecodedFrame first = s->lens[0].front();
    DecodedFrame second = s->lens[1].front();
    s->lens[0].pop_front();
    s->lens[1].pop_front();
    AVFrame* frames[2] = {first.frame, second.frame};
    AVFrame* cpuFrames[2] = {nullptr, nullptr};
#ifdef _WIN32
    const bool hwFrames = frames[0]->format == AV_PIX_FMT_D3D11 &&
                          frames[1]->format == AV_PIX_FMT_D3D11;
#else
    const bool hwFrames = false;
#endif
    const bool needAnalysisCpu = s->use_gpu && hwFrames && (!s->refined || s->seam_enabled);
    if (needAnalysisCpu) {
        auto t0 = std::chrono::steady_clock::now();
        std::string error;
        cpuFrames[0] = download_cpu_frame(frames[0], first.full, error);
        if (cpuFrames[0]) cpuFrames[1] = download_cpu_frame(frames[1], second.full, error);
        if (!cpuFrames[0] || !cpuFrames[1]) {
            msg_Err(log, "insv360: %s", error.c_str());
            av_frame_free(&cpuFrames[0]);
            av_frame_free(&cpuFrames[1]);
            free_frame(first);
            free_frame(second);
            return nullptr;
        }
        s->transfer_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    }
    const AVFrame* analysis[2] = {
        cpuFrames[0] ? cpuFrames[0] : frames[0],
        cpuFrames[1] ? cpuFrames[1] : frames[1]
    };

    if (!s->refined) {
        if (!s->rec.max && !s->rec.osmo && s->refine_enabled) {
            auto t0 = std::chrono::steady_clock::now();
            try {
                refine_lenses(s->rec, *analysis[0], *analysis[1]);
            } catch (const std::exception& e) {
                msg_Warn(log, "insv360: calibration refinement skipped: %s", e.what());
            }
            s->refine_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        }
        s->refined = true;
    }

    Seam empty_seam{};
    const Seam* seam = &empty_seam;
    if (s->seam_enabled) {
        auto t0 = std::chrono::steady_clock::now();
        try {
            seam = &align_seam(s->matcher, s->rec, *analysis[0], *analysis[1]);
        } catch (const std::exception& e) {
            msg_Warn(log, "insv360: seam estimation skipped: %s", e.what());
            seam = &empty_seam;
        }
        s->seam_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    }

    Ray gravity{0, 1, 0};
    if (s->level_horizon && !s->rec.gravity.empty()) {
        const int index = int(std::llround(time * s->rec.fps));
        const size_t i = std::size_t(std::clamp(index, 0, int(s->rec.gravity.size()) - 1));
        gravity = s->rec.gravity[i];
    } else if (s->level_horizon && !s->missing_gravity_logged) {
        s->missing_gravity_logged = true;
        s->missing_gravity = true;
        msg_Warn(log, "insv360: no horizon motion data, playing unlevelled");
    }

    block_t* b = block_Alloc(std::size_t(s->width) * s->height * 3 / 2);
    if (b) {
        bool gpu_ok = false;
        if (s->use_gpu && s->gpu && hwFrames) {
            std::string error;
            auto t0 = std::chrono::steady_clock::now();
            gpu_ok = s->gpu->stitch(frames[0], frames[1], s->rec, *seam, gravity,
                                    first.full, b->p_buffer, error);
            s->gpu_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (!gpu_ok) {
                msg_Warn(log, "insv360: GPU stitching failed (%s), using CPU", error.c_str());
                s->use_gpu = false;
                s->gpu->shutdown();
            }
        } else if (s->use_gpu && !hwFrames) {
            s->use_gpu = false;
        }
        if (!gpu_ok) {
            std::string error;
            const AVFrame* cframes[2] = {nullptr, nullptr};
            if (cpuFrames[0] && cpuFrames[1]) {
                cframes[0] = cpuFrames[0];
                cframes[1] = cpuFrames[1];
            } else if (ensure_cpu_frame(first, error) && ensure_cpu_frame(second, error)) {
                cframes[0] = first.frame;
                cframes[1] = second.frame;
            } else {
                msg_Err(log, "insv360: %s", error.c_str());
                block_Release(b);
                b = nullptr;
            }
            if (b) {
                auto t0 = std::chrono::steady_clock::now();
                stitch_nv12(s->rec, cframes, *seam, gravity, s->width, s->height,
                            b->p_buffer, s->level_horizon && !s->rec.gravity.empty(),
                            s->longitude, s->threads);
                s->stitch_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            }
        }
        if (b) {
            b->i_pts = b->i_dts = to_tick(time);
            b->i_length = (vlc_tick_t)std::llround(1e6 / s->fps);
            b->i_flags = BLOCK_FLAG_TYPE_I;
            s->cur_us = std::max(s->cur_us, int64_t(std::llround(time * 1e6)));
            ++s->frames_emitted;
        }
    }
    av_frame_free(&cpuFrames[0]);
    av_frame_free(&cpuFrames[1]);
    free_frame(first);
    free_frame(second);
    return b;
}

static bool seek_to(insv_sys_t* s, double target, vlc_object_t* log) {
    if (!s->fmt) return false;
    target = std::clamp(target, 0.0, std::max(0.0, s->duration - 1.0 / s->fps));
    clear_queues(s);
    for (auto& dec : s->vdec) {
        if (dec) avcodec_flush_buffers(dec);
    }
    s->matcher.reset();
    s->read_eof = false;
    s->drained = false;
    s->failed = false;
    s->tail_logged = false;
    s->skip_before = target <= 0.5 / s->fps ? -1e9 : target - 0.5 / s->fps;
    const AVRational tb = s->fmt->streams[s->vstream[0]]->time_base;
    const int64_t ts = (int64_t)std::llround(target / av_q2d(tb));
    int r = av_seek_frame(s->fmt, s->vstream[0], ts, AVSEEK_FLAG_BACKWARD);
    if (r < 0) {
        char err[AV_ERROR_MAX_STRING_SIZE]{};
        av_strerror(r, err, sizeof(err));
        msg_Warn(log, "insv360: seek to %.3fs failed: %s", target, err);
        return false;
    }
    s->cur_us = int64_t(std::llround(target * 1e6));
    s->last_pcr_us = -1;
    msg_Dbg(log, "insv360: seek to %.3fs", target);
    return true;
}

static bool fallback_to_software(insv_sys_t* s, vlc_object_t* log) {
    if (!s->hw || s->hw_fallback_done) return false;
    s->hw_fallback_done = true;
    msg_Warn(log, "insv360: hardware decoding failed, falling back to software");
    const double target = std::max(0.0, double(s->cur_us) / 1e6);
    clear_queues(s);
    if (s->gpu) {
        s->gpu->shutdown();
        s->gpu.reset();
    }
    s->use_gpu = false;
    close_decoders(s);
    if (!open_decoders(s, false, log)) return false;
    s->skip_before = target <= 0.5 / s->fps ? -1e9 : target - 0.5 / s->fps;
    s->read_eof = false;
    s->drained = false;
    s->matcher.reset();
    const AVRational tb = s->fmt->streams[s->vstream[0]]->time_base;
    const int64_t ts = (int64_t)std::llround(target / av_q2d(tb));
    av_seek_frame(s->fmt, s->vstream[0], ts, AVSEEK_FLAG_BACKWARD);
    return true;
}

static int send_block(demux_t* d, es_out_id_t* es, block_t* b) {
    insv_sys_t* s = reinterpret_cast<insv_sys_t*>(d->p_sys);
    const int64_t pcr = b->i_pts;
    if (pcr >= VLC_TS_0) {
        const int64_t us = pcr - VLC_TS_0;
        if (us >= s->last_pcr_us) {
            s->last_pcr_us = us;
            es_out_SetPCR(d->out, pcr);
        }
    }
    es_out_Send(d->out, es, b);
    return VLC_DEMUXER_SUCCESS;
}

static int Demux(demux_t* d) {
    insv_sys_t* s = reinterpret_cast<insv_sys_t*>(d->p_sys);
    if (!s) return VLC_DEMUXER_EGENERIC;
    for (int guard = 0; guard < 100000; ++guard) {
        if (s->failed) {
            if (s->hw && fallback_to_software(s, VLC_OBJECT(d))) continue;
            return VLC_DEMUXER_EGENERIC;
        }
        double vtime = 0;
        const bool has_v = pair_ready(s, vtime);
        const bool has_a = !s->audio.empty();
        if (has_v || has_a) {
            const double at = has_a ? audio_pts(s) : kInf;
            if (has_a && (!has_v || at <= vtime)) {
                block_t* b = make_audio_block(s);
                if (!b) return VLC_DEMUXER_EGENERIC;
                return send_block(d, s->aes, b);
            }
            block_t* b = make_video_block(s, vtime, VLC_OBJECT(d));
            if (!b) return VLC_DEMUXER_EGENERIC;
            return send_block(d, s->ves, b);
        }
        if (s->read_eof) {
            if (!s->lens[0].empty() || !s->lens[1].empty()) {
                if (!s->tail_logged) {
                    s->tail_logged = true;
                    msg_Dbg(VLC_OBJECT(d), "insv360: discarding unmatched tail frames (%zu/%zu)",
                            s->lens[0].size(), s->lens[1].size());
                }
                clear_queues(s);
            }
            return VLC_DEMUXER_EOF;
        }
        auto tr0 = std::chrono::steady_clock::now();
        const bool read_ok = read_one_packet(s, VLC_OBJECT(d));
        s->read_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tr0).count();
        if (!read_ok) {
            if (s->hw && fallback_to_software(s, VLC_OBJECT(d))) continue;
            s->failed = true;
            return VLC_DEMUXER_EGENERIC;
        }
    }
    return VLC_DEMUXER_EGENERIC;
}

static int Control(demux_t* d, int query, va_list args) {
    insv_sys_t* s = reinterpret_cast<insv_sys_t*>(d->p_sys);
    switch (query) {
    case DEMUX_CAN_SEEK: {
        bool* can = va_arg(args, bool*);
        *can = true;
        return VLC_SUCCESS;
    }
    case DEMUX_CAN_PAUSE: {
        bool* can = va_arg(args, bool*);
        *can = true;
        return VLC_SUCCESS;
    }
    case DEMUX_CAN_CONTROL_PACE: {
        bool* can = va_arg(args, bool*);
        *can = true;
        return VLC_SUCCESS;
    }
    case DEMUX_GET_PTS_DELAY: {
        int64_t* delay = va_arg(args, int64_t*);
        *delay = DEFAULT_PTS_DELAY;
        return VLC_SUCCESS;
    }
    case DEMUX_GET_LENGTH: {
        int64_t* len = va_arg(args, int64_t*);
        *len = (int64_t)std::llround(s->duration * 1e6);
        return VLC_SUCCESS;
    }
    case DEMUX_GET_TIME: {
        int64_t* t = va_arg(args, int64_t*);
        *t = s->cur_us;
        return VLC_SUCCESS;
    }
    case DEMUX_GET_POSITION: {
        double* pos = va_arg(args, double*);
        *pos = s->duration > 0 ? std::clamp(double(s->cur_us) / 1e6 / s->duration, 0.0, 1.0) : 0.0;
        return VLC_SUCCESS;
    }
    case DEMUX_SET_TIME: {
        const int64_t t = va_arg(args, int64_t);
        (void)va_arg(args, int); // b_precise
        return seek_to(s, double(t) / 1e6, VLC_OBJECT(d)) ? VLC_SUCCESS : VLC_EGENERIC;
    }
    case DEMUX_SET_POSITION: {
        const double pos = va_arg(args, double);
        (void)va_arg(args, int); // b_precise
        return seek_to(s, pos * s->duration, VLC_OBJECT(d)) ? VLC_SUCCESS : VLC_EGENERIC;
    }
    case DEMUX_SET_PAUSE_STATE:
        return VLC_SUCCESS;
    case DEMUX_SET_ES:
    case DEMUX_SET_GROUP:
        return VLC_SUCCESS;
    case DEMUX_GET_META: {
        vlc_meta_t* meta = va_arg(args, vlc_meta_t*);
        if (!meta || !d->psz_file) return VLC_EGENERIC;
        const char* base = strrchr(d->psz_file, '\\');
        if (!base) base = strrchr(d->psz_file, '/');
        vlc_meta_SetTitle(meta, base ? base + 1 : d->psz_file);
        return VLC_SUCCESS;
    }
    default:
        return VLC_EGENERIC;
    }
}

static std::filesystem::path utf8_path(const char* s) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s)));
}

static bool read_header_signature(const char* path, bool max, vlc_object_t* log) {
    std::ifstream raw(utf8_path(path), std::ios::binary);
    char header[12]{};
    if (!raw.read(header, sizeof(header))) return false;
    const std::string_view brand(header + 4, 8);
    const std::string_view expected = max ? "ftypmp41" : "ftypavc1";
    if (brand != expected) {
        msg_Dbg(log, "insv360: unexpected file signature for %s", max ? ".360" : ".insv");
        return false;
    }
    return true;
}

static bool load_max_gravity(insv_sys_t* s, vlc_object_t* log) {
    const auto* fw = av_dict_get(s->fmt->metadata, "firmware", nullptr, 0);
    if (!fw || !std::string_view(fw->value).starts_with("H19.")) {
        msg_Warn(log, "insv360: requires GoPro MAX H19 .360 with GPMF metadata");
        return false;
    }
    if (s->mstream < 0) {
        msg_Warn(log, "insv360: GPMF motion stream not found");
        return false;
    }
    for (unsigned i = 0; i < s->fmt->nb_streams; ++i) {
        s->fmt->streams[i]->discard = int(i) == s->mstream ? AVDISCARD_DEFAULT : AVDISCARD_ALL;
    }
    bool ok = true;
    while (true) {
        int r = av_read_frame(s->fmt, s->pkt);
        if (r < 0) break;
        if (s->pkt->stream_index == s->mstream) {
            try {
                Bytes data{s->pkt->data, std::size_t(s->pkt->size)};
                s->rec.read_gravity(data);
            } catch (const std::exception& e) {
                msg_Warn(log, "insv360: invalid GPMF gravity: %s", e.what());
                ok = false;
            }
        }
        av_packet_unref(s->pkt);
        if (!ok) break;
    }
    for (unsigned i = 0; i < s->fmt->nb_streams; ++i) {
        s->fmt->streams[i]->discard = AVDISCARD_DEFAULT;
    }
    if (!ok) return false;
    if (s->rec.gravity.empty() ||
        std::abs(double(s->rec.gravity.size()) - s->rec.duration * s->rec.fps) > 32) {
        msg_Warn(log, "insv360: incomplete GPMF gravity data");
        return false;
    }
    if (av_seek_frame(s->fmt, s->vstream[0], 0, AVSEEK_FLAG_BACKWARD) < 0) {
        msg_Warn(log, "insv360: cannot rewind after reading GPMF");
        return false;
    }
    return true;
}

}  // namespace

static int Open(vlc_object_t* obj) {
    const auto open_start = std::chrono::steady_clock::now();
    demux_t* d = reinterpret_cast<demux_t*>(obj);
    if (!d->psz_file) return VLC_EGENERIC;
    if (d->b_preparsing) return VLC_EGENERIC;
    const char* ext = strrchr(d->psz_file, '.');
    if (!ext) return VLC_EGENERIC;
    const bool max = !strcasecmp(ext, ".360");
    const bool insv = !strcasecmp(ext, ".insv");
    if (!max && !insv) return VLC_EGENERIC;
    if (!load_ffmpeg_dlls(obj)) return VLC_EGENERIC;
    if (!read_header_signature(d->psz_file, max, obj)) return VLC_EGENERIC;

    insv_sys_t* s = new (std::nothrow) insv_sys_t();
    if (!s) return VLC_ENOMEM;
    s->rec.max = max;
    s->rec.osmo = false;

    auto fail = [&](const char* reason) -> int {
        msg_Warn(obj, "insv360: %s", reason);
        destroy_sys(s);
        return VLC_EGENERIC;
    };

    if (avformat_open_input(&s->fmt, d->psz_file, nullptr, nullptr) < 0)
        return fail("cannot open camera recording with FFmpeg");
    if (avformat_find_stream_info(s->fmt, nullptr) < 0)
        return fail("cannot read camera streams");
    s->pkt = av_packet_alloc();
    if (!s->pkt) return fail("out of memory");

    int lenses = 0;
    for (unsigned i = 0; i < s->fmt->nb_streams; ++i) {
        const AVStream* st = s->fmt->streams[i];
        const AVCodecParameters* par = st->codecpar;
        if (par->codec_id == AV_CODEC_ID_AAC && par->ch_layout.nb_channels == 2 && s->astream < 0)
            s->astream = int(i);
        if (par->codec_tag == MKTAG('g', 'p', 'm', 'd'))
            s->mstream = int(i);
        if (par->codec_type != AVMEDIA_TYPE_VIDEO ||
            (st->disposition & AV_DISPOSITION_ATTACHED_PIC))
            continue;
        if (lenses >= 2 || par->codec_id != AV_CODEC_ID_HEVC ||
            par->width != (max ? 4096 : 3840) || par->height != (max ? 1344 : 3840)) {
            return fail("unsupported camera model or resolution (requires X4 8K INSV or MAX 5.6K .360)");
        }
        const double length = st->duration * av_q2d(st->time_base);
        const double rate = av_q2d(st->r_frame_rate);
        if (std::abs(rate - 30000.0 / 1001.0) > 0.001 || !(length > 0 && length < 43200) ||
            (st->start_time != 0 && st->start_time != AV_NOPTS_VALUE)) {
            return fail("unsupported camera frame timing");
        }
        if (lenses && std::abs(length - s->rec.duration) >= 0.05)
            return fail("camera tracks have different durations");
        s->rec.fps = rate;
        s->rec.duration = length;
        s->vstream[lenses] = int(i);
        s->rec.video[lenses] = int(i);
        ++lenses;
    }
    if (lenses != 2) return fail("both lenses must be in one recording");
    if (s->astream < 0) return fail("no stereo AAC track found");
    s->duration = s->rec.duration;
    s->fps = s->rec.fps;

    try {
        if (max) {
            if (!load_max_gravity(s, obj)) return fail("cannot load MAX gravity metadata");
        } else {
            s->rec.read_x4(utf8_path(d->psz_file));
        }
    } catch (const std::exception& e) {
        msg_Warn(obj, "insv360: %s", e.what());
        destroy_sys(s);
        return VLC_EGENERIC;
    }

    int width = var_InheritInteger(obj, CFG_PREFIX "width");
    width = std::clamp(width, 512, 7680) & ~1;
    s->width = width;
    s->height = width / 2;
    s->level_horizon = var_InheritBool(obj, CFG_PREFIX "level");
    s->seam_enabled = var_InheritBool(obj, CFG_PREFIX "seam");
    s->hw_preferred = var_InheritBool(obj, CFG_PREFIX "hw");
    s->gpu_preferred = var_InheritBool(obj, CFG_PREFIX "gpu");
    s->refine_enabled = var_InheritBool(obj, CFG_PREFIX "refine");
    s->threads = var_InheritInteger(obj, CFG_PREFIX "threads");
    if (s->threads <= 0) {
        s->threads = int(std::thread::hardware_concurrency());
        if (s->threads <= 0) s->threads = 4;
        s->threads = std::clamp(s->threads, 1, 32);
    }
    s->longitude.resize(std::size_t(s->width));
    for (int i = 0; i < s->width; ++i) {
        const double angle = 2 * std::numbers::pi * ((i + 0.5) / s->width - 0.5);
        s->longitude[std::size_t(i)] = {std::sin(angle), 0, std::cos(angle)};
    }

    if (!open_decoders(s, s->hw_preferred, obj)) {
        destroy_sys(s);
        return VLC_EGENERIC;
    }
    if (s->gpu_preferred && s->hw) {
        s->gpu = std::make_unique<GpuStitcher>();
        std::string error;
        if (s->gpu->init(s->hw_device, s->width, s->height, s->rec.max, error)) {
            s->use_gpu = true;
            msg_Info(obj, "insv360: using D3D11 GPU stitching");
        } else {
            msg_Warn(obj, "insv360: GPU stitching unavailable (%s), using CPU stitching", error.c_str());
            s->gpu.reset();
            s->use_gpu = false;
        }
    }

    const AVStream* vst = s->fmt->streams[s->vstream[0]];
    AVRational fr = vst->avg_frame_rate.num ? vst->avg_frame_rate : vst->r_frame_rate;
    if (fr.num <= 0 || fr.den <= 0) fr = {30000, 1001};

    es_format_t vfmt;
    es_format_Init(&vfmt, VIDEO_ES, VLC_CODEC_NV12);
    vfmt.video.i_width = vfmt.video.i_visible_width = s->width;
    vfmt.video.i_height = vfmt.video.i_visible_height = s->height;
    vfmt.video.i_frame_rate = unsigned(fr.num);
    vfmt.video.i_frame_rate_base = unsigned(fr.den);
    vfmt.video.i_sar_num = 1;
    vfmt.video.i_sar_den = 1;
    vfmt.video.projection_mode = PROJECTION_MODE_EQUIRECTANGULAR;
    const float fov = std::clamp(static_cast<float>(var_InheritInteger(obj, CFG_PREFIX "fov")),
                                 FIELD_OF_VIEW_DEGREES_MIN, FIELD_OF_VIEW_DEGREES_MAX);
    vfmt.video.pose.fov = fov;
    vfmt.video.orientation = ORIENT_NORMAL;
    vfmt.video.primaries = COLOR_PRIMARIES_BT709;
    vfmt.video.transfer = TRANSFER_FUNC_BT709;
    vfmt.video.space = COLOR_SPACE_BT709;
    vfmt.video.b_color_range_full = false;
    vfmt.video.chroma_location = CHROMA_LOCATION_LEFT;
    vfmt.i_bitrate = int(vst->codecpar->bit_rate);
    vfmt.b_packetized = true;
    s->ves = es_out_Add(d->out, &vfmt);
    es_format_Clean(&vfmt);
    if (!s->ves) {
        destroy_sys(s);
        return VLC_EGENERIC;
    }

    const AVStream* ast = s->fmt->streams[s->astream];
    const AVCodecParameters* apar = ast->codecpar;
    es_format_t afmt;
    es_format_Init(&afmt, AUDIO_ES, VLC_CODEC_MP4A);
    afmt.audio.i_channels = 2;
    afmt.audio.i_rate = apar->sample_rate;
    afmt.audio.i_bitspersample = 16;
    afmt.audio.i_bytes_per_frame = 2 * 2;
    afmt.audio.i_frame_length = apar->frame_size > 0 ? apar->frame_size : 1024;
    afmt.audio.i_physical_channels = AOUT_CHANS_STEREO;
    afmt.i_bitrate = int(apar->bit_rate);
    afmt.b_packetized = true;
    if (apar->extradata_size > 0 && apar->extradata) {
        // es_out_Add copies the format synchronously; avoid allocating p_extra
        // with this module's CRT because es_format_Clean runs in libvlccore.
        afmt.i_extra = apar->extradata_size;
        afmt.p_extra = apar->extradata;
    }
    s->aes = es_out_Add(d->out, &afmt);
    afmt.p_extra = nullptr;
    afmt.i_extra = 0;
    es_format_Clean(&afmt);
    if (!s->aes) {
        destroy_sys(s);
        return VLC_EGENERIC;
    }

    s->open_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - open_start).count();
    d->p_sys = reinterpret_cast<demux_sys_t*>(s);
    d->pf_demux = Demux;
    d->pf_control = Control;
    msg_Info(obj, "insv360: opened %s (%s, %.2fs, %.3f fps, %dx%d, %s, %s, fov=%.0f)",
             d->psz_file, max ? "GoPro MAX .360" : "Insta360 X4 INSV",
             s->duration, s->fps, s->width, s->height,
             s->hw ? "D3D11VA" : "software",
             s->use_gpu ? "GPU stitch" : "CPU stitch", fov);
    return VLC_SUCCESS;
}

static void Close(vlc_object_t* obj) {
    demux_t* d = reinterpret_cast<demux_t*>(obj);
    insv_sys_t* s = reinterpret_cast<insv_sys_t*>(d->p_sys);
    if (s) {
        const double n = double(std::max<int64_t>(1, s->frames_emitted));
        const double packets = double(std::max<int64_t>(1, s->frames_emitted + s->audio_emitted));
        msg_Info(obj, "insv360: closed after %lld frames: open %.1fms, refine %.1fms, seam %.1fms/f, stitch %.1fms/f (gpu %.1f, xfer %.1f), read %.1fms/pkt",
                (long long)s->frames_emitted, s->open_ms, s->refine_ms, s->seam_ms / n,
                s->stitch_ms / n, s->gpu_ms / n, s->transfer_ms / n, s->read_ms / packets);
        destroy_sys(s);
        d->p_sys = nullptr;
    }
}














