#pragma once
#include <chrono>
#include <cmath>

// World sprite tracks. Time in seconds, clockwise rotation in radians.
class LunarMotion {
    using Clock=std::chrono::steady_clock;
    enum class Act { Rest, Press, Release, Hover, Return };
    Act act=Act::Rest;
    Clock::time_point start{},still=Clock::now();
    struct Key { float t,v; };
    template<size_t N>
    static float curve(float t,const Key (&keys)[N],bool cubic=true) {
        for(size_t i=1;i<N;++i) {
            if(t>=keys[i].t) continue;
            float u=(t-keys[i-1].t)/(keys[i].t-keys[i-1].t);
            float a=keys[i-1].v,b=keys[i].v;
            if(!cubic) return a+(b-a)*u;
            float pre=i>1 ? keys[i-2].v : a;
            float post=i+1<N ? keys[i+1].v : b;
            return .5f*(2*a+(b-pre)*u+(2*pre-5*a+4*b-post)*u*u+
                        (3*(a-b)+post-pre)*u*u*u);
        }
        return keys[N-1].v;
    }
    void begin(Act next) { act=next; start=still=Clock::now(); changed=true; }
public:
    bool enabled=true,hover=false,red=false,down=false,changed=true;
    bool moving() const { return act!=Act::Rest; }
    int index() const { return (red?2:0)+(down?1:0); }
    void reset() { down=false; begin(Act::Rest); }
    void click(bool on) {
        if(on==down) return;
        down=on;
        if(!on) red=false;
        begin(!enabled ? Act::Rest : on ? Act::Press : Act::Release);
    }
    void returnToWorld() { if(!down && enabled) begin(Act::Return); }
    void movement(bool moved) {
        if(!enabled || !hover || down) return;
        if(moved) {
            still=Clock::now();
            if(act==Act::Hover) begin(Act::Rest);
        } else if(act==Act::Rest && Clock::now()-still>=std::chrono::milliseconds(800))
            begin(Act::Hover);
    }
    void evaluate(float& angle,float& scale) {
        static constexpr Key pressR[]={{0,-.472984f},{.12f,.178024f},{.233333f,-.0436332f},
            {.433333f,.0174533f},{.7f,0},{1,0}};
        static constexpr Key pressS[]={{0,.9f},{.131656f,1.05f},{.255789f,.98f},{.458915f,1},{1,1}};
        static constexpr Key outR[]={{0,.132585f},{.133333f,-.268781f},{.266667f,.0349066f},{.4f,0}};
        static constexpr Key outS[]={{0,1.1f},{.133333f,.95f},{.4f,1}};
        static constexpr Key hoverR[]={{0,0},{.0666667f,.279253f},{.166667f,-.3735f},
            {.3f,.123918f},{.466667f,-.0698132f},{.7f,.0349066f},{.966667f,0},{5,0}};
        static constexpr Key upS[]={{0,.749f},{.133333f,.95f},{.4f,1}};
        const float t=std::chrono::duration<float>(Clock::now()-start).count();
        angle=0; scale=1;
        if(act==Act::Press && t<1) { angle=curve(t,pressR); scale=curve(t,pressS); }
        else if(act==Act::Release && t<.4f) { angle=curve(t,outR); scale=curve(t,outS); }
        else if(act==Act::Return && t<.4f) scale=curve(t,upS);
        else if(act==Act::Hover) angle=curve(std::fmod(t,1.5f),hoverR,false);
        else act=Act::Rest;
        changed=false;
    }
};
