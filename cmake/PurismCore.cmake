# PurismCore (MIT) Live2D MOC3 runtime backend.

set(BONGO_CAT_PURISM_CORE_DIR "" CACHE PATH
  "Optional local path to PurismCore source tree")

set(PURISM_CORE_ABI "v6" CACHE STRING "" FORCE)
set(PURISM_CORE_BUILD_SAMPLES OFF CACHE BOOL "" FORCE)
set(PURISM_CORE_BUILD_VIEWER OFF CACHE BOOL "" FORCE)
set(PURISM_CORE_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(PURISM_CORE_VERSION_RC OFF CACHE BOOL "" FORCE)

if(BONGO_CAT_PURISM_CORE_DIR AND EXISTS "${BONGO_CAT_PURISM_CORE_DIR}/CMakeLists.txt")
  add_subdirectory("${BONGO_CAT_PURISM_CORE_DIR}" "${CMAKE_BINARY_DIR}/purism-core"
    EXCLUDE_FROM_ALL)
elseif(BONGO_CAT_FETCH_DEPS)
  set(PURISM_CORE_GIT_HASH "v1.1.0" CACHE STRING "" FORCE)
  FetchContent_Declare(PurismCore
    URL https://github.com/SakuraMotion/PurismCore/archive/refs/tags/v1.1.0.tar.gz
    URL_HASH SHA256=ce98d71aa07c832948f34ad4bc1bae59fa8694cd9c58caaad4a0a7e01157f7a8)
  FetchContent_MakeAvailable(PurismCore)
else()
  find_package(PurismCore REQUIRED)
endif()

message(STATUS "Live2D Core backend: PurismCore (MIT, v6 ABI)")
