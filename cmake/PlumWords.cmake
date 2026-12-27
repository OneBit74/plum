# SPDX-License-Identifier: MPL-2.0
# Word lists for languages written without spaces between words, as targets a program links:
#
#   target_link_libraries(my_app PRIVATE Plum::words_thai)   # also words_lao, words_khmer, words_burmese
#   fonts->loadWords("words-thai/thai.words");               // plum/assets/font_cache.hpp
#
# There is nothing to link in them. Like a widget library with assets (PlumLibrary.cmake) they give
# the list and its licence to programs that call plum_add_assets, below assets/words-<language>/ on
# every platform and in their packages. Programs without them stay as small as they are.

# <directory>: plum/text/words of the source tree or share/plum/words of the package.
function(plum_add_word_lists directory)
  foreach(language thai lao khmer burmese)
    set(target Plum::words_${language})
    if(NOT TARGET ${target})
      add_library(${target} INTERFACE IMPORTED GLOBAL)
      set_target_properties(${target} PROPERTIES PLUM_LIBRARY "words-${language}"
        PLUM_LIBRARY_ASSETS "${directory}/${language}" PLUM_LIBRARY_NOTICES "")
    endif()
  endforeach()
endfunction()
