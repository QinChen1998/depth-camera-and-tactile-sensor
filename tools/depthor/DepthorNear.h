#pragma once
// This stage runs after DepthorEdge, on the restored 480 x 640 camera grid.
// A close return can veto part of an outward correction only where the
// uncorrected prediction also supports that surface. No Z is copied from a point.
#include "DepthorEdge.h"

namespace DepthorNear {
using DepthorEdge::H;
using DepthorEdge::W;
using DepthorEdge::unit;

template<class Points>
int protect(const float *raw,float *corrected,const Points &points,std::vector<float> &support) {
    constexpr int radiusX=56, radiusY=70;
    // Reuse the worker's scratch storage, never the previous frame's evidence.
    support.assign(W*H,0.f);
    for (const auto &p:points) {
        if (!(p.z>.05f && p.z<.85f)) continue;
        const int x0=std::max(0,int(p.u)-radiusX), x1=std::min(W,int(p.u)+radiusX+1);
        const int y0=std::max(0,int(p.v)-radiusY), y1=std::min(H,int(p.v)+radiusY+1);
        const float tolerance=.075f+.24f*p.z;
        for (int y=y0;y<y1;++y) {
            const float v=(float(y)-p.v)/radiusY;
            for (int x=x0;x<x1;++x) {
                const int i=y*W+x;
                if (raw[i]>=.94f || corrected[i]<=raw[i] || support[i]>=1.f) continue;
                const float u=(float(x)-p.u)/radiusX;
                const float spatial=unit(2.25f*(1.f-(v*v+u*u)));
                const float agrees=unit(2.f-std::abs(raw[i]-p.z)/tolerance);
                support[i]=std::max(support[i],spatial*agrees);
            }
        }
    }
    int changed=0;
    for (int i=0;i<W*H;++i) {
        if (support[i]<=0.f) continue;
        const float delta=corrected[i]-raw[i];
        const float risk=unit((delta-.075f-.20f*raw[i])/.14f)*unit((.94f-raw[i])/.25f);
        const float z=corrected[i]-risk*support[i]*delta;
        changed+=z!=corrected[i];
        corrected[i]=z;
    }
    return changed;
}
} // namespace DepthorNear
