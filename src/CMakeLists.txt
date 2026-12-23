cmake_minimum_required(VERSION 4.5)

add_library(sw greet.cxx)

target_include_directories(
  sw
  PUBLIC
    "${PROJECT_SOURCE_DIR}/include"
  PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
target_compile_features(sw INTERFACE cxx_std_20)
