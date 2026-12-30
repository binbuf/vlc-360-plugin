#include "projection.h"
#include "recording.h"

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <numeric>

using namespace vlc360;

namespace {
// These checks also run in Release builds.
void check(bool ok, const char* description) {
    if (!ok) {
        std::fprintf(stderr, "Failed: %s\n", description);
        std::exit(EXIT_FAILURE);
    }
}

void calibration() {
    Recording rec;
    const std::string rest =
        "_4620_4620_4000_3000_-1.2_0_90_0_0_0_0_0_0_0_0_16000_6000_71_"
        "2_4620_4620_12000_3000_0_0_90_0_0_0_0_0_0_0_0_16000_6000_71_197632";
    rec.calibration("2_2.1e0" + rest);
    check(rec.lenses[0].p[0] == 2.1 && rec.lenses[0].p[5] == -1.2, "X4 decimal lens data");
    for (auto value : {"2.1x", " 2", "+2", "nan", "2,1", "2e"}) {
        try { rec.calibration(std::string("2_") + value + rest); }
        catch (const std::runtime_error&) { continue; }
        check(false, "invalid X4 decimal");
    }
}

void interpolation() {
    std::array<float, SeamMatcher::profile_size> ramp;
    std::iota(ramp.begin(), ramp.end(), 0.f);
    for (float x : {-1.f, 0.f, 0.25f, 15.5f, 31.75f, 32.f, 33.f})
        check(SeamMatcher::read(ramp,x) == std::clamp(x,0.f,32.f), "profile endpoint or fractional sample");

    std::array<float, Seam::rows> field{};
    field.back() = 8;
    field[Seam::tile_rows] = 12;
    check(Seam::at(field,383.5,0,Seam::rows,true) == 4, "ring interpolation wraps");
    check(Seam::at(field,95.5,0,Seam::tile_rows,false) == 0, "interpolation stays in tile");
}

auto flat(float a, float b) {
    return [=](int, auto& front, auto& rear) { front.fill(a); rear.fill(b); };
}

void exposure(SeamMatcher& matcher) {
    const Seam& equal = matcher.match(false,false,flat(100,100));
    for (int i=0; i<Seam::rows; ++i) {
        check(equal.offset[i] == 0 && equal.bias[i] == 0 && equal.cut[i] == 0, "neutral flat match");
    }
    matcher.reset();
    const Seam& brighter = matcher.match(false,false,flat(64,100));
    check(brighter.bias[0] > 0, "brighter rear increases front luma");
    const Seam& smooth = matcher.match(false,false,flat(100,100));
    check(smooth.bias[0] > 0, "history persists across adjacent frames");
    matcher.reset();
    const Seam& reset = matcher.match(false,false,flat(100,100));
    check(reset.bias[0] == 0, "reset discards previous exposure");
}

void chroma(SeamMatcher& matcher) {
    const auto colour = [](const Seam&, int row, double) {
        return row < Seam::tile_rows ? std::array{8.f,-6.f} : std::array{0.f,0.f};
    };
    matcher.reset();
    const Seam& field = matcher.match(true,false,flat(100,100),colour);
    check(field.u[95] == 8 && field.v[95] == -6 && field.u[96] == 0 && field.v[96] == 0,
          "chroma correction stays in its tile");
    const auto left = max_eac(Ray{-1,0,-0.01}.unit(),field);
    const auto right = max_eac(Ray{-1,0,0.01}.unit(),field);
    check(left.u > 3 && left.v < -2 && std::abs(left.u+right.u) < 1e-5 &&
          std::abs(left.v+right.v) < 1e-5, "opposing chroma correction outside blend");
    check(max_eac({-1,0,0},field).u == 0, "neutral correction at blend centre");
    check(max_eac(Ray{-1,0,0.5}.unit(),field).v == 0, "chroma fades away from seam");

    for (int k : {-512,-128,128,512}) {
        const auto fp = max_eac(Ray{-1,0,std::tan(k*std::numbers::pi/2624)}.unit(),field);
        check(std::abs(fp.first.x-(655.5+k+(k>0 ? 64 : 0))) < 1e-6 &&
              fp.blend == 0 && std::abs(fp.u)<1e-6, "outer tile uses the correct single copy");
    }

    matcher.reset();
    const Seam& conflict = matcher.match(false,false,flat(30,230),colour);
    check(conflict.u[0] == 0 && conflict.v[0] == 0, "reject poor luma agreement");
    matcher.reset();
    const Seam& ring = matcher.match(false,false,flat(100,100),colour);
    check(ring.u.back() > 0 && ring.u.back() < 8, "smooth chroma around the ring");
    const auto faded = matcher.match(false,false,flat(30,230),colour);
    check(faded.u[20] == 6, "decay unreliable chroma gradually");
    matcher.reset();
    const Seam& extreme = matcher.match(false,false,flat(100,100),
        [](const Seam&, int, double) { return std::array{40.f,-35.f}; });
    check(extreme.u[20] == 12 && extreme.v[20] == -12, "bounded chroma");
    struct Projector {
        Pixel project(Ray, int track) const { return {0,0,track}; }
    };
    const std::array<Projector,2> lenses{};
    const auto front = dual_lens(Ray{1,0,0.01}.unit(),lenses,extreme);
    const auto rear = dual_lens(Ray{1,0,-0.01}.unit(),lenses,extreme);
    check(front.first.track == 0 && rear.first.track == 1 && front.u > 5 &&
          front.v < -5 && front.u == -rear.u && front.v == -rear.v,
          "opposing X4 corrections include single-lens pixels");
}

void scene_changes(SeamMatcher& matcher) {
    // A vertical split can move or brighten without invalidating history.
    const auto before = [](int, double x, double) { return x < 0.5 ? 24.f : 144.f; };
    const auto after = [](int, double, double y) { return y < 0.5 ? 96.f : 224.f; };
    const auto transition = [&](auto next, bool cut) {
        matcher.reset();
        matcher.observe(before);
        matcher.match(true,false,flat(30,230));
        matcher.observe(next);
        const Seam& current = matcher.match(true,false,flat(100,100));
        if (cut) {
            check(current.bias[0] == 0 && current.extra_feather[0] == 0 &&
                  current.offset[0] == 0 && current.cut[0] == 0, "fresh match on hard cut");
        } else {
            check(current.bias[0] > 0 && current.extra_feather[0] > 0, "keep seam history");
        }
    };
    transition(before,false);
    transition([&](int t,double x,double y) { return before(t,1-x,y); },false);
    transition([&](int t,double x,double y) { return before(t,x,y)+60; },false);
    transition([&](int t,double x,double y) { return t ? before(t,x,y) : after(t,x,y); },false);
    transition(after,true);
}

void motion(SeamMatcher& matcher) {
    for (int shift : {-2,2}) {
        matcher.reset();
        for (int frame=-1; frame<=1; ++frame) {
            const Seam& field = matcher.match(false,false,[&](int, auto& a, auto& b) {
                for (int i=0; i<SeamMatcher::profile_size; ++i) {
                    a[i] = i < 16+frame+shift ? 40.f : 180.f;
                    b[i] = i < 16+frame-shift ? 40.f : 180.f;
                }
            });
            check(std::abs(field.offset[0]/Seam::pitch-shift)<0.1, "track moving edge in either direction");
            check(std::abs(field.cut[0])+std::abs(field.offset[0]) <= 14.001*Seam::pitch,
                  "cut fits within shifted overlap");
        }
    }
}

void tiles(SeamMatcher& matcher) {
    matcher.reset();
    const Seam& field = matcher.match(true,false,[](int row, auto& a, auto& b) {
        a.fill(100);
        b.fill(100+8*((row%Seam::rows)/Seam::tile_rows));
    });
    for (int i=0; i<Seam::rows; ++i)
        check(std::abs(field.bias[i]-8*(i/Seam::tile_rows))<1e-4, "tile exposure stays independent");
    for (Ray ray : {Ray{-1,0,0}, Ray{1,0,0}, Ray{0,-1,0}, Ray{0,1,0}}) {
        const auto fp = max_eac(ray,field);
        check(fp.blend == 0.5 && fp.first.track == fp.second.track &&
              fp.second.x-fp.first.x == 64, "MAX uses both copies at each side join");
    }
    // Simulate severe parallax in just one tile. The other three should
    // retain the narrow blend, even where the rows are adjacent in memory.
    matcher.reset();
    const Seam& conflict = matcher.match(true,false,[](int row, auto& a, auto& b) {
        a.fill(30);
        b.fill((row%Seam::rows)<Seam::tile_rows ? 230.f : 30.f);
    });
    check(conflict.extra_feather[95] > 0 && conflict.extra_feather[96] == 0, "local MAX feather");
    const auto wider = max_eac(Ray{-1,0,0.01}.unit(),conflict);
    check(wider.blend > 0.5 && wider.blend < 1, "occluded overlap blends gradually");
    Seam tight = conflict;
    tight.offset.fill(20);
    tight.cut.fill(8);
    for (int k=-32; k<=32; ++k) {
        const auto fp = max_eac(Ray{-1,0,std::tan(k*std::numbers::pi/2624)}.unit(),tight);
        if (fp.blend>0)
            check(fp.first.x <= 686 && fp.second.x >= 689, "blend samples remain inside duplicated strip");
    }
    matcher.reset();
    check(matcher.match(true,false,flat(100,100)).extra_feather[0] == 0, "width resets on seek");
}
}

int main() {
    calibration();
    auto matcher = std::make_unique<SeamMatcher>();
    interpolation();
    exposure(*matcher);
    motion(*matcher);
    tiles(*matcher);
    chroma(*matcher);
    scene_changes(*matcher);
}
