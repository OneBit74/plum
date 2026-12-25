# SPDX-License-Identifier: MPL-2.0
# plum_collect_notices(<variable> <directory> <output> [PACKAGE] [OPTIONS <option>...])
#
# Sets <variable> to the files a program made with PLUM has to pass on: PLUM's licence, a
# THIRD_PARTY.md with what is inside a program for the system being built for, and the licence
# texts that file names. <directory> has LICENSE and licenses/ (PLUM's source tree or its
# installed share/doc/plum); THIRD_PARTY.md is written to <output>. OPTIONS: accesskit,
# profiling, for a PLUM built with them. PACKAGE: for PLUM's own package, which has more in it
# than programs do. Used for PLUM_NOTICES, which plum_package() installs.
#
# licenses/index.json says what belongs where; tools/notices.sh writes the texts.
function(plum_collect_notices variable directory output)
  cmake_parse_arguments(PARSE_ARGV 3 arg "PACKAGE" "" "OPTIONS")
  if(EMSCRIPTEN)
    set(systems web)
  elseif(WIN32)
    set(systems windows)
  elseif(APPLE)
    set(systems macos)
    if(PLUM_MACOS_SDK)
      list(APPEND systems macos-sdk)
    endif()
  else()
    set(systems linux)
    if(PLUM_LINUX_PORTABLE)
      list(APPEND systems linux-portable)
    endif()
  endif()

  file(READ "${directory}/licenses/index.json" index)
  set(group)
  set(tables)
  set(names)
  string(JSON count LENGTH "${index}" components)
  math(EXPR last "${count} - 1")
  foreach(i RANGE ${last})
    string(JSON component GET "${index}" components ${i})
    string(JSON option ERROR_VARIABLE no_option GET "${component}" option)
    if(NOT no_option AND NOT option IN_LIST arg_OPTIONS)
      continue()
    endif()
    string(JSON package_only ERROR_VARIABLE for_programs GET "${component}" package_only)
    if(NOT for_programs AND NOT arg_PACKAGE)
      continue()
    endif()
    string(JSON platforms ERROR_VARIABLE everywhere GET "${component}" platforms)
    if(NOT everywhere)
      set(wanted OFF)
      foreach(system IN LISTS systems)
        if(platforms MATCHES "\"${system}\"")
          set(wanted ON)
        endif()
      endforeach()
      if(NOT wanted)
        continue()
      endif()
    endif()

    string(JSON new_group GET "${component}" group)
    if(NOT new_group STREQUAL group)
      set(group "${new_group}")
      string(APPEND tables "\n## ${group}\n\n| What | Licence used | Text |\n|---|---|---|\n")
    endif()
    string(JSON name GET "${component}" name)
    string(JSON license GET "${component}" license)
    set(texts)
    string(JSON text_count LENGTH "${component}" texts)
    math(EXPR last_text "${text_count} - 1")
    foreach(j RANGE ${last_text})
      string(JSON text GET "${component}" texts ${j})
      if(NOT EXISTS "${directory}/licenses/${text}")
        message(FATAL_ERROR "PLUM's licence text ${directory}/licenses/${text} (${name}) is missing")
      endif()
      list(APPEND names "${text}")
      list(APPEND texts "`${text}`")
    endforeach()
    list(JOIN texts ", " texts)
    string(APPEND tables "| ${name} | ${license} | ${texts} |\n")
  endforeach()

  set(what "a program made with PLUM contains")
  if(arg_PACKAGE)
    set(what "this package of PLUM and the programs made with it contain")
  endif()
  # The credit FreeType's licence asks for is the only sentence of its own.
  set(text "# Third-party software

What ${what} from others. The licence texts are
in `licenses/`; PLUM's own licence is in `LICENSE`. Fonts and other files of the program have
their licences beside them.

Portions of this software are copyright © 2026 The FreeType Project
(https://freetype.org). All rights reserved.
${tables}")
  file(MAKE_DIRECTORY "${output}")
  file(CONFIGURE OUTPUT "${output}/THIRD_PARTY.md" CONTENT "@text@" @ONLY)

  list(REMOVE_DUPLICATES names)
  list(TRANSFORM names PREPEND "${directory}/licenses/")
  set(${variable} "${directory}/LICENSE" "${output}/THIRD_PARTY.md" ${names} PARENT_SCOPE)
endfunction()

# Installs <files> (such as PLUM_NOTICES; directories too) into <destination>, those out of a
# directory licenses/ into one of that name. More arguments go to install().
function(plum_install_notices files destination)
  foreach(notice IN LISTS files)
    if(IS_DIRECTORY "${notice}")
      install(DIRECTORY "${notice}" DESTINATION "${destination}" ${ARGN})
    elseif(notice MATCHES "/licenses/[^/]+$")
      install(FILES "${notice}" DESTINATION "${destination}/licenses" ${ARGN})
    else()
      install(FILES "${notice}" DESTINATION "${destination}" ${ARGN})
    endif()
  endforeach()
endfunction()
