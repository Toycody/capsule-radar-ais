// Host test for src/trail_path.h (trail storage + fixed-length fading walk).
#include "trail_path.h"

#include <assert.h>
#include <stdio.h>
#include <vector>

struct Pt { short x, y; };

static float walked_len(const std::vector<Pt> &v, float L, float piece, int *pieces,
                        float *firstF, float *lastF, Pt *end) {
    float total = 0.0f; int n = 0;
    trailpath::walk(v, L, piece, [&](Pt a, Pt b, float f) {
        total += trailpath::seg_len(a, b);
        if (n == 0) *firstF = f;
        *lastF = f; *end = b;
        assert(trailpath::seg_len(a, b) <= piece + 1.5f);   // rounding can add ~1 px
        ++n;
    });
    *pieces = n;
    return total;
}

int main() {
    // add_point: min step
    {
        std::vector<Pt> v;
        assert(trailpath::add_point(v, Pt{0, 0}, 3.0f));
        assert(!trailpath::add_point(v, Pt{2, 0}, 3.0f));   // too close
        assert(trailpath::add_point(v, Pt{3, 0}, 3.0f));
        assert(v.size() == 2);
    }
    // trim: keeps just enough to cover lenPx, respects maxPts, clears when off
    {
        std::vector<Pt> v;
        for (int i = 0; i <= 50; ++i) v.push_back(Pt{(short)(i * 4), 0});   // 200 px, 4 px apart
        trailpath::trim(v, 105.0f, 48);
        float len = 0; for (size_t i = 1; i < v.size(); ++i) len += trailpath::seg_len(v[i - 1], v[i]);
        assert(len >= 105.0f && len < 105.0f + 4.0f);
        assert(v.back().x == 200);
        trailpath::trim(v, 105.0f, 10);
        assert(v.size() == 10 && v.back().x == 200);
        trailpath::trim(v, 0.0f, 48);
        assert(v.empty());
    }
    // walk: length is exact, fade runs 1 -> 0, pieces are short, newest point first
    {
        std::vector<Pt> v;
        for (int i = 0; i <= 40; ++i) v.push_back(Pt{(short)(i * 7), 0});   // newest at x=280
        int pieces; float f0 = 0, f1 = 0; Pt end{};
        const float got = walked_len(v, 105.0f, 5.0f, &pieces, &f0, &f1, &end);
        assert(got > 103.0f && got < 107.0f);
        assert(end.x == 280 - 105);
        assert(f0 > 0.95f && f1 < 0.05f && f1 > 0.0f);
        assert(pieces >= 21);
        printf("  walk: %d pieces, %.1f px, f %.3f -> %.3f\n", pieces, got, f0, f1);
    }
    // walk: a trail shorter than lenPx draws all of it and stops; fade still scaled to lenPx
    {
        std::vector<Pt> v = {Pt{0, 0}, Pt{0, 20}};
        int pieces; float f0 = 0, f1 = 0; Pt end{};
        const float got = walked_len(v, 52.0f, 5.0f, &pieces, &f0, &f1, &end);
        assert(got > 19.0f && got < 21.0f);
        assert(end.x == 0 && end.y == 0);
        assert(f1 > 0.55f);                     // never reached the faint end
    }
    // walk: empty / single point / zero length draw nothing
    {
        std::vector<Pt> v; int calls = 0;
        trailpath::walk(v, 50.0f, 5.0f, [&](Pt, Pt, float) { ++calls; });
        v.push_back(Pt{1, 1});
        trailpath::walk(v, 50.0f, 5.0f, [&](Pt, Pt, float) { ++calls; });
        v.push_back(Pt{1, 1});                  // zero-length segment is skipped
        trailpath::walk(v, 50.0f, 5.0f, [&](Pt, Pt, float) { ++calls; });
        v.push_back(Pt{30, 1});
        trailpath::walk(v, 0.0f, 5.0f, [&](Pt, Pt, float) { ++calls; });
        assert(calls == 0);
    }
    // fade helpers
    {
        assert(trailpath::fade_opa(1.0f, 230, 1.6f) == 230);
        assert(trailpath::fade_opa(0.0f, 230, 1.6f) == 0);
        assert(trailpath::fade_opa(0.5f, 230, 1.6f) < 115);
        assert(trailpath::fade_width(1.0f, 3, 1) == 3);
        assert(trailpath::fade_width(0.0f, 3, 1) == 1);
    }
    printf("  trail_path: OK\n");
    return 0;
}
