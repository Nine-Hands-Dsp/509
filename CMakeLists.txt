cmake_minimum_required(VERSION 3.22)

# macOS : binaire universel (Apple Silicon + Intel), macOS 10.13 minimum (avant project())
if(APPLE)
  set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "" FORCE)
  set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "" FORCE)
endif()

project(Nine509 VERSION 1.2.5)

include(FetchContent)
FetchContent_Declare(JUCE
  GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
  GIT_TAG 8.0.15
  GIT_SHALLOW ON)
FetchContent_MakeAvailable(JUCE)

juce_add_binary_data(NineAssets SOURCES
  logo/NineHandsLogoWhite.svg
  fonts/Inter-Medium.otf fonts/Inter-SemiBold.otf fonts/Inter-Bold.otf fonts/IBMPlexMono-SemiBold.ttf
  assets/vu/vu_dark.png assets/vu/vu_lit.png assets/vu/vu_mech_off.png assets/vu/vu_mech_on.png)

juce_add_plugin(Nine509
  COMPANY_NAME "NINE HANDS | DSP"
  PLUGIN_MANUFACTURER_CODE Wiga
  PLUGIN_CODE Wg59
  FORMATS VST3
  VST3_CATEGORIES Fx Dynamics EQ
  IS_SYNTH FALSE
  NEEDS_MIDI_INPUT TRUE
  NEEDS_MIDI_OUTPUT FALSE
  PRODUCT_NAME "509"
  BUNDLE_ID "com.ninehandsdsp.509"
  COPY_PLUGIN_AFTER_BUILD FALSE)

# 509 + les quatre moteurs d'origine (PreMix, CompMix, QMix, LMix), sans leurs fenêtres
target_sources(Nine509 PRIVATE
  Source/PluginProcessor.cpp Source/PluginEditor.cpp
  engines/premix/PluginProcessor.cpp engines/compmix/PluginProcessor.cpp
  engines/qmix/PluginProcessor.cpp engines/lmix/PluginProcessor.cpp)

# verrou de taille de la fenetre du DAW (jamais sous 60 %)
if(APPLE)
  target_sources(Nine509 PRIVATE Source/WindowMinSize.mm)
  target_link_libraries(Nine509 PRIVATE "-framework Cocoa")
else()
  target_sources(Nine509 PRIVATE Source/WindowMinSize.cpp)
endif()
if(WIN32)
  target_link_libraries(Nine509 PRIVATE comctl32 user32)
endif()

target_compile_definitions(Nine509 PUBLIC
  JUCE_WEB_BROWSER=0
  JUCE_USE_CURL=0
  JUCE_VST3_CAN_REPLACE_VST2=0
  JUCE_DISPLAY_SPLASH_SCREEN=0)

if(MSVC)
  target_compile_options(Nine509 PRIVATE /bigobj)
endif()

target_link_libraries(Nine509
  PRIVATE
    NineAssets
    juce::juce_audio_utils
    juce::juce_dsp
  PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)
