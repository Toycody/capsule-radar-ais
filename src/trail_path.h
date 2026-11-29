// Per-contact trail geometry: which positions to keep, and how to walk them into a
// fading polyline of a fixed on-screen length. Pure and header-only (no LVGL, no
// Arduino), so the host tests can drive it (tests/trail_path_test.cpp).
//
// A trail is a list of screen points, oldest first, holding positions the glyph has
// already LEFT. The current target is not in it: the glyph is still gliding there, and a
// trail that ended at the target would poke out in front of the icon. The renderer joins
// the newest point to the glyph's tail with a short connector at full strength.
#pragma once
#include <math.h>
#include <stddef.h>

namespace trailpath {

template <typename P>
inline float seg_len(const P &a, const P &b) {
    const float dx = (float)b.x - (float)a.x, dy = (float)b.y - (float)a.y;
    return sqrtf(dx * dx + dy * dy);
}

// Store `p` (a position the glyph has just left) unless it is closer than minStep to the
// newest stored point. Returns whether it was stored.
template <typename V, typename P>
inline bool add_point(V &pts, const P &p, float minStep) {
    if (!pts.empty() && seg_len(pts.back(), p) < minStep) return false;
    pts.push_back(p);
    return true;
}

// Drop the oldest points that are no longer needed to draw lenPx back from the newest
// point, and never keep more than maxPts. lenPx <= 0 clears the trail.
template <typename V>
inline void trim(V &pts, float lenPx, size_t maxPts) {
    if (lenPx <= 0.0f || maxPts == 0) { pts.clear(); return; }
    if (pts.size() < 2) return;
    size_t keepFrom = 0;
    float acc = 0.0f;
    for (size_t i = pts.size() - 1; i > 0; --i) {
        acc += seg_len(pts[i - 1], pts[i]);
        if (acc >= lenPx) { keepFrom = i - 1; break; }
    }
    if (pts.size() - keepFrom > maxPts) keepFrom = pts.size() - maxPts;
    if (keepFrom) pts.erase(pts.begin(), pts.begin() + keepFrom);
}

// Walk the stored trail from the newest point back, lenPx long, in pieces no longer than
// maxPiecePx, calling fn(a, b, f) for each piece. f is 1 at the head and falls to 0 at
// lenPx (taken at the piece's midpoint), for the caller to turn into opacity and width.
// The last piece is cut exactly at lenPx.
template <typename V, typename F>
inline void walk(const V &pts, float lenPx, float maxPiecePx, F &&fn) {
    if (pts.size() < 2 || lenPx <= 0.0f) return;
    if (maxPiecePx < 1.0f) maxPiecePx = 1.0f;
    using P = typename V::value_type;
    float d = 0.0f;
    for (size_t i = pts.size() - 1; i > 0; --i) {
        const P &a = pts[i], &b = pts[i - 1];
        const float l = seg_len(a, b);
        if (l <= 0.0f) continue;
        const float use = (d + l > lenPx) ? (lenPx - d) : l;   // part of this segment drawn
        int n = (int)ceilf(use / maxPiecePx);
        if (n < 1) n = 1;
        for (int k = 0; k < n; ++k) {
            const float t0 = (use * (float)k / (float)n) / l;
            const float t1 = (use * (float)(k + 1) / (float)n) / l;
            P p0 = a, p1 = a;
            p0.x = (decltype(p0.x))lroundf((float)a.x + ((float)b.x - (float)a.x) * t0);
            p0.y = (decltype(p0.y))lroundf((float)a.y + ((float)b.y - (float)a.y) * t0);
            p1.x = (decltype(p1.x))lroundf((float)a.x + ((float)b.x - (float)a.x) * t1);
            p1.y = (decltype(p1.y))lroundf((float)a.y + ((float)b.y - (float)a.y) * t1);
            const float mid = d + use * ((float)k + 0.5f) / (float)n;
            fn(p0, p1, 1.0f - mid / lenPx);
        }
        d += use;
        if (d >= lenPx) return;
    }
}

// Opacity and line width for a piece at strength f (1 = head, 0 = end of the trail):
// a power curve, so the trail is heavy behind the icon and thins out to nothing.
inline int fade_opa(float f, int headOpa, float exponent) {
    if (f <= 0.0f) return 0;
    if (f > 1.0f) f = 1.0f;
    return (int)lroundf((float)headOpa * powf(f, exponent));
}
inline int fade_width(float f, int headW, int tailW) {
    if (f < 0.0f) f = 0.0f;
    if (f > 1.0f) f = 1.0f;
    return tailW + (int)lroundf((float)(headW - tailW) * f);
}

}  // namespace trailpath
