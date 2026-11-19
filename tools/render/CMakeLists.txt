# Outil hors plugin : compile 509 (moteurs + fenetre) sous Linux, fait passer de la musique de test
# dans la chaine et exporte des captures PNG de l'interface
cmake_minimum_required(VERSION 3.22)
project(NineRender VERSION 1.0.0)
set(CMAKE_CXX_STANDARD 17)
add_subdirectory(${JUCE_DIR} JUCE)
set(W ${CMAKE_CURRENT_SOURCE_DIR}/../..)
file(STRINGS ${W}/CMakeLists.txt N_PRJ REGEX "^project\\(Nine509 VERSION")
string(REGEX MATCH "[0-9]+\\.[0-9]+\\.[0-9]+" N_VER "${N_PRJ}")
juce_add_binary_data(NineAssets SOURCES ${W}/logo/NineHandsLogoWhite.svg
  ${W}/fonts/Inter-Medium.otf ${W}/fonts/Inter-SemiBold.otf ${W}/fonts/Inter-Bold.otf ${W}/fonts/IBMPlexMono-SemiBold.ttf
  ${W}/assets/vu/vu_dark.png ${W}/assets/vu/vu_lit.png ${W}/assets/vu/vu_mech_off.png ${W}/assets/vu/vu_mech_on.png)
juce_add_console_app(NineRender PRODUCT_NAME "NineRender")
target_sources(NineRender PRIVATE main.cpp ${W}/Source/PluginProcessor.cpp ${W}/Source/PluginEditor.cpp ${W}/Source/WindowMinSize.cpp
  ${W}/engines/premix/PluginProcessor.cpp ${W}/engines/compmix/PluginProcessor.cpp ${W}/engines/qmix/PluginProcessor.cpp ${W}/engines/lmix/PluginProcessor.cpp)
target_include_directories(NineRender PRIVATE ${W}/Source)
target_compile_definitions(NineRender PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_ALSA=0 JUCE_JACK=0
  JUCE_USE_XRANDR=0 JUCE_USE_XINERAMA=0 JUCE_USE_XCURSOR=0 JUCE_USE_XSHM=0 JucePlugin_Name="509" JucePlugin_VersionString="${N_VER}"
  JucePlugin_Build_VST3=0 JUCE_STANDALONE_APPLICATION=1 JUCE_MODAL_LOOPS_PERMITTED=1)
target_link_libraries(NineRender PRIVATE NineAssets juce::juce_audio_utils juce::juce_dsp juce::juce_recommended_config_flags)
