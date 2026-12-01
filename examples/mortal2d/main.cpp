#include "combat.hpp"
#include "matrix/audio/audio.hpp"
#include "matrix/core/engine.hpp"
#include "matrix/renderer/rhi_device.hpp"
#include "matrix/renderer2d/renderer2d.hpp"
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

using namespace Matrix;
using namespace Mortal;
namespace {
constexpr float Pi=3.14159265f;
const std::array<const char*,6> Names={"SCORPION","SUB-ZERO","REPTILE","NOOB SAIBOT","ERMAC","RAIDEN"};
const std::array<const char*,6> Files={"cinder","glacier","viper","wraith","raze","volt"};
const std::array<const char*,6> Styles={"SPEAR / PULL IN","ICE BLAST / FREEZE","ACID / POISON","SHADOW TELEPORT","TELEKINETIC LIFT","LIGHTNING BOLT"};
const std::array<Color,6> Colors={Color::fromRgba8(239,126,56),Color::fromRgba8(94,195,245),Color::fromRgba8(126,209,104),Color::fromRgba8(180,139,232),Color::fromRgba8(228,78,101),Color::fromRgba8(235,207,101)};
const Color Gold=Color::fromRgba8(214,183,119),Muted=Color::fromRgba8(138,151,164),Ink=Color::fromRgba8(10,15,24);
enum class Screen { Title, Select, Game, Ending };
struct Particle { Vec2 p,v; Color c; float life,maxLife,size; };
struct Options { bool headless=false,demo=false,selfTest=false,inputTest=false; std::uint64_t frames=0; std::string capture; };

int selfTest() {
    int failures=0;
    auto check=[&](bool b,const char* label){std::printf("%s %s\n",b?"PASS":"FAIL",label); if(!b) ++failures;};
    Match m; m.reset(0,1); m.phase=Phase::Fight; m.f[0].x=-40; m.f[1].x=40;
    std::array<Controls,2> in{}; in[0].attack=Move::Punch;
    m.step(1.f/60,in); in={}; for(int i=0;i<12;++i)m.step(1.f/60,in);
    check(m.f[1].hp<100 && m.f[0].meter>0,"punch deals damage and builds meter");
    const float once=m.f[1].hp; for(int i=0;i<4;++i)m.step(1.f/60,in);
    check(m.f[1].hp==once,"one hit per attack active window");
    m.reset(0,1); m.phase=Phase::Fight; m.f[0].x=-40; m.f[1].x=40;
    in={}; in[1].block=true; m.step(1.f/60,in); in[0].attack=Move::Punch;
    m.step(1.f/60,in); in[0].attack=Move::None;
    for(int i=0;i<14;++i)m.step(1.f/60,in);
    check(m.f[1].hp>98 && m.f[1].hp<100,"guard reduces damage to chip");
    m.reset(0,1); m.phase=Phase::Fight;
    check(!m.startAttack(0,Move::Super),"super requires a full meter");
    m.f[0].meter=100; check(m.startAttack(0,Move::Super)&&m.f[0].meter==0,"super consumes meter");
    in={}; for(int i=0;i<100;++i)m.step(1.f/60,in);
    check(m.f[1].hp<=73,"swept projectile connects at long range");
    m.reset(0,1); m.phase=Phase::Fight; in={}; in[0].jump=true; m.step(1.f/60,in);
    check(m.f[0].y<0,"jump leaves the ground"); in={}; for(int i=0;i<120;++i)m.step(1.f/60,in);
    check(m.f[0].y==0 && m.f[0].vy==0,"jump lands cleanly");
    m.f[1].hp=0; m.step(1.f/60,in); check(m.phase==Phase::RoundOver&&m.f[0].wins==1,"round awards a win");
    for(int i=0;i<310;++i)m.step(1.f/60,in);
    m.f[1].hp=0; m.step(1.f/60,in); check(m.phase==Phase::Finish&&m.f[0].wins==2,"best of three reaches finisher window");
    in[0].attack=Move::Special; m.step(1.f/60,in); check(m.execution&&m.phase==Phase::MatchOver,"finisher completes the match");
    m.reset(0,1,true); m.phase=Phase::Fight; m.f[1].hp=0; m.step(1.f/60,{});
    check(m.f[1].hp==100&&m.phase==Phase::Fight,"training resets health");
    m.reset(0,1);m.phase=Phase::Fight;m.damage(0,11,-100,false,false,Move::Special);
    check(std::abs(m.f[1].x-m.f[0].x)<100,"Scorpion spear pulls opponent in");
    m.reset(1,0);m.phase=Phase::Fight;m.damage(0,11,-100,false,false,Move::Special);
    check(m.f[1].frozen>1&&m.f[1].stun>1,"Sub-Zero special freezes opponent");
    m.reset(2,0);m.phase=Phase::Fight;m.damage(0,11,-100,false,false,Move::Special);
    check(m.f[1].poison>0,"Reptile acid applies poison");
    m.reset(4,0);m.phase=Phase::Fight;m.damage(0,11,-100,false,false,Move::Special);
    check(m.f[1].vy<0,"Ermac special launches opponent");
    m.reset(3,0);m.phase=Phase::Fight;m.startAttack(0,Move::Special);
    for(int i=0;i<45;++i)m.step(1.f/60,{});
    check(m.f[0].x>m.f[1].x && m.f[1].hp<100,"Noob teleport crosses behind opponent and hits");
    m.reset(0,1); int hits=0;
    for(int i=0;i<24000 && m.phase!=Phase::MatchOver;++i) {m.step(1.f/60,{m.ai(0,2),m.ai(1,2)}); hits+=static_cast<int>(m.impacts.size());}
    check(m.phase==Phase::MatchOver && hits>10,"complete CPU match terminates with real combat");
    std::printf("%d failures\n",failures); return failures?1:0;
}

class Game final:public IApplication {
public:
    explicit Game(Options o):options_(std::move(o)){}
    bool inputTestPassed() const {return inputChecks_==6;}
    Result<void> onInitialize(Engine& engine) override {
        RHI::DeviceDesc d; d.backend=engine.config().headless?RHI::BackendKind::Null:RHI::BackendKind::Auto;
        d.nativeWindowHandle=engine.window()?engine.window()->nativeHandle():nullptr;
        d.width=1280; d.height=720;
        auto device=RHI::createRHIDevice(d); if(!device)return Result<void>::err(device.error());
        device_=std::move(device.value()); r_=std::make_unique<Renderer2D>(*device_);
        auto initialized=r_->initialize(); if(!initialized)return initialized;
        for(int i=0;i<6;++i) {
            auto tex=r_->loadTextureFromFile(std::string("assets/")+Files[i]+".tga",RHI::FilterMode::Linear);
            if(!tex)return Result<void>::err(tex.error()); fighters_[i]=tex.value();
        }
        auto arena=r_->loadTextureFromFile("assets/arena.tga",RHI::FilterMode::Linear);
        if(!arena)return Result<void>::err(arena.error()); arena_=arena.value();
        (void)audio_.initialize(engine.config().headless); createAudio();
        if(options_.demo) {mode_=0; selection_=0; opponent_=1; beginMatch(); match_.phase=Phase::Fight; match_.f[0].x=-125;match_.f[1].x=125;}
        return Result<void>::ok();
    }
    void onUpdate(Engine& engine,double delta) override {
        const float dt=options_.headless?1.f/60:std::min(.05f,static_cast<float>(delta));
        time_+=dt; shake_=std::max(0.f,shake_-dt*32); screenFlash_=std::max(0.f,screenFlash_-dt);
        auto& input=engine.input(); auto pressed=[&](KeyCode k){return input.isKeyPressed(k);};
        if(options_.inputTest) {
            ++inputFrame_;
            auto key=[&](KeyCode k,bool down){PlatformEvent e;e.type=down?PlatformEventType::KeyDown:PlatformEventType::KeyUp;e.data.key.key=k;engine.platform()->pushSyntheticEvent(e);};
            // Exercise the actual platform event queue -> InputSystem -> menu/combat path.
            if(inputFrame_==2||inputFrame_==8)key(KeyCode::Enter,true);
            if(inputFrame_==4||inputFrame_==10)key(KeyCode::Enter,false);
            if(inputFrame_==7&&screen_==Screen::Select)++inputChecks_;
            if(inputFrame_==14&&screen_==Screen::Game)++inputChecks_;
            if(inputFrame_==150)key(KeyCode::D,true);
            if(inputFrame_==200)key(KeyCode::D,false);
            if(inputFrame_==202)key(KeyCode::J,true);
            if(inputFrame_==204)key(KeyCode::J,false);
            if(inputFrame_==205&&match_.f[0].move==Move::Punch)++inputChecks_;
            if(inputFrame_==230)key(KeyCode::W,true);
            if(inputFrame_==232)key(KeyCode::W,false);
            if(inputFrame_==233&&match_.f[0].y<0)++inputChecks_;
            if(inputFrame_==250||inputFrame_==260)key(KeyCode::Escape,true);
            if(inputFrame_==252||inputFrame_==262)key(KeyCode::Escape,false);
            if(inputFrame_==254&&paused_)++inputChecks_;
            if(inputFrame_==264&&!paused_)++inputChecks_;
        }
        if(pressed(KeyCode::F11)&&engine.window()) {fullscreen_=!fullscreen_; (void)engine.window()->setMode(fullscreen_?WindowMode::BorderlessFullscreen:WindowMode::Windowed);}
        if(pressed(KeyCode::M)) {muted_=!muted_;audio_.setBusVolume(Audio::AudioBus::Master,muted_?0.f:.65f);}
        if(pressed(KeyCode::Escape)) {
            if(screen_==Screen::Game) {paused_=!paused_;sound(ui_);}
            else if(screen_==Screen::Select||screen_==Screen::Ending)screen_=Screen::Title;
            else engine.requestShutdown();
        }
        if(screen_==Screen::Title) {
            if(pressed(KeyCode::Up)||pressed(KeyCode::W)) {mode_=(mode_+2)%3;sound(ui_);}
            if(pressed(KeyCode::Down)||pressed(KeyCode::S)) {mode_=(mode_+1)%3;sound(ui_);}
            if(pressed(KeyCode::Left)||pressed(KeyCode::Right))difficulty_=(difficulty_+1)%3;
            if(pressed(KeyCode::Enter)||pressed(KeyCode::Space)) {screen_=Screen::Select;selectingP2_=false; ladder_=0; sound(gong_);}
        } else if(screen_==Screen::Select) {
            int& s=selectingP2_?opponent_:selection_;
            if(pressed(KeyCode::Left)||pressed(KeyCode::A)) {s=(s+5)%6;sound(ui_);}
            if(pressed(KeyCode::Right)||pressed(KeyCode::D)) {s=(s+1)%6;sound(ui_);}
            if(pressed(KeyCode::Up)||pressed(KeyCode::Down)||pressed(KeyCode::W)||pressed(KeyCode::S)) {s=(s+3)%6;sound(ui_);}
            if(pressed(KeyCode::Tab))stage_=(stage_+1)%3;
            if(pressed(KeyCode::Enter)||pressed(KeyCode::Space)) {
                if(mode_==1&&!selectingP2_) {selectingP2_=true;opponent_=(selection_+1)%6;sound(gong_);}
                else {if(mode_!=1)opponent_=(selection_+1+ladder_)%6;beginMatch();}
            }
        } else if(screen_==Screen::Game) {
            if(paused_) {
                if(pressed(KeyCode::Enter))paused_=false;
                if(pressed(KeyCode::Q)){screen_=Screen::Title;paused_=false;audio_.stopAll();musicPlaying_=false;}
                if(pressed(KeyCode::R)){paused_=false;beginMatch();}
            } else {
                if(mode_==2 && pressed(KeyCode::F2))trainingAI_=!trainingAI_;
                if(mode_==2 && pressed(KeyCode::R))beginMatch();
                std::array<Controls,2> controls={readControls(input,0),readControls(input,1)};
                if(options_.demo)controls[0]=match_.ai(0,2);
                if(mode_!=1)controls[1]=(options_.inputTest||(mode_==2&&!trainingAI_))?Controls{}:match_.ai(1,difficulty_);
                if(options_.demo&&match_.phase==Phase::Finish)controls[match_.winner].attack=Move::Special;
                const auto oldPhase=match_.phase;
                // Fixed simulation; edge-triggered actions are consumed once per rendered frame.
                accumulator_+=dt;
                bool first=true;
                while(accumulator_>=1.f/120) {
                    if(!first)for(auto& c:controls){c.jump=false;c.attack=Move::None;}
                    match_.step(1.f/120,controls); accumulator_-=1.f/120; first=false;
                    for(const auto& hit:match_.impacts)emitImpact(hit);
                }
                if(oldPhase!=match_.phase) {sound(match_.phase==Phase::Fight?gong_:roundSfx_);if(match_.phase==Phase::Finish)screenFlash_=.2f;}
                if(match_.phase==Phase::MatchOver && match_.phaseTime>1.6f && (pressed(KeyCode::Enter)||options_.demo)) {
                    if(mode_==0 && match_.winner==0) {++ladder_; if(ladder_>=5)screen_=Screen::Ending;else {opponent_=(selection_+1+ladder_)%6;stage_=(stage_+1)%3;beginMatch();}}
                    else {screen_=Screen::Select;selectingP2_=false;}
                }
            }
        } else if(pressed(KeyCode::Enter)) {screen_=Screen::Title;}
        for(auto& p:particles_) {p.life-=dt;p.p=p.p+p.v*dt;p.v.y+=310*dt;}
        std::erase_if(particles_,[](const Particle& p){return p.life<=0;});
    }
    void onRender(Engine& engine,double) override {
        if(engine.window() && engine.window()->width()>0 && engine.window()->height()>0) {
            const auto w=engine.window()->width(),h=engine.window()->height();
            if(w!=device_->swapchainWidth()||h!=device_->swapchainHeight())(void)device_->resizeSwapchain(w,h);
        }
        camera_.setViewport(device_->swapchainWidth(),device_->swapchainHeight());
        camera_.zoom=std::min(static_cast<float>(camera_.viewportWidth)/1280.f,static_cast<float>(camera_.viewportHeight)/720.f);
        camera_.position={0,0}; r_->beginScene(camera_,SortMode::SubmissionOrder);
        drawArena();
        if(screen_==Screen::Title)drawTitle();
        else if(screen_==Screen::Select)drawSelect();
        else if(screen_==Screen::Game)drawGame();
        else drawEnding();
        if(muted_)text("MUTED",{538,332},1.4f,Muted);
        (void)r_->endScene();
        ++rendered_;
        if(!options_.capture.empty()&&rendered_==options_.frames-1) {
            ImageData image;
            auto result=device_->readbackBackbuffer(image.rgbaPixels,image.width,image.height);
            if(result) {auto png=ImageLoader::encodePng(image);if(png){std::ofstream f(options_.capture,std::ios::binary);f.write(reinterpret_cast<const char*>(png.value().data()),static_cast<std::streamsize>(png.value().size()));}}
        }
    }
    void onShutdown(Engine&) noexcept override {
        audio_.shutdown();
        if(r_){for(auto& t:fighters_)r_->destroyTexture(t);r_->destroyTexture(arena_);r_->shutdown();}
    }
private:
    Controls readControls(const InputSystem& input,int player) {
        Controls c;
        const auto down=[&](KeyCode k){return input.isKeyDown(k);};
        const auto press=[&](KeyCode k){return input.isKeyPressed(k);};
        if(player==0) {
            c.axis=(down(KeyCode::D)?1.f:0.f)-(down(KeyCode::A)?1.f:0.f);
            c.jump=press(KeyCode::W);c.crouch=down(KeyCode::S);c.block=down(KeyCode::L);
            if(press(KeyCode::J))c.attack=c.crouch?Move::Uppercut:Move::Punch;
            if(press(KeyCode::K))c.attack=Move::Kick;
            if(press(KeyCode::I))c.attack=Move::Special;
            if(press(KeyCode::U))c.attack=Move::Super;
        } else {
            c.axis=(down(KeyCode::Right)?1.f:0.f)-(down(KeyCode::Left)?1.f:0.f);
            c.jump=press(KeyCode::Up);c.crouch=down(KeyCode::Down);c.block=down(KeyCode::P);
            if(press(KeyCode::Num1))c.attack=c.crouch?Move::Uppercut:Move::Punch;
            if(press(KeyCode::Num2))c.attack=Move::Kick;
            if(press(KeyCode::Num3))c.attack=Move::Special;
            if(press(KeyCode::Num4))c.attack=Move::Super;
        }
        return c;
    }
    void beginMatch() {
        screen_=Screen::Game;paused_=false; match_.reset(selection_,opponent_,mode_==2);match_.stage=stage_;
        particles_.clear();accumulator_=0;sound(gong_);
        if(!musicPlaying_){Audio::PlayParams params;params.bus=Audio::AudioBus::Music;params.loop=true;params.volume=.23f;audio_.play(music_,params);musicPlaying_=true;}
    }
    void sound(Audio::SoundHandle s){audio_.play(s);}
    void createAudio() {
        audio_.setBusVolume(Audio::AudioBus::Master,.65f);
        // Original synthesized impacts and a dark, pentatonic arena loop.
        auto make=[&](float seconds,int kind){
            Audio::SoundClip clip;clip.sampleRate=48000;const int count=static_cast<int>(48000*seconds);clip.samples.resize(static_cast<std::size_t>(count));
            std::uint32_t seed=3612;
            for(int i=0;i<count;++i) {
                const float t=static_cast<float>(i)/48000.f;seed=1664525u*seed+1013904223u;
                const float noise=static_cast<float>(seed&65535)/32768.f-1;
                float sample=0;
                if(kind==0)sample=(std::sin(2*Pi*(100*t-70*t*t))*.75f+noise*.4f)*std::exp(-t*20);
                if(kind==1)sample=(std::sin(2*Pi*740*t)*.4f+std::sin(2*Pi*1120*t)*.3f+noise*.2f)*std::exp(-t*16);
                if(kind==2)sample=(std::sin(2*Pi*110*t)+.4f*std::sin(2*Pi*163*t)+.2f*std::sin(2*Pi*224*t))*std::exp(-t*3)*.45f;
                if(kind==3)sample=std::sin(2*Pi*660*t)*std::exp(-t*45)*.3f;
                if(kind==4) {
                    const float beat=std::fmod(t,.5f),bar=std::fmod(t,2.f);
                    const std::array<float,8> notes={55,55,65.406f,55,73.416f,65.406f,49,49};
                    const float freq=notes[static_cast<std::size_t>(t/2.f)%8];
                    sample=.18f*std::sin(2*Pi*freq*t)+.09f*std::sin(2*Pi*freq*2*t);
                    sample+=.35f*std::sin(2*Pi*(65*beat-90*beat*beat))*std::exp(-beat*23);
                    sample+=noise*.06f*std::exp(-std::fmod(t,.25f)*80);
                    sample+=.10f*std::sin(2*Pi*freq*4*t)*std::exp(-bar*2);
                    const float fade=std::min({1.f,t*10,(seconds-t)*10});sample*=fade;
                }
                clip.samples[static_cast<std::size_t>(i)]=std::clamp(sample,-.95f,.95f);
            }
            return audio_.registerClip(std::move(clip));
        };
        hit_=make(.3f,0);block_=make(.25f,1);gong_=make(1.4f,2);ui_=make(.12f,3);roundSfx_=make(2.f,2);music_=make(16.f,4);
    }
    void emitImpact(const Impact& hit) {
        sound(hit.blocked?block_:hit_);shake_=hit.super?11.f:hit.blocked?2.f:5.f;
        if(hit.super)screenFlash_=.16f;
        for(int i=0;i<(hit.super?65:hit.blocked?16:28);++i) {
            const float angle=static_cast<float>(match_.random()%6283)/1000;
            const float speed=70+static_cast<float>(match_.random()%370);
            const float life=.18f+static_cast<float>(match_.random()%400)/1000;
            const Color col=hit.blocked?Color::cyan():i%3==0?Color::white():Colors[match_.f[hit.owner].character];
            particles_.push_back({{hit.x,230+hit.y},{std::cos(angle)*speed,std::sin(angle)*speed},col,life,life,i%4==0?5.f:2.f});
        }
    }
    void quad(Vec2 p,Vec2 size,Color c){r_->drawQuad(p,size,c);}
    void glow(Vec2 p,Vec2 size,Color c) {SpriteDesc s;s.texture=r_->radialLightTexture();s.position=p;s.size=size;s.color=c;r_->drawSprite(s);}
    void line(Vec2 a,Vec2 b,float w,Color c){r_->drawLine(a,b,w,c);}
    void text(const std::string& s,Vec2 p,float scale,Color c=Color::white()) {r_->drawText(s,p,scale,c);}
    void centered(const std::string& s,float y,float scale,Color c=Color::white()) {text(s,{-static_cast<float>(s.size())*6*scale*.5f,y},scale,c);}
    void panel(Vec2 p,Vec2 size,Color border=Gold) {quad(p,size,{.025f,.04f,.065f,.94f});r_->drawRectOutline({p.x-size.x*.5f,p.y-size.y*.5f,size.x,size.y},1,border);}
    void drawArena() {
        SpriteDesc bg;bg.texture=arena_;bg.size={1280,720};
        if(stage_==1)bg.color={.68f,.85f,1.f,1};else if(stage_==2)bg.color={1,.64f,.54f,1};
        r_->drawSprite(bg);
        // Torch braziers, drifting ash, and slow fog give the painted arena movement.
        for(float x:{-455.f,455.f}) {
            quad({x,168},{12,95},Ink);quad({x,133},{44,10},Gold);
            for(int k=0;k<5;++k) {
                const float flick=std::sin(time_*9+static_cast<float>(k)*2+x);
                const float radius=14-static_cast<float>(k)*2+flick;
                glow({x+std::sin(time_*5+static_cast<float>(k))*5,116-static_cast<float>(k)*5},{radius*2,radius*3},{1,.3f+static_cast<float>(k)*.1f,.08f,.95f});
            }
        }
        for(int i=0;i<35;++i) {
            const float fi=static_cast<float>(i);
            const float x=std::fmod(fi*137+time_*(9+static_cast<float>(i%5)),1320.f)-660;
            const float y=std::fmod(fi*79-time_*13+9000,620.f)-300;
            quad({x,y},{1.5f,2.5f},{.9f,.65f,.34f,.35f});
        }
        quad({0,330},{1280,60},{.02f,.035f,.055f,.75f});
    }
    void drawFighter(int ch,float x,float feet,float size,int row,int frame,bool flip,Color tint=Color::white()) {
        SpriteDesc s;s.texture=fighters_[ch];s.position={x,feet};s.size={size,size};s.origin={.5f,234.f/256};
        s.uv={static_cast<float>(frame)/8,static_cast<float>(row)/12,1.f/8,1.f/12};s.flipX=flip;s.color=tint;r_->drawSprite(s);
    }
    void emblem(float x,float y,float radius) {
        glow({x,y},{radius*2.5f,radius*2.5f},{.18f,.22f,.29f,.9f});
        for(int i=0;i<64;++i) {const float a=static_cast<float>(i)*2*Pi/64,b=a+2*Pi/64;line({x+std::cos(a)*radius,y+std::sin(a)*radius},{x+std::cos(b)*radius,y+std::sin(b)*radius},2,Gold);}
        // A rising phoenix seal, original vector mark.
        for(float sign:{-1.f,1.f}) {
            line({x,y+radius*.6f},{x+sign*radius*.18f,y-radius*.4f},5,Gold);
            line({x,y},{x+sign*radius*.7f,y-radius*.45f},7,Gold);
            line({x+sign*radius*.7f,y-radius*.45f},{x+sign*radius*.4f,y+radius*.15f},5,Gold);
            line({x+sign*radius*.4f,y+radius*.15f},{x+sign*radius*.15f,y-radius*.05f},5,Gold);
        }
        r_->drawCircle({x,y-radius*.45f},radius*.1f,Gold,12);
    }
    void drawTitle() {
        quad({0,0},{1280,720},{.01f,.02f,.04f,.69f});
        drawFighter(0,-437,265,490,0,static_cast<int>(time_*7)%8,false,{.7f,.65f,.6f,1});
        drawFighter(1,437,265,490,0,static_cast<int>(time_*7)%8,true,{.65f,.7f,.8f,1});
        emblem(0,-210,57);
        centered("MORTAL",-119,9.5f,Gold);centered("KOMBAT 2D",-33,5,Color::white());
        centered("SIX WARRIORS. ONE SURVIVOR.",33,1.8f,Muted);
        const std::array<const char*,3> items={"ARCADE LADDER","LOCAL VERSUS","TRAINING"};
        for(int i=0;i<3;++i) {
            const float y=97+static_cast<float>(i)*45;
            if(i==mode_){panel({0,y+9},{322,37},Gold);text(">",{-144,y},2,Gold);text("<",{132,y},2,Gold);}
            centered(items[i],y,2.3f,i==mode_?Color::white():Muted);
        }
        const std::array<const char*,3> diff={"APPRENTICE","WARRIOR","MASTER"};
        centered(std::string("<  ")+diff[difficulty_]+"  >",251,1.7f,Gold);
        centered("W/S SELECT   ENTER CONFIRM   LEFT/RIGHT DIFFICULTY",291,1.4f,Muted);
        centered("MATRIX ENGINE  /  ASSETENGINE CHARACTER PIPELINE",336,1.25f,Muted);
    }
    void drawSelect() {
        quad({0,0},{1280,720},{.01f,.02f,.04f,.81f});
        centered(selectingP2_?"PLAYER TWO - CHOOSE YOUR FIGHTER":"CHOOSE YOUR FIGHTER",-315,3.2f,Gold);
        centered(mode_==0?"ARCADE / FIVE OPPONENTS":mode_==1?"LOCAL / TWO PLAYERS":"TRAINING / UNLIMITED TIME",-273,1.6f,Muted);
        const int selected=selectingP2_?opponent_:selection_;
        drawFighter(selected,-441,218,474,0,static_cast<int>(time_*7)%8,false);
        text(Names[selected],{-585,252},3,Colors[selected]);text(Styles[selected],{-585,287},1.6f,Muted);
        for(int i=0;i<6;++i) {
            const float x=-85+static_cast<float>(i%3)*215,y=-130+static_cast<float>(i/3)*210;
            panel({x,y+56},{197,190},i==selected?Gold:Color{.17f,.23f,.29f,1});
            quad({x,y+59},{191,182},i==selected?Color{.1f,.12f,.15f,1}:Color{.025f,.04f,.06f,1});
            drawFighter(i,x,y+131,206,0,static_cast<int>(time_*7)%8,false);
            quad({x,y+129},{192,36},Ink);text(Names[i],{x-78,y+121},2,i==selected?Gold:Muted);
            if(i==selection_&&selectingP2_)text("P1",{x-87,y-27},1.5f,Color::cyan());
        }
        const std::array<const char*,3> stages={"MOON TEMPLE","FROZEN SANCTUM","EMBER COURT"};
        centered(std::string("ARENA: ")+stages[stage_]+"   [TAB]",290,1.6f,Gold);
        centered("WASD / ARROWS SELECT     ENTER LOCK IN     ESC BACK",330,1.4f,Muted);
    }
    int animationRow(const Fighter& a,int index) const {
        if((match_.phase==Phase::MatchOver||match_.phase==Phase::RoundOver)&&match_.winner==index)return 10;
        if(a.hp<=0)return match_.phase==Phase::Finish?8:9;
        if(a.stun>0)return 8;
        if(a.move==Move::Punch)return 4;if(a.move==Move::Kick)return 5;if(a.move==Move::Uppercut)return 6;
        if(a.move==Move::Special||a.move==Move::Super)return 11;
        if(a.blocking)return 7;if(a.crouching)return 3;if(a.y<0)return 2;if(a.walk>0)return 1;return 0;
    }
    void drawGame() {
        const float shake=shake_*std::sin(time_*133);
        for(int i=0;i<2;++i) {
            const auto& a=match_.f[i];
            SpriteDesc shadow;shadow.texture=r_->radialLightTexture();shadow.position={a.x,233};shadow.size={142,26};shadow.color={0,0,0,.75f};r_->drawSprite(shadow);
            const int row=animationRow(a,i);
            int frame=static_cast<int>(time_*9)%8;
            if(a.move!=Move::None) {const auto d=data(a.move);frame=std::min(7,static_cast<int>(a.clock/(d.windup+d.active+d.recovery)*8));}
            if(row==9)frame=std::min(7,static_cast<int>(match_.phaseTime*7));
            Color tint=Color::white();if(a.flash>0)tint={1,.45f,.4f,1};
            if(a.frozen>0)tint={.4f,.85f,1,1};else if(a.poison>0)tint={.65f,1,.55f,1};
            drawFighter(a.character,a.x+shake,230+a.y,350,row,frame,a.facing<0,tint);
            if(a.blocking) {
                const float x=a.x+static_cast<float>(a.facing)*52;
                for(int n=0;n<10;++n) {const float a0=-1.2f+static_cast<float>(n)*.24f,a1=a0+.24f;line({x+static_cast<float>(a.facing)*std::cos(a0)*24,132+a.y+std::sin(a0)*74},{x+static_cast<float>(a.facing)*std::cos(a1)*24,132+a.y+std::sin(a1)*74},2,{.4f,.8f,1,.55f});}
            }
        }
        for(const auto& p:match_.shots) {
            const Color c=Colors[match_.f[p.owner].character];
            if(match_.f[p.owner].character==0&&!p.super)line({match_.f[p.owner].x,118+match_.f[p.owner].y},{p.x,p.y+230},2,Gold);
            SpriteDesc halo;halo.texture=r_->radialLightTexture();halo.position={p.x,p.y+230};halo.size={p.super?148.f:90.f,p.super?112.f:64.f};halo.color={c.r,c.g,c.b,.7f};r_->drawSprite(halo);
            const float dir=p.vx>0?1.f:-1.f;
            for(int n=5;n>=0;--n) {const float radius=(p.super?20.f:12.f)-static_cast<float>(n);glow({p.x-dir*static_cast<float>(n)*7,p.y+230+std::sin(time_*35+static_cast<float>(n))*4},{radius*2,radius*2},{c.r,c.g,c.b,1-static_cast<float>(n)*.12f});}
            glow({p.x+dir*5,p.y+230},{p.super?28.f:18.f,p.super?28.f:18.f},Color::white());
        }
        for(const auto& p:particles_) {
            const float alpha=p.life/p.maxLife;Color c=p.c;c.a=alpha;
            line(p.p,p.p-p.v*.025f,p.size,c);
        }
        if(screenFlash_>0)quad({0,0},{1280,720},{1,.8f,.6f,screenFlash_*1.6f});
        drawHud();
        if(match_.phase==Phase::Intro) {
            centered("ROUND "+std::to_string(match_.round),-90,6,Gold);
            centered(match_.phaseTime>1.3f?"FIGHT":"READY",-15,8,match_.phaseTime>1.3f?Color::red():Color::white());
        }
        if(match_.phase==Phase::RoundOver) {
            centered(match_.winner<0?"DRAW":std::string(Names[match_.f[match_.winner].character])+" WINS",-85,5,Gold);
            centered("NEXT ROUND",-23,2,Muted);
        }
        if(match_.phase==Phase::Finish) {
            centered("FINISH HIM",-90,6.5f,Color::red());
            centered(match_.winner==0?"PRESS I OR U TO UNLEASH YOUR FINISHER":"FINAL MOMENT",-26,1.8f,Gold);
        }
        if(match_.phase==Phase::MatchOver) {
            quad({0,-44},{1280,170},{.015f,.02f,.035f,.78f});
            centered(match_.execution?"FATALITY":"VICTORY",-107,6.3f,match_.execution?Color::red():Gold);
            centered(std::string(Names[match_.f[match_.winner<0?0:match_.winner].character])+" WINS",-40,3,Color::white());
            centered(mode_==0&&match_.winner==0?"ENTER - NEXT OPPONENT":"ENTER - SELECT FIGHTER",4,1.6f,Gold);
        }
        if(paused_) {
            quad({0,0},{1280,720},{.01f,.02f,.04f,.8f});panel({0,0},{520,270});
            centered("PAUSED",-93,5,Gold);centered("ENTER / ESC - RESUME",-21,2,Color::white());
            centered("R - RESTART MATCH",22,1.8f,Muted);centered("Q - MAIN MENU",62,1.8f,Muted);
        }
    }
    void drawHud() {
        quad({0,-301},{1280,118},{.015f,.023f,.04f,.94f});
        for(int i=0;i<2;++i) {
            const auto& a=match_.f[i];const float sign=i==0?1.f:-1.f,x=i==0?-580.f:580.f;
            const Color c=Colors[a.character];
            text(Names[a.character],{i==0?-577.f:577.f-static_cast<float>(std::strlen(Names[a.character]))*13.2f,-329},2.2f,Gold);
            if(i==1)text(mode_==1?"PLAYER 2":mode_==2?"TRAINING":"CPU",{358,-329},1.25f,Muted);
            else text("PLAYER 1",{-340,-329},1.25f,Muted);
            const float barCenter=i==0?-329.f:329.f;
            panel({barCenter,-282},{506,27},{.46f,.42f,.32f,1});
            const float width=496*a.hp/100;
            quad({x+sign*width*.5f,-282},{width,19},a.hp>25?Color{.65f,.72f,.38f,1}:Color{.75f,.16f,.2f,1});
            quad({x+sign*width*.5f,-287},{width,3},{1,1,.8f,.35f});
            for(int win=0;win<2;++win)r_->drawCircle({x+sign*(10+static_cast<float>(win)*22),-250},5,win<a.wins?Gold:Color{.18f,.22f,.28f,1},12);
            const float meterWidth=240*a.meter/100;
            quad({x+sign*120,284},{244,12},{.07f,.1f,.15f,1});
            quad({x+sign*meterWidth*.5f,284},{meterWidth,7},c);
            text(a.meter>=100?"SUPER READY": "ENERGY",{i==0?-578.f:435.f,299},1.4f,a.meter>=100?Gold:Muted);
            if(a.combo>=2 && a.comboClock>0) {
                text(std::to_string(a.combo)+" HIT COMBO",{i==0?-574.f:365.f,-195},2.2f,c);
            }
        }
        panel({0,-289},{92,84},Gold);
        centered(mode_==2?"--":std::to_string(static_cast<int>(std::ceil(match_.remaining))),-312,4.3f,Color::white());
        centered("ROUND "+std::to_string(match_.round),-266,1.05f,Gold);
        if(mode_==0)centered("LADDER "+std::to_string(ladder_+1)+" / 5",292,1.4f,Gold);
        if(mode_==2)centered(trainingAI_?"F2: CPU ON / R: RESET":"F2: CPU OFF / R: RESET",292,1.3f,Gold);
        if(mode_==1)centered("LOCAL VERSUS",292,1.4f,Gold);
        text("P1  A/D MOVE  W JUMP  S CROUCH  J PUNCH  K KICK  L BLOCK  I POWER  U SUPER",{-600,335},1.15f,Muted);
        if(mode_==1)text("P2  ARROWS MOVE/JUMP/CROUCH   1 PUNCH  2 KICK  P BLOCK  3 POWER  4 SUPER",{-600,318},1.1f,Muted);
        else text("S + J UPPERCUT   /   J > K > S+J COMBO   /   ESC PAUSE   M MUTE   F11 FULLSCREEN",{-600,318},1.1f,Muted);
    }
    void drawEnding() {
        quad({0,0},{1280,720},{.01f,.02f,.04f,.85f});emblem(0,-215,65);
        centered("THE LAST WARRIOR",-113,5,Gold);
        drawFighter(selection_,0,224,340,10,static_cast<int>(time_*8)%8,false);
        centered(std::string(Names[selection_])+" HAS CONQUERED THE TEMPLE",256,2,Gold);
        centered("ENTER - RETURN TO MAIN MENU",314,1.8f,Muted);
    }
    Options options_;
    std::unique_ptr<RHI::IRHIDevice> device_;
    std::unique_ptr<Renderer2D> r_;
    std::array<Texture2D,6> fighters_{};Texture2D arena_{};Camera2D camera_;
    Audio::AudioEngine audio_;Audio::SoundHandle hit_{},block_{},gong_{},ui_{},roundSfx_{},music_{};
    Match match_;std::vector<Particle> particles_;
    Screen screen_=Screen::Title;
    int mode_=0,selection_=0,opponent_=1,difficulty_=1,stage_=0,ladder_=0;
    bool paused_=false,fullscreen_=false,muted_=false,selectingP2_=false,trainingAI_=false,musicPlaying_=false;
    float time_=0,shake_=0,screenFlash_=0,accumulator_=0;
    std::uint64_t rendered_=0;
    int inputFrame_=0,inputChecks_=0;
};
}

int main(int argc,char** argv) {
    Options opt;
    for(int i=1;i<argc;++i) {
        if(std::strcmp(argv[i],"--headless")==0)opt.headless=true;
        else if(std::strcmp(argv[i],"--demo")==0)opt.demo=true;
        else if(std::strcmp(argv[i],"--self-test")==0)opt.selfTest=true;
        else if(std::strcmp(argv[i],"--input-test")==0){opt.inputTest=true;opt.headless=true;opt.frames=280;}
        else if(std::strcmp(argv[i],"--frames")==0&&i+1<argc)opt.frames=std::strtoull(argv[++i],nullptr,10);
        else if(std::strcmp(argv[i],"--capture")==0&&i+1<argc)opt.capture=std::filesystem::absolute(argv[++i]).string();
    }
    if(opt.selfTest)return selfTest();
    // Asset lookup remains stable when launched through Explorer or a shortcut.
#ifdef _WIN32
    wchar_t path[32768]{};const auto len=GetModuleFileNameW(nullptr,path,32768);
    if(len>0)std::filesystem::current_path(std::filesystem::path(path).parent_path());
#else
    std::filesystem::current_path(std::filesystem::absolute(argv[0]).parent_path());
#endif
    EngineConfig cfg;cfg.appName="MORTAL2D";cfg.window.title="MORTAL2D | Matrix Engine";
    cfg.window.width=1280;cfg.window.height=720;cfg.pacing.targetFps=opt.headless?0:60;
    cfg.headless=opt.headless;cfg.maxFrames=opt.frames;cfg.logToConsole=false;
    Game game(opt);Engine engine;auto result=engine.initialize(cfg,&game);
    if(!result) {
        std::fprintf(stderr,"MORTAL2D: %s\n",result.error().message.c_str());
#ifdef _WIN32
        if(!opt.headless)MessageBoxA(nullptr,result.error().message.c_str(),"MORTAL2D launch error",MB_OK|MB_ICONERROR);
#endif
        return 1;
    }
    auto run=engine.run();engine.shutdown();
    if(opt.inputTest){std::printf("%s keyboard/menu integration\n",game.inputTestPassed()?"PASS":"FAIL");return game.inputTestPassed()?0:1;}
    return run?0:1;
}
