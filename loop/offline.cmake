# Gives CMakeLists.txt the sources it would download from sources/ beside this file, where loop/fetch-sources.sh put them,
# so that it configures with no network. The image names this file in CMAKE_TOOLCHAIN_FILE, which every configure reads; it
# sets nothing else. A source whose version is no longer the one CMakeLists.txt names is left for CMake to download.
get_property(in_try_compile GLOBAL PROPERTY IN_TRY_COMPILE)
if(in_try_compile OR NOT EXISTS "${CMAKE_SOURCE_DIR}/CMakeLists.txt")
  return()
endif()

block()
  file(READ "${CMAKE_SOURCE_DIR}/CMakeLists.txt" lists)
  file(GLOB versions "${CMAKE_CURRENT_LIST_DIR}/sources/*.version")
  foreach(version_file IN LISTS versions)
    cmake_path(GET version_file STEM name)
    string(FIND "${lists}" "FetchContent_Declare(${name}" declared)
    if(declared EQUAL -1)
      continue()
    endif()
    # The declaration alone, up to its closing bracket.
    string(SUBSTRING "${lists}" ${declared} -1 declaration)
    string(FIND "${declaration}" ")" end)
    string(SUBSTRING "${declaration}" 0 ${end} declaration)
    file(STRINGS "${version_file}" version)
    string(FIND "${declaration}" "${version}" same)

    string(TOUPPER "FETCHCONTENT_SOURCE_DIR_${name}" variable)
    set(source "${CMAKE_CURRENT_LIST_DIR}/sources/${name}")
    if(NOT same EQUAL -1)
      set(${variable} "${source}" CACHE PATH "The image's ${name}")
    else()
      message(WARNING "CMakeLists.txt no longer names the ${name} this image holds (${version}), so CMake downloads it. "
        "Put the new version in loop/fetch-sources.sh too.")
      if("$CACHE{${variable}}" STREQUAL source)
        unset(${variable} CACHE)
      endif()
    endif()
  endforeach()
endblock()
