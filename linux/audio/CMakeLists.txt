add_library(ra2_audio STATIC dsound.cpp)
target_link_libraries(ra2_audio PRIVATE ra2_platform_flags SDL3::SDL3)
if(BUILD_TESTING)
    target_compile_definitions(ra2_audio PRIVATE RA2_TEST_AUDIO)
    add_executable(dsound_test dsound_test.cpp)
    target_link_libraries(dsound_test PRIVATE ra2_audio ra2_platform_flags SDL3::SDL3)
    add_test(NAME native_dsound COMMAND dsound_test)
    set_tests_properties(native_dsound PROPERTIES ENVIRONMENT "SDL_AUDIO_DRIVER=dummy;SDL_AUDIODRIVER=dummy" TIMEOUT 20)
    add_test(NAME native_dsound_no_device COMMAND dsound_test --missing)
    set_tests_properties(native_dsound_no_device PROPERTIES ENVIRONMENT "SDL_AUDIO_DRIVER=missing-driver;SDL_AUDIODRIVER=missing-driver" TIMEOUT 10)
endif()

if(BUILD_TESTING AND TARGET ra2_engine AND TARGET ra2_sync AND TARGET ra2_asm)
    # Using the entire engine archive here would pull in global constructors
    # for the game, including its main window and asset-dependent systems.
    get_target_property(driver_sources ra2_engine SOURCES)
    list(FILTER driver_sources INCLUDE REGEX
        "/src/(fastmath|wpaudio/(audio|audattr|audchanl|auddev|audlevel|audlists|audsrc|audtimer|drv_dsnd))\\.cpp$")
    add_executable(audio_driver_test driver_test.cpp ${driver_sources})
    if(APPLE)
        # Exercise the ARM64 event/cache pools with in-memory samples.
        get_target_property(event_sources ra2_engine SOURCES)
        list(FILTER event_sources INCLUDE REGEX "/src/(random|wpaudio/(audevent|audcache|audmpool))\\.cpp$")
        target_sources(audio_driver_test PRIVATE ${event_sources})
        target_compile_definitions(audio_driver_test PRIVATE RA2_TEST_AUDIO_EVENTS)
    endif()
    # ASan exports symbols by default. Hide test symbols so --gc-sections
    # can discard unrelated game startup functions even in an -O0 build.
    set_target_properties(audio_driver_test PROPERTIES CXX_VISIBILITY_PRESET hidden)
    target_link_libraries(audio_driver_test PRIVATE ra2_legacy_flags ra2_audio ra2_asm
        ra2_sync ra2_system ra2_wide SDL3::SDL3)
    add_test(NAME game_audio_driver COMMAND audio_driver_test)
    set_tests_properties(game_audio_driver PROPERTIES
        ENVIRONMENT "SDL_AUDIO_DRIVER=dummy;SDL_AUDIODRIVER=dummy;SDL_VIDEO_DRIVER=dummy;SDL_VIDEODRIVER=dummy" TIMEOUT 20)
endif()
