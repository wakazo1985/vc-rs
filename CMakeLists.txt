cmake_minimum_required(VERSION 3.16)
project(voicebank_stage04 LANGUAGES CXX)
add_executable(stage04_test test_stage04.cpp)
target_compile_features(stage04_test PRIVATE cxx_std_17)
