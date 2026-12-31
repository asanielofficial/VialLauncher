cmake_minimum_required(VERSION 3.22)
project(VialLauncher VERSION 1.7 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>") # no VC++ redistributable needed

# JUCE 7 (GPLv3). Use -DJUCE_DIR=<checkout> to build from a local copy.
set(JUCE_DIR "" CACHE PATH "Local JUCE checkout")
if(JUCE_DIR)
  add_subdirectory(${JUCE_DIR} juce)
else()
  include(FetchContent)
  FetchContent_Declare(juce GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 7.0.12 GIT_SHALLOW ON)
  FetchContent_MakeAvailable(juce)
endif()

# Themes shared with Samplite Explorer.
add_subdirectory(classic-look/juce)

function(vial_common target)
  juce_generate_juce_header(${target})
  target_compile_definitions(${target} PRIVATE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=1
    JUCE_APPLICATION_NAME_STRING="VialLauncher"
    JUCE_APPLICATION_VERSION_STRING="${PROJECT_VERSION}")
  target_link_libraries(${target} PRIVATE
    juce::juce_gui_basics juce::juce_cryptography
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
endfunction()

juce_add_gui_app(VialLauncher PRODUCT_NAME "VialLauncher" NEEDS_CURL TRUE)
target_sources(VialLauncher PRIVATE src/Core.cpp src/Library.cpp src/Main.cpp src/Elevate.cpp)
vial_common(VialLauncher)
target_link_libraries(VialLauncher PRIVATE classic::classic_look)

juce_add_console_app(core_test PRODUCT_NAME "core_test" NEEDS_CURL TRUE)
target_sources(core_test PRIVATE src/Core.cpp src/Library.cpp tests/CoreTest.cpp)
vial_common(core_test)

enable_testing()
add_test(NAME core COMMAND core_test)
