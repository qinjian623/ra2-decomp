// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine_session.h"
#include "../ai/driver.h"
#include "engine_skirmish.h"
#include "local_audio.h"
#include <cstdlib>
#include "../font/trial_font.h"
#include "bitfont.h"
#include "components.h"
#include "game_directory.h"
#include "mission_test.h"
#include "production_mission_test.h"
#include "base_mission_test.h"
#include "lan_mission_test.h"
#include "lan_rules.h"
#include "lan_names.h"
#include "connection_port.h"
#include <cstdio>
#include <cstring>

int run_record_test(const char *mode);
#ifdef RA2_TEST_AUDIO
int trial_audio_scout();
int trial_audio_factory();
int trial_score_test();
#endif

int main(int argc, char** argv)
{
    auto is = [&](const char* option) { return argc >= 2 && !std::strcmp(argv[1], option); };
#ifdef RA2_TEST_SKIRMISH_FRAME
    if (argc == 2 && is("--test-skirmish-frame")) {
        int test_skirmish_frame();
        ra2::EngineComponents components;
        if (!components || !ra2::platform::set_game_directory(".")) return 1;
        return ra2::game::run_trial_engine(false, {}, [] { return run_base_mission(test_skirmish_frame); });
    }
#endif
#ifdef RA2_TEST_CHAT
    extern int test_lan_names();
    if (is("--test-lan-names")) return test_lan_names();
#endif
    if (is("--check-player-name"))
        return argc == 3 && ra2::game::valid_player_name(argv[2]) ? 0 : 64;
    if (is("--request-rules")) {
        const unsigned port = argc == 3 ? ra2::game::parse_port(argv[2], false) : 0;
        return port ? ra2::game::request_lan_rules(port) : 64;
    }
    if ((argc == 3 || argc == 4) && (is("--inspect-skirmish-map") || is("--inspect-mission-map") || is("--inspect-campaign-map"))) {
        ra2::EngineComponents components;
        if (!components || !ra2::platform::set_game_directory(".")) return 1;
        return inspect_skirmish_map(argv[2], !is("--inspect-skirmish-map"), is("--inspect-campaign-map"),
                                    argc == 4 ? argv[3] : nullptr);
    }
#ifdef RA2_TEST_ENGINE_MENU
    if (argc == 2 && (is("--test-rules-picker") || is("--test-rules-cancel"))) {
        ra2::EngineComponents components;
        if (!components || !ra2::platform::set_game_directory(".")) return 1;
        int test_rules_picker(bool);
        return test_rules_picker(is("--test-rules-cancel"));
    }
    if (argc == 2 && (is("--test-startup-cancel") || is("--test-startup-escape"))) {
        ra2::EngineComponents components;
        if (!components || !ra2::platform::set_game_directory(".")) return 1;
        int test_startup_cancel(bool);
        return test_startup_cancel(is("--test-startup-escape"));
    }
#endif
    const bool trace_lan = is("--lan-host-mission") || is("--lan-guest-mission");
    const bool base_host = is("--test-base-host") || is("--interactive-base-host");
    const bool base_lan = base_host || is("--test-base-join") || is("--interactive-base-join");
    const bool test_lan = is("--test-host") || is("--test-join") || is("--test-base-host") || is("--test-base-join");
    const bool network = trace_lan || test_lan || base_lan || is("--interactive-host") || is("--interactive-join");
    const bool host = is("--lan-host-mission") || is("--test-host") || is("--interactive-host") || base_host;
    const bool skirmish = is("--skirmish-mission") || is("--test-skirmish") || is("--interactive-skirmish");
    const bool factory = is("--production-mission") || is("--test-production") || is("--interactive-production");
    const bool setup = is("--engine-skirmish") || is("--test-engine-skirmish");
    const bool generate = is("--generate-battlefield");
    const bool base = is("--base-mission") || is("--test-base") || is("--interactive-base");
    const bool field = argc > 2 && !std::strcmp(argv[argc-1], "--field");
    if (field) {
        if (trace_lan || (!network && !is("--test-skirmish") && !is("--interactive-skirmish") &&
                         !is("--test-base") && !is("--interactive-base"))) return 64;
        --argc;
    }
    unsigned port = 0;
    const bool pair = is("--bot-pair") || is("--bot-pair-labels");
    if (network) {
        if (argc != 3) return 64;
        port = ra2::game::parse_port(argv[2], !trace_lan);
        if (!port) return 64;
    } else if (pair ? argc != 5 : argc > 2) return 64;
    const bool bot = pair || is("--bot") || is("--bot-labels");
    const bool recording = is("--record-mission") || is("--play-mission") || is("--continuous-mission");
    const bool campaign = is("--interactive-campaign") || is("--test-campaign");
    MissionMode mode = MissionMode::bootstrap;
    if (is("--mission")) mode = MissionMode::compare;
#ifdef RA2_TEST_ENGINE_MENU
    else if (is("--test-engine-menu")) mode = MissionMode::engine_menu;
#endif
#ifdef RA2_TEST_AUDIO
    else if (is("--test-scout-audio") || is("--test-factory-audio")) mode = MissionMode::exercise;
#endif
    else if (is("--reject-mission")) mode = MissionMode::reject;
    else if (is("--resume-mission")) mode = MissionMode::resume;
    else if (is("--resume-menu-save")) mode = MissionMode::menu_save;
    else if (is("--interactive") || is("--interactive-campaign")) mode = MissionMode::play;
    else if (is("--test-controls") || is("--test-campaign")) mode = MissionMode::exercise;
    else if (argc > 1 && !bot && !recording && !network && !skirmish && !factory && !base && !generate && !setup) return 64;
    ra2::EngineComponents components;
    if (!components || !ra2::platform::set_game_directory(".")) return 1;
    if (bot) return ra2::game::run_trial_engine(false, {}, [&] {
        if (pair) return ra2::ai::run_pair(is("--bot-pair-labels"), argv[2], argv[3], argv[4]);
        return ra2::ai::run(is("--bot-labels"));
    });
    const bool audio = setup || mode == MissionMode::compare || mode == MissionMode::engine_menu ||
                      mode == MissionMode::play ||
                      mode == MissionMode::exercise || (network && !trace_lan) ||
                      (skirmish && !is("--skirmish-mission")) ||
                      (factory && !is("--production-mission")) || (base && !is("--base-mission"));
    ra2::trial::LocalAudio local;
    if (audio && !local.load(std::getenv("RA2_TRIAL_MUSIC_DIR"))) return 1;
    return ra2::game::run_trial_engine(audio, local.bind_effects, [&] {
        if (audio && !ra2::trial::install_font(*BitFont::Instance)) {
            std::fputs("ra2: could not prepare the trial font\n", stderr);
            return 1;
        }
#ifdef RA2_TEST_AUDIO
        if (is("--test-scout-audio")) return run_skirmish_mission(trial_audio_scout);
        if (is("--test-factory-audio")) return run_production_mission(trial_audio_factory);
        if (is("--test-production") && std::getenv("RA2_TEST_SCORE")) return run_production_mission(trial_score_test);
#endif
        if (setup) return configure_engine_skirmish(is("--test-engine-skirmish"));
        if (trace_lan) return run_lan_mission(host, port);
        if (network) return play_lan_trial(host, port, test_lan, field, base_lan);
        if (is("--skirmish-mission")) return run_skirmish_mission();
        if (skirmish) return play_skirmish_trial(is("--test-skirmish"), field);
        if (is("--production-mission")) return run_production_mission();
        if (factory) return play_factory_trial(is("--test-production"));
        if (generate) return generate_battlefield();
        if (is("--base-mission")) return run_base_mission();
        if (base) return play_base_battle(is("--test-base"), field);
        if (recording) return run_record_test(argv[1]);
        if (mode != MissionMode::bootstrap) return run_mission_test(mode, campaign);
        std::puts("Bootstrap: MIX archives, game font, interface shapes, palette, VPL, rules, art, AI and campaign OK; secondary archives, game modes, startup screen and bulk data OK");
        return 0;
    });
}
