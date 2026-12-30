#pragma once
// Fusion640 geometry.cpp (2026-12-27), same 16 channels and signed residual
// convention on the re-exported portrait grid. No dependency on another checkout.
#include "../../sensors/Fusion640.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace Fusion640 {
constexpr int W=Width, H=Height, X=W/4, Y=H/4, N=X*Y;
constexpr int GeometryBytes=N*16;
inline uint8_t byte(float v) {return static_cast<uint8_t>(std::clamp(v*255.f+.5f,0.f,255.f));}
struct Tile {
    float dist,z,dx,dy,lo,hi,sum,sw,sharp,sw2,mdx,mdy,count;
};
struct Geometry {
    std::vector<Tile> tiles=std::vector<Tile>(N);
    std::vector<uint8_t> features=std::vector<uint8_t>(GeometryBytes);
    std::vector<float> metric=std::vector<float>(4*N);

    // Scatter measured pixels in bounded disks; no image-size nearest-neighbour search.
    // Geometry output is 160x120x16 uint8, side is 160x120x4 float32.
    int prepare(const std::vector<Anchor> &anchors, int rotation, const Profile &profile) {
        const auto count=int(anchors.size());
        const float radius=float(profile.radius());
        auto *geom=features.data();
        auto *side=metric.data();
        if(count<0||count>1536||!(radius>=4 && radius<=96))return -1;
        for(auto &q:tiles)q={1.e8f,0,0,0,1.e8f,0,0,0,0,0,0,0,0};
        const float r2=radius*radius;
        for(int j=0; j<count; ++j){
            const auto &a=anchors[j];
            const float u=rotation?W-1-a.u:a.u, v=rotation?H-1-a.v:a.v, z=a.z;
            if(!(a.u>=0&&a.u<W-.5f&&a.v>=0&&a.v<H-.5f&&z>.015f&&z<=4.f)
               || a.index>=unsigned(profile.columns()*profile.rows()))return -1;
            int x0=std::max(0,int((u-radius-1.5f)/4)),x1=std::min(X-1,int((u+radius-1.5f)/4));
            int y0=std::max(0,int((v-radius-1.5f)/4)),y1=std::min(Y-1,int((v+radius-1.5f)/4));
            for(int y=y0;y<=y1;y++){
                float dy=v-(y*4+1.5f);
                for(int x=x0;x<=x1;x++){
                    float dx=u-(x*4+1.5f), d2=dx*dx+dy*dy;
                    if(d2>r2)continue;
                    auto &q=tiles[X*y+x];
                    if(d2<q.dist){q.dist=d2;q.dx=dx;q.dy=dy;q.z=z;}
                    q.lo=std::min(q.lo,z);q.hi=std::max(q.hi,z);
                    float w=1.f/(.021f+d2/r2);
                    q.sum+=w*z; q.sw+=w; q.mdx+=w*dx; q.mdy+=w*dy;
                    q.sharp+=w*w*z; q.sw2+=w*w; q.count+=1.f;
                }
            }
        }
        int used=0;
        for(int i=0;i<N;i++,geom+=16,side+=4){
            const auto& q=tiles[i];
            if(q.sw==0){std::memset(geom,0,16);std::fill_n(side,4,0.f);continue;}
            used++;
            const float base=q.sum/q.sw;
            const float spread=q.hi-q.lo;
            const float scale=std::max(.025f+.018f*base,spread);
            const float di=std::sqrt(q.dist)/radius;
            // Geometry is lossy for the CNN. Retain metric Z and scale outside the quantized graph.
            geom[0]=byte(base/4); geom[1]=byte(q.z/4); geom[2]=byte(q.lo/4); geom[3]=byte(q.hi/4);
            geom[4]=byte((base-q.lo)/scale); geom[5]=byte((q.z-q.lo)/scale);
            geom[6]=byte(spread/scale); geom[7]=byte(1.f-.95f*di);
            geom[8]=byte(.5f+.5f*q.dx/radius); geom[9]=byte(.5f+.5f*q.dy/radius);
            geom[10]=byte(.5f+.5f*q.mdx/(q.sw*radius)); geom[11]=byte(.5f+.5f*q.mdy/(q.sw*radius));
            geom[12]=byte((q.sharp/q.sw2-q.lo)/scale);
            geom[13]=byte(spread/(.06f+spread)); geom[14]=byte(q.count/16); geom[15]=byte(radius/96);
            side[0]=base;side[1]=scale;side[2]=q.z;side[3]=std::sqrt(q.dist);
        }
        return used;
    }
    void tensor(float *geo) const {
        for (int i=0;i<N;++i)
            for (int c=0;c<16;++c) geo[c*N+i]=features[i*16+c]/255.f;
    }

    int reconstruct(const float *residual, int rotation, float limit, float *depth) const {
        int valid=0;
        for(int y=0;y<H;++y) for(int x=0;x<W;++x) {
            const int i=y*W+x, tile=(y/4)*X+(x/4);
            const int phase=(y%2)*2+(x%2);
            const float r=residual[phase*(H/2)*(W/2)+(y/2)*(W/2)+x/2];
            if (!std::isfinite(r)) return -1;
            const float scale=metric[4*tile+1];
            const float z=metric[4*tile]+scale*r;
            const bool ok=scale>0 && z>=.05f && z<=limit;
            // Undo both RGB and geometric input rotation. Invalid is 0, never a held depth.
            depth[rotation?Pixels-1-i:i]=ok?z:0.f;
            valid+=ok;
        }
        return valid;
    }
};
}
