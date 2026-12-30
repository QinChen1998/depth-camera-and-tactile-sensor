#pragma once
#include "Geometry.h"
#include <array>
#include <future>
#include <stdexcept>

namespace Fusion640::UniLocal {
// The prior engine returns 640x480 (width first). Recover the middle 360 columns
// at the exact same pixel centres as the 480x640 RGB/ToF view, in model orientation.
inline void portrait(const float *wide,float *z) {
    for (int y=0;y<H;++y) {
        const float v=std::clamp((y+.5f)*.75f-.5f,0.f,479.f);
        const auto *top=wide+int(v)*640+140;
        const auto *bottom=top+(v<479?640:0);
        const float fy=v-int(v);
        for (int x=0;x<W;++x) {
            const float u=std::clamp((x+.5f)*.75f-.5f,0.f,359.f);
            const int i=int(u),j=std::min(i+1,359);
            const float fx=u-i;
            const float a=(1-fx)*top[i]+fx*top[j],b=(1-fx)*bottom[i]+fx*bottom[j];
            const float depth=a*(1-fy)+b*fy;
            if (!(depth>0 && std::isfinite(depth))) throw std::runtime_error("Invalid UniDepth camera Z");
            z[y*W+x]=depth;
        }
    }
}
inline double at(const float *map,const Anchor &p) {
    const int x=int(p.u),y=int(p.v);
    const double u=p.u-x,v=p.v-y;
    const float *a=map+y*W+x,*b=a+W;
    return (1-v)*((1-u)*a[0]+u*a[1])+v*((1-u)*b[0]+u*b[1]);
}
inline double median(std::vector<double> a) {
    std::sort(a.begin(),a.end());
    return .5*(a[a.size()/2]+a[(a.size()-1)/2]);
}
inline double dispersion(std::vector<double> a,double centre) {
    for (auto &v:a) v=std::abs(v-centre);
    return median(std::move(a));
}
struct Fit { double scale=1; int count=0; const char *reason="few"; };

// Match the training-time robust global scale exactly once. Rejected fits use
// the unscaled prior, while the learned head still sees the sparse measurements.
inline Fit fitScale(const float *map,const std::vector<Anchor> &points) {
    std::vector<double> ratios;
    std::vector<Anchor> sites;
    for (const auto &p:points) {
        if (p.u<3 || p.u>W-4 || p.v<3 || p.v>H-4) continue;
        const float *centre=map+int(p.v)*W+int(p.u);
        float lo=*centre,hi=*centre;
        for (int y:{-3,0,3}) for (int x:{-3,0,3}) {
            const float z=centre[y*W+x];
            lo=std::min(lo,z); hi=std::max(hi,z);
        }
        if (hi>1.4f*lo) continue;
        sites.push_back(p);
        ratios.push_back(std::log(p.z/at(map,p)));
    }
    if (ratios.size()<12) return {};
    const double centre=median(ratios), mad=dispersion(ratios,centre);
    const double gate=std::clamp(3*1.4826*mad,std::log(1.15),std::log(1.75));
    std::vector<double> keep;
    std::array<bool,N> seen{};
    float x0=W,y0=H,x1=0,y1=0;
    for (size_t i=0;i<ratios.size();++i) {
        const auto &p=sites[i];
        const int cell=int(p.v/4)*X+int(p.u/4);
        if (seen[cell] || std::abs(ratios[i]-centre)>gate) continue;
        seen[cell]=true; keep.push_back(ratios[i]);
        x0=std::min(x0,p.u); x1=std::max(x1,p.u);
        y0=std::min(y0,p.v); y1=std::max(y1,p.v);
    }
    const int count=int(keep.size());
    if (count<12 || count*2<int(ratios.size()) || (x1-x0<32 && y1-y0<24)) return {1,count,"thin"};
    const double m=median(keep);
    if (mad>std::log(1.3) && dispersion(keep,m)>std::log(1.3)) return {1,count,"mad"};
    const double scale=std::exp(m);
    return scale>=.02 && scale<=50 ? Fit{scale,count,"ok"} : Fit{1,count,"scale"};
}

struct Observation { double x,y,z,logPrior,ratio; };
struct Neighbor { double d2; const Observation *point; };
inline double square(double x) {return x*x;}
inline void features(int i,const float *mono,const std::vector<Observation> &obs,float *out) {
    const int x=(i%X)*4,y=(i/X)*4;
    std::array<Neighbor,10> nearest{};
    int count=0;
    // Bound the list rather than sorting the 16x16 sensor for every tile.
    for (const auto &p:obs) {
        const double d2=square(p.x-(x+1.5))+square(p.y-(y+1.5));
        if (count==10 && d2>=nearest[9].d2) continue;
        int j=std::min(count,9);
        while (j>0 && d2<nearest[j-1].d2) {
            nearest[j]=nearest[j-1];
            --j;
        }
        nearest[j]={d2,&p};
        if (count<10) ++count;
    }
    if (!count) {
        for (int c=2;c<12;++c) out[c*N]=0;
        return;
    }
    float average=0;
    for (int row=y;row<y+4;++row) for (int col=x;col<x+4;++col) average+=mono[row*W+col];
    const double logTile=std::log(std::clamp(double(average)/16,.01,30.));
    double support=0,mass=0,avg=0,spread=0;
    double w[10]{};
    for (int j=0;j<count;++j) {
        const auto &n=nearest[j];
        const double same=n.point->logPrior-logTile;
        const double nearby=n.d2<145*145 ? std::exp(-.0002*n.d2) : 0;
        w[j]=nearby*std::exp(-.5*square(same/.135));
        support+=w[j]; mass+=nearby;
        avg+=n.point->ratio*w[j]; spread+=std::abs(same)*nearby;
    }
    avg/=support+1.e-6;
    double robustSum=1.e-6,offset=0,estimate=0,dev=0;
    for (int j=0;j<count;++j) {
        const auto &p=*nearest[j].point;
        const double weight=w[j]/(1+square((p.ratio-avg)/.105));
        robustSum+=weight; offset+=weight*p.ratio; estimate+=weight*p.z;
    }
    offset/=robustSum;
    for (int j=0;j<count;++j) dev+=std::abs(nearest[j].point->ratio-offset)*w[j];
    const auto &first=*nearest[0].point;
    out[2*N]=float(std::clamp(offset*std::min(1.,support/.65),-2.4,2.4));
    out[3*N]=float(estimate/robustSum); out[4*N]=float(dev/(support+1.e-6));
    out[5*N]=float(support/5); out[6*N]=float(mass/7);
    out[7*N]=float(std::clamp(first.ratio,-4.,4.));
    out[8*N]=float(std::clamp(first.logPrior-logTile,-4.,4.));
    out[9*N]=float(first.z); out[10*N]=float(std::min(std::sqrt(nearest[0].d2)/76,2.));
    out[11*N]=float(spread/(mass+1.e-6));
}

inline Fit prepare(const float *wide,std::vector<Anchor> points,int rotation,
                   const Geometry &geometry,float *mono,float *local) {
    portrait(wide,mono);
    if (rotation) for (auto &p:points) { p.u=W-1-p.u; p.v=H-1-p.v; }
    const auto fit=fitScale(mono,points);
    for (int i=0;i<Pixels;++i) mono[i]*=float(fit.scale);
    std::vector<Observation> obs;
    for (const auto &p:points) {
        if (p.u<1 || p.u>W-2 || p.v<1 || p.v>H-2) continue;
        const double prior=std::clamp(at(mono,p),.01,30.);
        obs.push_back({p.u,p.v,p.z,std::log(prior),std::log(p.z/prior)});
    }
    const auto block=[&](int start,int end) {
        for (int i=start;i<end;++i) {
            local[i]=geometry.metric[i*4];
            local[N+i]=geometry.metric[i*4+1];
            features(i,mono,obs,local+i);
        }
    };
    std::array<std::future<void>,3> parallel;
    for (int k=0;k<3;++k) parallel[k]=std::async(std::launch::async,block,k*N/4,(k+1)*N/4);
    block(3*N/4,N);
    for (auto &f:parallel) f.get();
    return fit;
}
}
