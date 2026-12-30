#pragma once
// Single-frame, opt-in research variant. The two arrays are simultaneous
// outputs of one DEPTHOR forward, restored to the calibrated 480 x 640 camera grid.
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace DepthorEdge {
constexpr int W=480, H=640, Step=8, Cols=W/Step, Rows=H/Step;
struct Evidence {
    int anchors=0, inliers=0;
    bool applied=false;
};
struct Zone {
    int x,y;
    float z,logZ,q,weight;
};
inline float sq(float x) { return x*x; }
inline float cauchy(float x) { return 1.f/(1.f+x*x); }
inline float unit(float x) { return std::clamp(x,0.f,1.f); }
inline float lerp(float a,float b,float t) { return a+t*(b-a); }

struct Patch { float low,median,high; };
inline Patch sample(const float *image,int x,int y) {
    std::array<float,25> a;
    int n=0;
    // Approximate the central 24 x 32 px of a projected 16 x 16 footprint.
    // This window estimates ambiguity. It is never rasterized as measured Z.
    for (int j=-2;j<=2;++j) for (int i=-2;i<=2;++i) {
        const int u=std::clamp(x+6*i,0,W-1), v=std::clamp(y+8*j,0,H-1);
        a[n++]=image[v*W+u];
    }
    std::sort(a.begin(),a.end());
    return {a[3],a[12],a[21]};
}

struct Fit {
    float a=0,b=0,trust=0;
    int inliers=0;
};
// Minimize the robust relative error of z*(a*q+b)=1, q=relative inverse depth.
// Ill-conditioned or single-surface scenes do not lend a metric slope.
inline Fit estimate(const std::vector<Zone> &zones) {
    Fit fit;
    for (int iter=0;iter<6;++iter) {
        double xx=0,xz=0,zz=0,x=0,z=0;
        for (const auto &p:zones) {
            const double w=p.weight*(iter?cauchy(((fit.a*p.q+fit.b)*p.z-1)/.12f):1.f);
            const double a=p.z*p.q, b=p.z;
            xx+=w*a*a; xz+=w*a*b; zz+=w*b*b; x+=w*a; z+=w*b;
        }
        const double det=xx*zz-xz*xz;
        if (det<1.e-7) return {};
        fit.a=float((x*zz-z*xz)/det);
        fit.b=float((z*xx-x*xz)/det);
    }
    if (!(fit.a>0)) return {};
    double sum=0,quality=0,q=0,q2=0;
    for (const auto &p:zones) {
        const auto err=(fit.a*p.q+fit.b)*p.z-1.f;
        sum+=p.weight;
        quality+=p.weight*cauchy(err/.12f);
        if (std::abs(err)<.12f) {
            ++fit.inliers; q+=p.q; q2+=p.q*p.q;
        }
    }
    if (fit.inliers>=10 && sum>1.e-6) {
        q/=fit.inliers;
        const float spread=float(std::sqrt(std::max(0.,q2/fit.inliers-q*q)));
        fit.trust=unit((float(quality/sum)-.36f)/.48f)*unit(spread/.1f);
    }
    return fit;
}

struct Bin { float logZ=0,weight=0; };
inline std::array<Bin,65> curve(const std::vector<Zone> &zones,const Fit &fit) {
    std::array<Bin,65> bins{};
    std::vector<float> kernel(zones.size());
    for (int k=0;k<=64;++k) {
        const float q=k/64.f;
        for (size_t i=0;i<zones.size();++i)
            kernel[i]=zones[i].weight*std::exp(-.5f*sq((zones[i].q-q)/.058f));
        float level=0, mass=0;
        for (int it=0;it<4;++it) {
            float sum=0; mass=0;
            for (size_t i=0;i<zones.size();++i) {
                const auto &p=zones[i];
                const float w=kernel[i]*(it?cauchy((level-p.logZ)/.2f):1.f);
                mass+=w; sum+=w*p.logZ;
            }
            if (mass<.01f) break;
            level=sum/mass;
        }
        if (mass<.35f) continue;
        float var=0;
        for (size_t i=0;i<zones.size();++i) {
            const float d=level-zones[i].logZ;
            var+=kernel[i]*cauchy(d/.2f)*d*d;
        }
        // A distant wall must not define the metric scale of a nearby hand.
        const float global=-std::log(std::clamp(fit.a*q+fit.b,1.f/6.f,20.f));
        bins[k]={level+fit.trust*std::clamp(global-level,-.18f,.18f),
                 .94f*unit((mass-.35f)/2.5f)/(1.f+var/(mass*.18f))};
    }
    // A node with no supporting samples has zero influence. Copy its neighbor's
    // value only to avoid interpolating toward log(1 m) at a missing node.
    for (int k=0;k<=64;++k) if (bins[k].weight==0) {
        if (k && bins[k-1].weight>0) bins[k].logZ=bins[k-1].logZ;
        else if (k<64 && bins[k+1].weight>0) bins[k].logZ=bins[k+1].logZ;
    }
    return bins;
}

// Estimate a multiplicative residual on an 8 px lattice. Restrict each vote to
// nearby, similar predicted depths, then reject outliers twice. No hard injection.
inline void local(float *logZ,const std::vector<Zone> &zones) {
    struct Acc {float sum=0,weight=0;};
    struct Vote {int cell;float residual,weight;};
    std::array<float,Rows*Cols> guide{},bias{};
    for (int y=0;y<H;++y) for (int x=0;x<W;++x)
        guide[(y/Step)*Cols+x/Step]+=logZ[y*W+x]/float(Step*Step);
    std::vector<Vote> votes;
    votes.reserve(zones.size()*440);
    std::array<Acc,Rows*Cols> sums{};
    constexpr int radius=92;
    for (const auto &p:zones) {
        const auto patch=sample(logZ,p.x,p.y);
        const float r=p.logZ-patch.median;
        const float w0=cauchy((patch.high-patch.low)/.24f)*cauchy(r/.53f);
        const float clipped=std::clamp(r,-.85f,.85f);
        for (int y=std::max(0,(p.y-radius)/Step);y<=std::min(Rows-1,(p.y+radius)/Step);++y) {
            for (int x=std::max(0,(p.x-radius)/Step);x<=std::min(Cols-1,(p.x+radius)/Step);++x) {
                const float d2=sq(x*Step+3.5f-p.x)+sq(y*Step+3.5f-p.y);
                if (d2>radius*radius) continue;
                const int k=y*Cols+x;
                const float w=w0*std::exp(-.5f*(d2/(56*56)+sq((patch.median-guide[k])/.19f)));
                if (w<.0001f) continue;
                votes.push_back({k,clipped,w});
                sums[k].sum+=w*clipped; sums[k].weight+=w;
            }
        }
    }
    for (int it=0;it<3;++it) {
        for (int k=0;k<Rows*Cols;++k) {
            bias[k]=sums[k].sum/(sums[k].weight+.06f);
            sums[k]={};
        }
        if (it==2) break;
        for (const auto &v:votes) {
            const float w=v.weight*cauchy((v.residual-bias[v.cell])/.10f);
            sums[v.cell].sum+=w*v.residual;
            sums[v.cell].weight+=w;
        }
    }
    for (int y=0;y<H;++y) {
        const float fy=std::clamp((y-3.5f)/Step,0.f,float(Rows-1));
        const int iy=std::min(int(fy),Rows-2);
        std::array<float,Cols> line;
        for (int i=0;i<Cols;++i)
            line[i]=lerp(bias[iy*Cols+i],bias[(iy+1)*Cols+i],fy-iy);
        for (int x=0;x<W;++x) {
            const float fx=std::clamp((x-3.5f)/Step,0.f,float(Cols-1));
            const int ix=std::min(int(fx),Cols-2);
            float &z=logZ[y*W+x];
            z=std::exp(z+.95f*lerp(line[ix],line[ix+1],fx-ix));
        }
    }
}

template<class Point>
Evidence refine(float *z,const float *inverse,const std::vector<Point> &points) {
    Evidence out;
    if (points.size()<12) return out;
    for (int i=0;i<W*H;++i) {
        if (!std::isfinite(inverse[i]) || inverse[i]<-.001f || inverse[i]>1.001f
            || !std::isfinite(z[i]))
            throw std::runtime_error("Invalid DEPTHOR output for edge refinement");
    }
    std::vector<Zone> zones;
    zones.reserve(points.size());
    for (const auto &p:points) {
        const int x=int(p.u+.5f),y=int(p.v+.5f);
        if (x<0 || x>=W || y<0 || y>=H || !(p.z>.015f && p.z<=4.f))
            throw std::runtime_error("Invalid DEPTHOR projected point");
        const auto q=sample(inverse,x,y), d=sample(z,x,y);
        const float weight=cauchy((q.high-q.low)/.09f)
            *cauchy(3.f*(d.high-d.low)/std::max(.05f,d.median));
        zones.push_back({x,y,p.z,std::log(p.z),q.median,weight});
        if (weight>=.25f) ++out.anchors;
    }
    if (out.anchors<6) return out;
    const auto fit=estimate(zones);
    out.inliers=fit.inliers;
    const auto bins=curve(zones,fit);
    for (int i=0;i<W*H;++i) {
        const float q=unit(inverse[i])*64;
        const int k=std::min(63,int(q));
        const auto &a=bins[k], &b=bins[k+1];
        const float d=std::log(std::max(z[i],.04f));
        // Do not let a frame-wide curve dominated by near returns turn a
        // previously distant surface into foreground. Keep local evidence available.
        const float delta=std::clamp(lerp(a.logZ,b.logZ,q-k)-d,-1.8f,2.1f);
        const float far=unit((z[i]-.55f)/.35f);
        const float conflict=unit((-delta-.22f)/.40f);
        z[i]=d+lerp(a.weight,b.weight,q-k)*delta*(1.f-far*conflict);
    }
    local(z,zones);
    out.applied=true;
    return out;
}
} // namespace DepthorEdge
