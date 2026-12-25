# SPDX-License-Identifier: MPL-2.0
# A widget library as somebody else would write one: a trial of what PLUM offers for that
# (docs/ROADMAP.md, "Widgets of other people"). It uses PLUM's public headers and CMake
# functions only. Programs take it as source: add_subdirectory() or FetchContent, then
#   target_link_libraries(my_app PRIVATE Acme::rating)
cmake_minimum_required(VERSION 3.28)
project(AcmeRating VERSION 0.1.0 LANGUAGES CXX)

if(NOT TARGET Plum::ecs)  # there already when the program found PLUM, or builds it too
  find_package(Plum 0.2 REQUIRED)
endif()

add_library(acme_rating STATIC src/rating.cpp)
add_library(Acme::rating ALIAS acme_rating)
target_include_directories(acme_rating PUBLIC include)
target_link_libraries(acme_rating PUBLIC Plum::ecs)
plum_add_templates(acme_rating templates INCLUDES include/acme/rating/rating.hpp)
# plum_add_assets() is for programs: a library's files do not get into the program's. So the
# default is this directory, which only programs that stay on this machine can read; others
# copy star.png and star@2x.png into their own assets and name the place in Config::assets.
target_compile_definitions(acme_rating PRIVATE ACME_RATING_ASSETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets")
