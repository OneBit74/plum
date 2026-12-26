cmake_minimum_required(VERSION 3.28)
project(my_app VERSION 0.1.0 LANGUAGES CXX)

find_package(Plum 0.2 REQUIRED)  # and with it everything PLUM needs

add_executable(my_app main.cpp)
target_link_libraries(my_app PRIVATE Plum::plum)
plum_program(my_app ICON icon)        # icon/*.png and .svg; no console window on Windows
plum_add_templates(my_app templates)  # templates/*.plum, compiled in
plum_add_assets(my_app assets)        # fonts and images, found on every platform
plum_package(my_app                   # cmake --install, and cpack for a .deb, .tar.gz, .zip or .dmg
  TITLE "My app"
  DESCRIPTION "My PLUM application"
  MAINTAINER "Your Name <you@example.com>")
