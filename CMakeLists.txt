cmake_minimum_required(VERSION 3.20)
project(FH2_AutovistaLayer LANGUAGES CXX RC)

find_path(FH2_MOD_PLATFORM_INCLUDE_DIR fh2mod.h REQUIRED)
add_library(FH2_AutovistaLayer SHARED AutovistaLayer.cpp AutoshowPreview.cpp Version.rc)
target_compile_features(FH2_AutovistaLayer PRIVATE cxx_std_17)
target_compile_definitions(FH2_AutovistaLayer PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_include_directories(FH2_AutovistaLayer PRIVATE "${FH2_MOD_PLATFORM_INCLUDE_DIR}")
