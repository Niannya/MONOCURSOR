#pragma once
#include <algorithm>
#include <cmath>
#include <cstring>

// FireEffect is not RedMoonLitParticles. Its own 192 px additive buffer
// is resolved through fire.gdshader before the foreground moon is drawn.
class MoonFire {
    static constexpr int count=80;
    static constexpr float lifetime=.6f;
    struct Ember {
        float x,y,vx,vy,age,scale,damping,c,s;
    };
    Ember pool[count]{};
    unsigned seed=18377;
    float fraction=0,interp=0;
    bool lit=false,teleported=false;
    float rand01() {
        seed=seed*1664525u+1013904223u;
        return static_cast<float>(seed>>8)/16777216.f;
    }
    void spawn(Ember& e,float x,float y) {
        float d=rand01()*6.2831853f,v=20+5*rand01(),a=rand01()*6.2831853f;
        e={x,y+2,v*std::sin(d),-v*std::cos(d),0,.75f+.75f*rand01(),
           70.43f*rand01(),std::cos(a),std::sin(a)};
    }
    static void advance(Ember& e,float dt) {
        e.age+=dt;
        e.vy-=200*dt;
        float speed=std::sqrt(e.vx*e.vx+e.vy*e.vy);
        float damp=(std::max)(0.f,1-e.damping*dt/(speed+.0001f));
        e.vx*=damp; e.vy*=damp;
        e.x+=dt*e.vx; e.y+=dt*e.vy;
    }
    void warm() {
        // Lifetime is shorter than the 2 s scene pre-roll. Seed the surviving
        // cycle directly instead of simulating already dead generations.
        for(int i=0;i<count;++i) {
            auto& e=pool[i]; spawn(e,0,0);
            float age=lifetime*(i+.5f)/count;
            while(age>0) {
                float delta=(std::min)(age,1.f/30);
                advance(e,delta); age-=delta;
            }
        }
        fraction=0;
    }
    void raster(const Ember& e,const BYTE* mask) {
        float t=e.age/lifetime;
        t+=interp*(1-t);
        float scale=e.scale*(1-t*t*(2.6004376f-1.6004376f*t));
        if(scale<.04f) return;
        int r=static_cast<int>(16*scale+1);
        float cx=side*.5f+e.x,cy=side*.5f+e.y;
        int x0=static_cast<int>(cx),y0=static_cast<int>(cy);
        for(int j=(std::max)(0,y0-r);j<=(std::min)(side-1,y0+r);++j) {
            for(int i=(std::max)(0,x0-r);i<=(std::min)(side-1,x0+r);++i) {
                float x=i+.5f-cx,y=j+.5f-cy;
                float u=10.5f+(x*e.c+y*e.s)/scale,v=11.5f+(y*e.c-x*e.s)/scale;
                if(u>=0 && v>=0 && u<21 && v<23 && mask[static_cast<int>(v)*21+static_cast<int>(u)])
                    ++heat[j*side+i];
            }
        }
    }
public:
    static constexpr int side=192;
private:
    BYTE heat[side*side]{};
public:
    void reset() { lit=false; teleported=false; fraction=interp=0; }
    bool active() const { return lit; }
    void draw(BYTE* dst,const BYTE* mask,bool red,bool strong,float dx,float dy,float dt,float speed) {
        if(!red && !lit) return;
        const bool jump=dx*dx+dy*dy>1000;
        if(red && !strong) interp=std::clamp(speed*.1f,0.f,1.f);
        if(red && (!lit || jump || teleported || dt>=lifetime)) {
            warm();
        } else {
            if(jump || dt>=lifetime) { reset(); return; }
            // Camera follows the cursor; old particles stay in world coordinates.
            for(auto& e:pool) { e.x-=dx; e.y-=dy; }
            fraction+=dt;
            constexpr float quantum=1.f/30;
            while(fraction>=quantum) {
                fraction-=quantum;
                for(auto& e:pool) {
                    if(e.age>=lifetime && !red) continue;
                    advance(e,quantum);
                    if(red && e.age>=lifetime) {
                        float residual=e.age-lifetime;
                        float u=(std::min)(1.f,fraction/(dt+.00001f));
                        spawn(e,-dx*u,-dy*u);
                        e.age=residual;
                    }
                }
            }
        }
        teleported=jump;
        std::memset(heat,0,sizeof heat);
        lit=false;
        for(const auto& e:pool) if(e.age<lifetime) { lit=true; raster(e,mask); }
        // Scene overrides: >6 white, >3 pink, >1 rose, alpha>.5 charcoal.
        // The fourth red-channel test (>20) is shadowed by the first.
        for(int i=0;i<side*side;++i) if(heat[i]) {
            DWORD bgra=heat[i]>6?0xffffffffu:heat[i]>3?0xffff71ffu:
                       heat[i]>1?0xffc25a83u:0xff333333u;
            std::memcpy(dst+4*i,&bgra,4);
        }
    }
};
