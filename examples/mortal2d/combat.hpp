#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Mortal {
enum class Move { None, Punch, Kick, Uppercut, Special, Super };
struct Controls { float axis=0; bool jump=false,crouch=false,block=false; Move attack=Move::None; };
struct MoveData { float windup,active,recovery,range,damage,stun,push; };
inline MoveData data(Move m) {
    switch(m) {
    case Move::Punch: return {.08f,.09f,.16f,102,6,.23f,19};
    case Move::Kick: return {.16f,.12f,.23f,153,10,.30f,33};
    case Move::Uppercut: return {.18f,.12f,.38f,112,15,.58f,52};
    case Move::Special: return {.25f,.08f,.40f,900,11,.36f,34};
    case Move::Super: return {.34f,.16f,.52f,900,27,.75f,88};
    default: return {0,0,0,0,0,0,0};
    }
}
struct Fighter {
    int character=0, facing=1,wins=0,combo=0;
    float x=0,y=0,vy=0,hp=100,meter=0,stun=0,clock=0,walk=0,comboClock=0,flash=0,poison=0,frozen=0;
    bool crouching=false,blocking=false,connected=false,spawned=false;
    Move move=Move::None;
};
struct Projectile { int owner=0; float x=0,y=0,vx=0; bool super=false; };
struct Impact { float x=0,y=0; int owner=0; bool blocked=false,super=false; };
enum class Phase { Intro, Fight, RoundOver, Finish, MatchOver };
class Match {
public:
    std::array<Fighter,2> f{};
    std::vector<Projectile> shots;
    std::vector<Impact> impacts;
    Phase phase=Phase::Intro;
    float phaseTime=0,remaining=99,freeze=0;
    int round=1,winner=-1,stage=0;
    bool training=false,execution=false;
    std::uint32_t rng=0x73a9b214u;
    std::uint32_t random() { rng^=rng<<13; rng^=rng>>17; rng^=rng<<5; return rng; }
    void reset(int a,int b,bool practice=false) {
        f={}; f[0].character=a; f[1].character=b; training=practice;
        round=1; winner=-1; execution=false; resetRound();
    }
    void resetRound() {
        for(int i=0;i<2;++i) {
            const auto old=f[i]; f[i]=Fighter{}; f[i].character=old.character; f[i].wins=old.wins;
            f[i].x=i==0?-240.f:240.f; f[i].facing=i==0?1:-1;
            f[i].meter=old.meter*.5f;
        }
        shots.clear(); impacts.clear(); phase=Phase::Intro; phaseTime=0; remaining=99; freeze=0;
    }
    bool grounded(const Fighter& a) const { return a.y>=-.01f; }
    bool startAttack(int i,Move m) {
        auto& a=f[i]; if(m==Move::None || a.stun>0 || a.blocking) return false;
        if(a.move!=Move::None) {
            const auto d=data(a.move);
            // Confirmed normals can cancel into a different attack during recovery.
            if(!a.connected || a.clock<d.windup+d.active || m==a.move || a.move==Move::Super) return false;
        }
        if((m==Move::Special||m==Move::Super)&&!grounded(a)) return false;
        if(m==Move::Super && a.meter<100) return false;
        if(m==Move::Super) a.meter=0;
        a.move=m; a.clock=0; a.connected=false; a.spawned=false; return true;
    }
    void damage(int attacker,float amount,float y,bool super,bool low=false,Move source=Move::None) {
        auto& a=f[attacker]; auto& b=f[1-attacker];
        if(b.hp<=0) return;
        const bool guard=b.blocking && grounded(b) && (!low||b.crouching);
        const float scale=std::max(.45f,1.f-static_cast<float>(a.combo)*.09f);
        b.hp=std::max(0.f,b.hp-amount*(guard?.12f:scale));
        const auto d=data(source==Move::None?a.move:source);
        b.stun=guard?.13f:std::max(.23f,d.stun); b.flash=.12f;
        b.x=std::clamp(b.x+static_cast<float>(a.facing)*(guard?9.f:std::max(22.f,d.push)),-535.f,535.f);
        if(!guard) {
            b.move=Move::None;
            if(a.move==Move::Uppercut) { b.vy=-510; b.y=std::min(-1.f,b.y); }
            a.combo=a.comboClock>0?a.combo+1:1; a.comboClock=.95f;
            if(source==Move::Special) {
                if(a.character==0) {b.x=std::clamp(a.x+static_cast<float>(a.facing)*91,-535.f,535.f);b.stun=.65f;}
                if(a.character==1 && b.frozen<=0) {b.stun=1.15f;b.frozen=1.15f;}
                if(a.character==2) b.poison=3;
                if(a.character==4) {b.vy=-460;b.y=std::min(-1.f,b.y);b.stun=.6f;}
            }
        }
        a.meter=std::min(100.f,a.meter+(guard?3.f:9.f)); b.meter=std::min(100.f,b.meter+6.f);
        a.connected=true; freeze=super?.12f:.045f;
        impacts.push_back({b.x,y,attacker,guard,super});
    }
    Controls ai(int i,int difficulty=1) {
        Controls c; const auto& a=f[i]; const auto& b=f[1-i];
        const float dist=std::abs(a.x-b.x); const float dir=a.x<b.x?1.f:-1.f;
        if(phase!=Phase::Fight) return c;
        c.axis=dist>115?dir:dist<72?-dir:0;
        const auto roll=random()%1000;
        if(b.move!=Move::None && dist<180 && roll<static_cast<unsigned>(difficulty==0?160:difficulty==1?430:680)) {
            c.block=true; c.axis=0; c.crouch=b.move==Move::Kick;
        }
        for(const auto& p:shots) if(p.owner!=i && std::abs(p.x-a.x)<230) {
            c.block=roll<650; c.jump=roll>=650 && roll<780; c.axis=0;
        }
        if(a.move==Move::None && a.stun<=0 && !c.block) {
            if(a.meter>=100 && dist<390 && roll<55) c.attack=Move::Super;
            else if(dist>240 && roll<static_cast<unsigned>(10+difficulty*10)) c.attack=Move::Special;
            else if(dist<155 && roll<static_cast<unsigned>(40+difficulty*35))
                c.attack=dist>110?Move::Kick:(roll%3==0?Move::Uppercut:Move::Punch);
            else if(dist>170 && roll>988) c.jump=true;
        } else if(a.connected && a.clock>.18f && roll<90) c.attack=a.move==Move::Punch?Move::Kick:Move::Uppercut;
        return c;
    }
    void step(float dt,const std::array<Controls,2>& inputs) {
        impacts.clear();
        for(auto& a:f) a.flash=std::max(0.f,a.flash-dt);
        if(freeze>0) { freeze=std::max(0.f,freeze-dt); return; }
        phaseTime+=dt;
        if(phase==Phase::Intro) { if(phaseTime>2.2f) { phase=Phase::Fight; phaseTime=0; } return; }
        if(phase==Phase::RoundOver) { if(phaseTime>2.7f) { ++round; resetRound(); } return; }
        if(phase==Phase::Finish) {
            const int loser=1-winner;
            if(inputs[winner].attack==Move::Super || inputs[winner].attack==Move::Special) {
                execution=true; f[loser].vy=-700; f[loser].y=-1; f[loser].stun=5;
                impacts.push_back({f[loser].x,-110,winner,false,true}); phase=Phase::MatchOver; phaseTime=0;
            } else if(phaseTime>4) { phase=Phase::MatchOver; phaseTime=0; }
            return;
        }
        if(phase==Phase::MatchOver) {
            if(execution) { auto& b=f[1-winner]; b.vy+=1500*dt; b.y=std::min(0.f,b.y+b.vy*dt); }
            return;
        }
        if(!training) remaining=std::max(0.f,remaining-dt);
        for(int i=0;i<2;++i) {
            auto& a=f[i]; const auto& in=inputs[i];
            if(a.poison>0) {a.poison=std::max(0.f,a.poison-dt);a.hp=std::max(1.f,a.hp-dt*3);}
            a.frozen=std::max(0.f,a.frozen-dt);
            a.comboClock=std::max(0.f,a.comboClock-dt); if(a.comboClock<=0) a.combo=0;
            a.stun=std::max(0.f,a.stun-dt);
            if(a.move==Move::None && a.stun<=0) a.facing=a.x<f[1-i].x?1:-1;
            a.blocking=in.block && grounded(a) && a.move==Move::None && a.stun<=.14f;
            a.crouching=in.crouch && grounded(a) && a.move==Move::None;
            if(a.stun<=0 && a.move==Move::None) {
                if(!a.blocking&&!a.crouching) {
                    const float speed=205.f+static_cast<float>(a.character%3)*12.f;
                    a.x+=in.axis*speed*dt; a.walk=std::abs(in.axis)>.1f?a.walk+dt:0;
                } else a.walk=0;
                if(in.jump && grounded(a) && !a.blocking) { a.vy=-640; a.y=-1; }
            }
            if(a.stun<=0) startAttack(i,in.attack);
            if(!grounded(a)) { a.vy+=1750*dt; a.y+=a.vy*dt; if(a.y>=0) {a.y=0; a.vy=0;} }
            a.x=std::clamp(a.x,-535.f,535.f);
            if(a.move!=Move::None) {
                a.clock+=dt; const auto d=data(a.move);
                if(a.clock>=d.windup) {
                    if((a.move==Move::Special||a.move==Move::Super) && !a.spawned) {
                        if(a.character==3 && a.move==Move::Special) {
                            auto& b=f[1-i];
                            a.x=std::clamp(b.x+static_cast<float>(b.facing)*-95,-535.f,535.f);
                            a.facing=a.x<b.x?1:-1;
                            damage(i,9,b.y-100,false,false,Move::Special);
                        } else shots.push_back({i,a.x+static_cast<float>(a.facing)*65,a.y-112,static_cast<float>(a.facing)*(a.move==Move::Super?780.f:a.character==5?850.f:560.f),a.move==Move::Super});
                        a.spawned=true;
                    } else if(a.move!=Move::Special&&a.move!=Move::Super && a.clock<d.windup+d.active && !a.connected) {
                        const auto& b=f[1-i]; const float dx=(b.x-a.x)*static_cast<float>(a.facing);
                        const bool dodged=b.crouching && a.move==Move::Punch;
                        if(dx>=-15 && dx<d.range && std::abs(a.y-b.y)<(a.move==Move::Uppercut?185.f:95.f) && !dodged)
                            damage(i,d.damage,b.y-100,false,a.move==Move::Kick);
                    }
                }
                if(a.clock>d.windup+d.active+d.recovery) { a.move=Move::None; a.clock=0; }
            }
        }
        // Body collision only when fighters overlap vertically; jumping can cross up.
        if(std::abs(f[0].y-f[1].y)<100 && std::abs(f[0].x-f[1].x)<69) {
            const float sign=f[0].x<f[1].x?-1.f:1.f;
            const float push=(69-std::abs(f[0].x-f[1].x))*.5f;
            f[0].x=std::clamp(f[0].x+sign*push,-535.f,535.f); f[1].x=std::clamp(f[1].x-sign*push,-535.f,535.f);
        }
        for(auto it=shots.begin();it!=shots.end();) {
            const float old=it->x; it->x+=it->vx*dt; const auto& b=f[1-it->owner];
            const bool cross=std::min(old,it->x)-32<=b.x && std::max(old,it->x)+32>=b.x;
            if(cross && std::abs(it->y-(b.y-(b.crouching?55.f:110.f)))<(b.crouching?42.f:76.f)) {
                damage(it->owner,it->super?27.f:11.f,it->y,it->super,false,it->super?Move::Super:Move::Special); it=shots.erase(it);
            } else if(std::abs(it->x)>700) it=shots.erase(it); else ++it;
        }
        if(training) {
            for(auto& a:f) if(a.hp<=0 || (a.hp<100 && a.stun<=0 && phaseTime>2 && a.comboClock<=0)) { a.hp=100; }
        } else if(f[0].hp<=0 || f[1].hp<=0 || remaining<=0) {
            shots.clear(); winner=f[0].hp==f[1].hp?-1:(f[0].hp>f[1].hp?0:1);
            if(winner>=0) ++f[winner].wins;
            phase=winner>=0&&f[winner].wins>=2?Phase::Finish:Phase::RoundOver; phaseTime=0;
        }
    }
};
} // namespace Mortal
