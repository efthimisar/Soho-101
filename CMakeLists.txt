cmake_minimum_required(VERSION 3.22)
project(Soho101 VERSION 0.1.0)
set(CMAKE_CXX_STANDARD 17)
if(APPLE)
  set(CMAKE_OSX_DEPLOYMENT_TARGET 11.0 CACHE STRING "" FORCE)
endif()
if(DEFINED JUCE_DIR_LOCAL)
  add_subdirectory(${JUCE_DIR_LOCAL} JUCE)
else()
  include(FetchContent)
  FetchContent_Declare(juce GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.4 GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(juce)
endif()

# Η μηχανή ήχου
file(GLOB ENGINE engine/lemus/*.cpp)
add_library(sh101 STATIC ${ENGINE})
target_include_directories(sh101 PUBLIC engine Source)
set_target_properties(sh101 PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_options(sh101 PRIVATE -O3 -fno-math-errno)

juce_add_plugin(Soho101
  PRODUCT_NAME "SOHO-101"
  COMPANY_NAME "Prisma Audio"
  BUNDLE_ID com.prismaaudio.soho101
  PLUGIN_MANUFACTURER_CODE PrsA
  PLUGIN_CODE S101
  FORMATS VST3
  IS_SYNTH TRUE
  NEEDS_MIDI_INPUT TRUE
  VST3_CATEGORIES Instrument Synth
  COPY_PLUGIN_AFTER_BUILD FALSE)
file(GLOB ART CONFIGURE_DEPENDS Art/*.png)
juce_add_binary_data(Soho101Data SOURCES ${ART} Data/presets.json Data/params.json Data/s88.json Data/panel.json)
target_sources(Soho101 PRIVATE Source/Plugin.cpp)
target_compile_definitions(Soho101 PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(Soho101 PRIVATE Soho101Data juce::juce_audio_utils sh101
  PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags)

option(SOHO101_TESTS "Πρόγραμμα δοκιμών" OFF)
if(SOHO101_TESTS)
  juce_add_console_app(soho101_test)
  target_sources(soho101_test PRIVATE tests/host_test.cpp)
  target_compile_definitions(soho101_test PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1)
  target_link_libraries(soho101_test PRIVATE Soho101Data juce::juce_audio_utils sh101 juce::juce_recommended_config_flags)
  if(DEFINED FLOW_DIR)
    juce_add_console_app(soho101_vst3_test)
    target_sources(soho101_vst3_test PRIVATE tests/vst3_test.cpp)
    target_include_directories(soho101_vst3_test PRIVATE ${FLOW_DIR}/Source)
    target_compile_definitions(soho101_vst3_test PRIVATE JUCE_PLUGINHOST_VST3=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1)
    target_link_libraries(soho101_vst3_test PRIVATE juce::juce_audio_utils juce::juce_recommended_config_flags)
  endif()
endif()

# Οι σελίδες του S88 μέσα στο ίδιο το plugin, από όπου τις διαβάζει το Flow
add_custom_target(Soho101_S88 ALL
  COMMAND ${CMAKE_COMMAND} -DBIN=$<TARGET_FILE_DIR:Soho101_VST3> -DSRC=${CMAKE_SOURCE_DIR} -P ${CMAKE_SOURCE_DIR}/tools/pack_s88.cmake)
add_dependencies(Soho101_S88 Soho101_VST3)
