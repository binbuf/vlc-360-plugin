#include "projection.h"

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
        for (int j=-16; j<=16; ++j)
            check(equal.gain(i,j*Seam::pitch) == 1, "identical lenses have exact unity gain");
    }
    matcher.reset();
    const Seam& brighter = matcher.match(false,false,flat(64,100));
    check(std::abs(brighter.gain(0,0)-1.25f)<1e-5f, "symmetric gain from known exposure ratio");
    check(brighter.bias[0] > 0, "brighter rear increases front luma");
    const Seam& smooth = matcher.match(false,false,flat(100,100));
    check(smooth.bias[0] > 0 && smooth.gain(0,0) > 1, "history persists across adjacent frames");
    matcher.reset();
    const Seam& reset = matcher.match(false,false,flat(100,100));
    check(reset.bias[0] == 0 && reset.gain(0,0) == 1, "reset discards previous exposure");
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
}
}

int main() {
    auto matcher = std::make_unique<SeamMatcher>();
    interpolation();
    exposure(*matcher);
    motion(*matcher);
    tiles(*matcher);
}
