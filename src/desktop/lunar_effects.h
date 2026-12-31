#pragma once
#include "moon_fire.h"
#include <algorithm>
#include <chrono>
#include <cmath>

// Separate reusable glow and screen-space trail surfaces behind the moon. No desktop readback.
class LunarEffects {
    using Clock=std::chrono::steady_clock;
    using Time=Clock::time_point;
    struct Particle {
        float x,y,vx,vy,g,size,age,life;
        int kind;
    };
    static constexpr int N=MoonFire::side;
    static constexpr float C=N*.5f;
    BYTE pixels[N*N*4]{};
    // Integrate the source alpha over each output pixel. A single nearest
    // sample of the two-pixel arms can turn a four-point star into a plus.
    BYTE stars[21][20*20]{};
    void buildStars() {
        std::memset(stars,0,sizeof stars);
        for(int n=6;n<=20;++n) {
            for(int y=0;y<n;++y) for(int x=0;x<n;++x) {
                unsigned sum=0;
                for(int j=0;j<8;++j) for(int i=0;i<8;++i) {
                    int u=((8*x+i)*8+4)/n,v=((8*y+j)*8+4)/n;
                    sum+=star[4*(64*v+u)+3];
                }
                stars[n][y*n+x]=static_cast<BYTE>((sum+32)/64);
            }
        }
    }
    const BYTE *atlas=nullptr,*star=nullptr;
    Particle pool[96]{};
    int count=0,previous=-1;
    POINT last{};
    Time tick{},press{};
    float power=0,after=0,carry[4]{};
    unsigned seed=9823;
    bool pending=false;
    float random() {
        seed=1664525u*seed+1013904223u;
        return static_cast<float>(seed>>8)/16777216.f;
    }
    void stamp(const BYTE* tex,int w,int h,int stride,float cx,float cy,
               float width,DWORD rgb,int alpha) {
        const int side=static_cast<int>(width+.5f);
        if(side<1 || alpha<=0) return;
        int left=static_cast<int>(std::round(cx))-side/2;
        int top=static_cast<int>(std::round(cy))-side/2;
        for(int y=(std::max)(0,-top);y<(std::min)(side,N-top);++y) {
            int row=(2*y+1)*h/(2*side);
            for(int x=(std::max)(0,-left);x<(std::min)(side,N-left);++x) {
                int a=alpha*tex[stride*(row*w+(2*x+1)*w/(2*side))]/255;
                if(!a) continue;
                auto dst=pixels+4*((top+y)*N+left+x);
                for(int c=0;c<3;++c)
                    dst[c]=static_cast<BYTE>((((rgb>>(8*c))&255)*a+dst[c]*(255-a))/255);
                dst[3]=static_cast<BYTE>(a+dst[3]*(255-a)/255);
            }
        }
    }
    MoonFire fireBody;
    const BYTE* pointMap=nullptr;
    float lightScale=1;
    struct Color {
        float r,g,b;
        void toward(Color other,float w) {
            r+=(other.r-r)*w; g+=(other.g-g)*w; b+=(other.b-b)*w;
        }
        DWORD rgb() const {
            return (static_cast<DWORD>(r*255+.5f)<<16) |
                   (static_cast<DWORD>(g*255+.5f)<<8) | static_cast<DWORD>(b*255+.5f);
        }
    };
    static constexpr Color gold{.398074f,.361442f,.019439f};
    Color light=gold,veil{1,1,1};
    int pointWidth=0;
    int flicker(Time now,bool strong) const {
        double seconds=std::chrono::duration<double>(now.time_since_epoch()).count();
        double wave=std::abs(std::sin(.8*seconds));
        return static_cast<int>(64*lightScale*(.9+(strong?.01:.2)*wave)+.5);
    }
    void lighting(Time now,float step,bool down,bool red) {
        // moon.gd updates the scaler with the previous shader amount.
        const Color strong=red?Color{1,0,0}:Color{0,1,1};
        float w=power;
        if(!down && power==0) w=1; // tray ignition can start directly at rest
        lightScale+=((down?2.5f:1.f)-lightScale)*w;
        veil.toward(down?strong:Color{1,1,1},w);
        light.toward(down?strong:red?Color{220/255.f,20/255.f,60/255.f}:gold,w);
        if(down) power=(std::min)(1.f,power+2*step);
        else if(after>0 && power<1) power=(std::min)(1.f,power+6*step);
        else power=(std::max)(0.f,power-6*step);
        after=down || power>=1?0.f:(std::max)(0.f,after-step);
        // The outer halo is a sibling, not a child of LightScaler.
        stamp(atlas,128,128,1,C,C,128*.99f,0xa9e9ed,10);
        Color inner{veil.r,veil.g,veil.b*(167.f/255)};
        stamp(atlas,128,128,1,C,C,128*.41f*lightScale,inner.rgb(),10);
        pointWidth=flicker(now,down);
        // Game materials consume height, energy and reveal radius. The desktop
        // has no light receivers: project them onto a bounded alpha falloff.
        float height=8+42*(lightScale-1)/1.5f;
        float radius=22+33*power*(2-power);
        int strength=static_cast<int>(16*(1+height/50));
        stamp(pointMap,256,256,1,C,C,static_cast<float>(pointWidth),light.rgb(),strength);
        if(power>0) stamp(pointMap,256,256,1,C,C,2*radius,light.rgb(),static_cast<int>(12*power));
    }
    void emit(int k,float x,float y,float delay=0) {
        if(count>=96) return;
        constexpr float lives[]={.5f,1,1.5f,1,.5f,.5f};
        bool dot=k==0 || k==2,burst=k>=4;
        float a=6.283185f*random(),r=burst?0:std::sqrt(random())*(dot?5.1f:10.f);
        if(!k) { x+=3; y+=3; }
        x+=r*std::cos(a); y+=r*std::sin(a);
        a=6.283185f*random();
        float speed=burst?50.f:dot?2+3*random():0;
        float size=dot?1.5f*(1+random()):(k==3?22:64)*(.1f+.2f*random());
        pool[count++]={x,y,speed*std::cos(a),speed*std::sin(a),burst?0.f:dot?75.f:100.f,
                       size,-delay,lives[k],k};
    }
public:
    static constexpr int margin=(N-32)/2;
    bool enabled=true;
    bool flickerDue() const {
        return enabled && previous==0 && !pending && pointWidth!=flicker(Clock::now(),false);
    }
    bool active() const { return pending; }
    void reset() {
        fireBody.reset();
        light=gold; veil={1,1,1}; pointWidth=0; lightScale=1;
        previous=-1; count=0; power=after=0; pending=false;
        for(float& v:carry) v=0;
    }
    bool init(MoonLayer& layer,int scale) {
        reset();
        auto resource=[](int id,DWORD bytes)->const BYTE* {
            auto mod=GetModuleHandleW(nullptr);
            auto r=FindResourceW(mod,MAKEINTRESOURCEW(id),RT_RCDATA);
            if(!r || SizeofResource(mod,r)!=bytes) return nullptr;
            return static_cast<const BYTE*>(LockResource(LoadResource(mod,r)));
        };
        atlas=resource(106,128*128+9+21*23);
        star=resource(105,64*64*4);
        pointMap=resource(107,256*256);
        if(!atlas || !star || !pointMap) return false;
        buildStars();
        return SUCCEEDED(layer.effects(N,static_cast<float>(scale)));
    }
    void moved() { if(enabled) pending=true; }
    bool compensate(MoonLayer& layer,POINT p) const {
        return (!count && !fireBody.active()) || SUCCEEDED(layer.offsetTrail(last.x-p.x,last.y-p.y,true));
    }
    bool draw(MoonLayer& layer,POINT p,int factor,int state) {
        const auto now=Clock::now();
        if(previous<0) { last=p; tick=now; }
        float dt=std::chrono::duration<float>(now-tick).count();
        tick=now;
        const float dx=static_cast<float>(p.x-last.x)/factor,dy=static_cast<float>(p.y-last.y)/factor;
        last=p;
        std::memset(pixels,0,sizeof pixels);
        if(FAILED(layer.offsetTrail(0,0,false))) return false;
        if(!enabled) {
            reset();
            return SUCCEEDED(layer.paint(pixels,N)) && SUCCEEDED(layer.paint(pixels,N,true));
        }
        // World-space trails stay where emitted as the host follows the mouse.
        for(int i=0;i<count;++i) {
            pool[i].x-=dx; pool[i].y-=dy;
            pool[i].age+=dt;
        }
        const bool down=(state&1)!=0,red=state>=2;
        const bool was=previous>=0 && (previous&1)!=0;
        if(red && previous<2) {
            // The tray can ignite before the last blue particles expire.
            for(int i=count-1;i>=0;--i)
                if(pool[i].kind==1 || pool[i].kind>=4) pool[i]=pool[--count];
        }
        if(down && !was) {
            press=now; after=0;
            for(int j=0;j<6;++j) emit(red?5:4,C,C,.02f*j);
        } else if(!down && was) {
            after=power<1?.1f:0;
            if(now-press<std::chrono::milliseconds(350))
                for(int i=count-1;i>=0;--i) if(pool[i].kind>=4) pool[i]=pool[--count];
        }
        previous=state;
        const float step=(std::min)(dt,.05f);
        lighting(now,step,down,red);
        if(FAILED(layer.paint(pixels,N))) return false;
        std::memset(pixels,0,sizeof pixels);
        const float velocity=std::hypot(dx,dy)/(300*(std::max)(step,.001f));
        const float speed=(std::min)(1.f,velocity);
        auto stream=[&](int k,float rate) {
            float& v=carry[k];
            v+=step*rate;
            while(v>=1) {
                v-=1;
                float u=random();
                emit(k,C-dx*u,C-dy*u);
            }
        };
        // moon.gd 335-349: exactly one of the four velocity emitters.
        if(down) stream(red?3:1,25*(.05f+.95f*speed));
        else stream(red?2:0,(red?25.f/1.5f:26.f)*speed);
        constexpr DWORD colors[]={0xffffa7,0x3dd7ef,0xff3856,0xf0294d,0x3dd7ef,0xff617c};
        for(int i=count-1;i>=0;--i) {
            auto& q=pool[i];
            float t=q.age/q.life;
            float x=q.x+q.vx*q.age,y=q.y+(q.vy+.5f*q.g*q.age)*q.age;
            if(t>=1 || x<-12 || y<-12 || x>N+12 || y>N+12) { q=pool[--count]; continue; }
            if(t<0) continue;
            int k=q.kind;
            bool dot=k==0 || k==2,fire=k==3;
            float fade=1-t*t*t;
            if(!dot && !fire) {
                // Hermite scale curve, end tangent -2.83029. Fade subpixel
                // remnants instead of replacing them with a square.
                float size=q.size*(1-t*t*(.16971f+.83029f*t));
                int n=std::clamp(static_cast<int>(size+.5f),6,20);
                stamp(stars[n],n,n,1,x,y,static_cast<float>(n),colors[k],
                      static_cast<int>(255*fade*(std::min)(1.f,size/6)));
            } else {
                stamp(dot?atlas+16384:atlas+16393,dot?3:21,dot?3:23,1,
                      x,y,q.size*(dot?fade:1),colors[k],static_cast<int>(255*(fire?1-t:fade)));
            }
        }
        fireBody.draw(pixels,atlas+16393,red,down,dx,dy,dt,velocity);
        pending=fireBody.active() || count || down || red || after>0 || power>0 || speed>0;
        return SUCCEEDED(layer.paint(pixels,N,true));
    }
};
