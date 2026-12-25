cmake_minimum_required(VERSION 3.28)
project(MyWidgets VERSION 0.1.0 LANGUAGES CXX)

if(NOT TARGET Plum::ecs)  # there already when a program that has PLUM adds this library
  find_package(Plum 0.2 REQUIRED)
endif()

add_library(my_widgets STATIC src/rating.cpp)
plum_widget_library(my_widgets  # links PLUM's widgets, passes on include/
  NAME my-widgets               # before the names of assets, templates and behaviors
  ALIAS My::widgets             # what programs link
  PLUM 0.2                      # the version it is written for
  ASSETS assets)                # assets/star.png is "my-widgets/star.png" in every program
plum_add_templates(my_widgets templates INCLUDES include/my_widgets/rating.hpp)

# For whoever works on the library, not for the programs that use it.
if(PROJECT_IS_TOP_LEVEL)
  add_executable(gallery gallery/main.cpp)
  target_link_libraries(gallery PRIVATE My::widgets Plum::plum)
  plum_program(gallery ID my-widgets-gallery)
  plum_add_assets(gallery gallery/assets)  # and the library's

  enable_testing()
  add_executable(rating_test tests/rating_test.cpp)
  target_link_libraries(rating_test PRIVATE My::widgets Plum::testing)
  plum_add_assets(rating_test)  # the library's only
  add_test(NAME rating_test COMMAND rating_test)
endif()
