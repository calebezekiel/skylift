cmake_minimum_required(VERSION 3.22)

# Ascend (renamed from Skylift on 2026-12-11; the code and build targets keep the old name).
# Mac: VST3 + AU.  Windows: VST3.
# If your macOS is older than 10.15, change GIT_TAG below to 7.0.12.
project(Skylift VERSION 0.11.0)

if(APPLE)
    set(PLUGIN_FORMATS VST3 AU)
    set(COPY_AFTER TRUE)
else()
    set(PLUGIN_FORMATS VST3)
    set(COPY_AFTER FALSE)
endif()

include(FetchContent)
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.6
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

juce_add_plugin(Skylift
    COMPANY_NAME "Ascend"
    BUNDLE_ID com.ascend.ascend
    PLUGIN_MANUFACTURER_CODE Ascd
    PLUGIN_CODE Asc1
    FORMATS ${PLUGIN_FORMATS}
    PRODUCT_NAME "Ascend"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    COPY_PLUGIN_AFTER_BUILD ${COPY_AFTER}
    VST3_CATEGORIES Fx
    AU_MAIN_TYPE kAudioUnitType_Effect)

# the Ascend skin (Caleb's art, cleaned by tools/skin/*.py)
juce_add_binary_data(SkyliftSkin SOURCES
    Source/skin/skin_full.jpg
    Source/skin/skin_compact.jpg
    Source/skin/knob_cap.png)
set_target_properties(SkyliftSkin PROPERTIES POSITION_INDEPENDENT_CODE TRUE)

target_sources(Skylift PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

target_compile_features(Skylift PRIVATE cxx_std_17)

target_compile_definitions(Skylift PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(Skylift
    PRIVATE
        SkyliftSkin
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# Headless check (presets, timing, previews, screenshot). Only built by the "check" job on GitHub:
#   cmake -B build -DSKYLIFT_CHECK=ON && cmake --build build --target SkyliftCheck
option(SKYLIFT_CHECK "Build the SkyliftCheck test tool" OFF)
if(SKYLIFT_CHECK)
    juce_add_console_app(SkyliftCheck PRODUCT_NAME "SkyliftCheck")
    target_sources(SkyliftCheck PRIVATE
        tests/SkyliftCheck.cpp
        Source/PluginProcessor.cpp
        Source/PluginEditor.cpp)
    target_compile_features(SkyliftCheck PRIVATE cxx_std_17)
    target_compile_definitions(SkyliftCheck PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_MODAL_LOOPS_PERMITTED=1)
    target_link_libraries(SkyliftCheck PRIVATE
        SkyliftSkin
        juce::juce_audio_utils
        juce::juce_dsp
        juce::juce_recommended_config_flags)
endif()
