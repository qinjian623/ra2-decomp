// SPDX-License-Identifier: GPL-3.0-or-later
#include <SDL3/SDL.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <windows.h>
#include <dsound.h>
#include "always.h"
#include "components.h"
#include "globals.h"
#include "goptions.h"
#include "geometry.h"
#include "voc.h"
#include "feedback.h"
#include "game_save.h"
#include "../../audio/library.h"
#include "../../native/game_archive.h"
#include "../../native/settings.h"

extern int AudioEventsCount, Audio_Static_Sound_Count;
extern volatile int DAT_00B1D3D8;
extern bool DAT_008464AC;
extern IDirectSound* GetDirectSoundObject();
SDL_AudioDeviceID ra2_test_audio_id(IDirectSound*);

namespace {
using namespace ra2::simulation::production;
using ra2::audio::Kind;
using ra2::audio::Library;
using ra2::game::Packages;
#define CHECK(e) do { if (!(e)) { \
    std::fprintf(stderr, "feedback:%d: %s (SDL %s)\n", __LINE__, #e, SDL_GetError()); \
    std::abort(); } } while (0)

struct Output {
    std::atomic<int> left{0}, right{0}, calls{0};
    SDL_AudioDeviceID id=ra2_test_audio_id(GetDirectSoundObject());

    Output()
    {
        CHECK(id && SDL_SetAudioPostmixCallback(id,observe,this));
    }
    ~Output()
    {
        CHECK(SDL_SetAudioPostmixCallback(id,nullptr,nullptr));
    }
    static void SDLCALL observe(void* user, const SDL_AudioSpec* spec, float* samples, int bytes)
    {
        if (spec->format!=SDL_AUDIO_F32 || spec->channels!=2 || bytes<8) return;
        auto& output=*static_cast<Output*>(user);
        output.left=std::lround(samples[0]*1000);
        output.right=std::lround(samples[1]*1000);
        ++output.calls;
    }
    // The fixture puts effects on the left and EVA on the right. Spatial
    // effects use camera panning, so only check that they are audible.
    static constexpr int audible=-1;
    void expect(Feedback& feedback, int left_level, int right_level)
    {
        auto end=SDL_GetTicks()+2400;
        int last=calls, hits=0;
        while (SDL_GetTicks()<end) {
            feedback.poll();
            if (last!=calls) {
                last=calls;
                bool match=(left_level==audible ? left>5 : std::abs(left-left_level)<6) &&
                           std::abs(right-right_level)<6;
                hits=match ? hits+1 : 0;
                if (hits==3) return;
            }
            SDL_Delay(4);
        }
        std::fprintf(stderr,"expected %d,%d got %d,%d events %d\n",
                     left_level,right_level,left.load(),right.load(),AudioEventsCount);
        std::abort();
    }
};

int id(const State& state, Item product, bool enemy=false)
{
    for (const auto& a : state.actors)
        if (a.item==product && a.enemy==enemy) return a.id;
    return -1;
}

void exercise(Library& library, Output& output)
{
    State state;
    CHECK(open(state));
    struct Cleanup { ~Cleanup() { close(); } } cleanup;
    Feedback feedback(state.cells);
    Replay log;
    auto tick=[&] {
        auto previous=state.ready;
        auto outcome=state.result;
        CHECK(step(state));
        feedback.changed(state,previous,outcome);
    };
    auto quiet=[&] {
        feedback.silence();
        CHECK(!AudioEventsCount && !Audio_Static_Sound_Count && !library.playing(Kind::voice));
        CHECK(!DAT_008464AC && DAT_00B1D3D8>0);
        output.expect(feedback,0,0);
    };
    auto resume=[&] {
        feedback.attach(state.cells);
        CHECK(DAT_008464AC && !DAT_00B1D3D8 && !library.playing(Kind::voice));
    };

    // The engine maps half volume to -10 dB, so a 0.25 sample mixes at 0.079.
    CHECK(log.issue(state,Action::order,Item::barracks));
    feedback.order(Action::order,Item::barracks,false);
    output.expect(feedback,79,375);
    for (int i=0; i<130; ++i) tick();
    CHECK(state.ready==Item::barracks);
    output.expect(feedback,0,250);
    quiet();
    resume();
    CHECK(log.issue(state,Action::place,0,13,19));
    CHECK(log.issue(state,Action::order,Item::infantry));
    feedback.order(Action::order,Item::infantry,false);
    CHECK(library.playing(Kind::voice));
    output.expect(feedback,0,125);
    quiet();
    resume();
    for (int i=0; i<170; ++i) tick();
    CHECK(id(state,Item::infantry)>0);
    CHECK(library.playing(Kind::voice));
    output.expect(feedback,Output::audible,250);

    Checkpoint checkpoint;
    CHECK(checkpoint.save());
    quiet();
    CHECK(checkpoint.load(state));
    resume();
    int foot=id(state,Item::infantry);
    CHECK(foot>0);
    feedback.select(foot);
    feedback.select(foot);
    CHECK(AudioEventsCount==1);
    output.expect(feedback,40,0);
    CHECK(log.save(state)==ReplayResult::ok);
    quiet();
    CHECK(log.load(state)==ReplayResult::ok);
    CHECK(!AudioEventsCount && !library.playing(Kind::voice));
    resume();
    output.expect(feedback,0,0);

    CHECK(log.issue(state,Action::order,Item::refinery));
    for (int i=0; i<320; ++i) tick();
    CHECK(log.issue(state,Action::place,0,16,22));
    for (int i=0; i<30; ++i) tick();
    quiet();
    resume();
    CHECK(log.issue(state,Action::harvest));
    feedback.order(Action::harvest,Item::harvester,false);
    output.expect(feedback,79,0);

    quiet();
    close();
    CHECK(open(state,true));
    resume();
    log={};
    // Center a map camera on the car, then pan beyond the sample's range.
    // The same engine event must become inaudible without changing volume.
    constexpr int cx=352-30*(18-17), cy=216-15*(18+17);
    const int fire=VocClass::FindIndex("Fire");
    CHECK(fire>=0);
    feedback.viewport(cx,cy,704,432);
    CHECK(VocClass::PlayAt(fire,Coord(Cell(18,17))));
    output.expect(feedback,158,0);
    quiet();
    resume();
    feedback.viewport(cx-5000,cy,704,432);
    CHECK(!VocClass::PlayAt(fire,Coord(Cell(18,17))));
    output.expect(feedback,0,0);
    feedback.viewport(cx,cy,704,432);
    int car=id(state,Item::vehicle), target=id(state,Item::yard,true);
    CHECK(log.issue(state,Action::attack,car,target));
    feedback.attack(car);
    output.expect(feedback,40,0);
    quiet();
    resume();
    while (state.shots.empty() && state.frame<210) tick();
    CHECK(!state.shots.empty() && !state.finished());
    output.expect(feedback,Output::audible,0);
    CHECK(checkpoint.save());
    quiet();
    CHECK(checkpoint.load(state));
    resume();
    CHECK(log.save(state)==ReplayResult::ok);
    quiet();
    CHECK(log.load(state)==ReplayResult::ok);
    CHECK(!state.shots.empty() && !AudioEventsCount && !library.playing(Kind::voice));
    resume();
    output.expect(feedback,0,0);
    feedback.move(car);
    output.expect(feedback,40,0);
}

void encounter(Output& output)
{
    namespace field=ra2::simulation::encounter;
    field::State state;
    CHECK(field::open(state));
    struct Cleanup { ~Cleanup() { field::close(); } } cleanup;
    Feedback feedback(state.cells,"MapCar","MapFoot");
    feedback.move(field::Side::vehicle);
    output.expect(feedback,158,0);
    feedback.silence();
    CHECK(field::reset(state));
    feedback.attach(state.cells);
    feedback.attack(field::Side::infantry);
    output.expect(feedback,79,0);
    feedback.silence();
    feedback.attach(state.cells);
    CHECK(field::attack(state));
    while (state.shots.empty() && state.frame<260) CHECK(field::step(state));
    CHECK(!state.shots.empty());
    output.expect(feedback,Output::audible,0);
}

void simple(const std::string& mode)
{
    Library library;
    ra2::game::load_settings(true);
    State state;
    CHECK(open(state));
    struct Cleanup { ~Cleanup() { close(); } } cleanup;
    Feedback feedback(state.cells);
    CHECK(order(state,Item::barracks));
    feedback.order(Action::order,Item::barracks,false);
    if (mode=="silent") {
        CHECK(library.items().empty() && !GetDirectSoundObject());
        for (int i=0; i<130; ++i) CHECK(step(state));
        CHECK(state.ready==Item::barracks);
    } else {
        Output output;
        if (mode=="muted") {
            CHECK(Options.SoundVolume==0.f && Options.VoiceVolume==.5f);
            output.expect(feedback,0,119);
        } else if (mode=="voice") output.expect(feedback,0,375);
        else {
            CHECK(mode=="sound");
            output.expect(feedback,79,0);
        }
    }
    feedback.silence();
    CHECK(reset(state));
    feedback.attach(state.cells);
    CHECK(step(state));
}
} // namespace

int main(int argc, char** argv)
{
    ra2::EngineComponents components;
    CHECK(components && SDL_Init(SDL_INIT_VIDEO));
    auto* window=SDL_CreateWindow("Field sound",100,100,SDL_WINDOW_HIDDEN);
    CHECK(window);
    MainWindow=reinterpret_cast<HWND>(window);
    if (argc==2) {
        simple(argv[1]);
    } else {
        {
            Packages packages;
            packages.mount_core();
            Library library(packages);
            CHECK(!library.items().empty());
            ra2::game::load_settings(true);
            CHECK(Options.SoundVolume==0.5f && Options.VoiceVolume==1.f);
            Output output;
            exercise(library,output);
            encounter(output);
            CHECK(!AudioEventsCount && !Audio_Static_Sound_Count && !library.playing(Kind::voice));
        }
        CHECK(!Library::current() && !GetDirectSoundObject());
        {
            Library menu;
            CHECK(menu.play(Kind::sound,"Click") && menu.play(Kind::voice,"EVA_Building"));
            menu.volume(Kind::sound,0.f);
            menu.volume(Kind::voice,.5f);
            CHECK(ra2::game::save_settings({}));
        }
        simple("muted");
    }
    CHECK(!Library::current() && !GetDirectSoundObject());
    MainWindow=nullptr;
    SDL_DestroyWindow(window);
    SDL_Quit();
}
