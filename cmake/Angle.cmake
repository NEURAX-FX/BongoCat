# OpenGL ES 3.0 backend resolution:
# - Linux: links system libGLESv2 directly.
# - Windows / macOS: resolves ANGLE headers, link libraries, and runtime
#   libEGL / libGLESv2 binaries from BONGO_CAT_ANGLE_DIR or CMAKE_PREFIX_PATH.

set(BONGO_CAT_ANGLE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/vendor/angle"
  CACHE PATH "Path to ANGLE SDK root (containing include/, lib/, bin/)")

function(bongo_cat_resolve_gles_backend)
  add_library(bongo_cat_gles INTERFACE)

  if(UNIX AND NOT APPLE)
    find_library(BONGO_CAT_GLES_LIBRARY NAMES GLESv2 libGLESv2 REQUIRED)
    target_link_libraries(bongo_cat_gles INTERFACE "${BONGO_CAT_GLES_LIBRARY}")
    set(BONGO_CAT_GL_TARGET bongo_cat_gles PARENT_SCOPE)
    set(BONGO_CAT_ANGLE_ACTIVE OFF PARENT_SCOPE)
    return()
  endif()

  set(_hints
    "${BONGO_CAT_ANGLE_DIR}"
    "${BONGO_CAT_ANGLE_DIR}/out/Release"
    "${BONGO_CAT_ANGLE_DIR}/Release")

  find_path(BONGO_CAT_ANGLE_INCLUDE_DIR
    NAMES GLES3/gl3.h
    HINTS ${_hints}
    PATH_SUFFIXES include)

  if(WIN32)
    find_library(BONGO_CAT_GLES_LIBRARY
      NAMES libGLESv2.dll.lib libGLESv2 GLESv2
      HINTS ${_hints}
      PATH_SUFFIXES lib lib/x64 lib/arm64 bin)
    find_library(BONGO_CAT_EGL_LIBRARY
      NAMES libEGL.dll.lib libEGL EGL
      HINTS ${_hints}
      PATH_SUFFIXES lib lib/x64 lib/arm64 bin)
    find_file(BONGO_CAT_ANGLE_EGL_RUNTIME
      NAMES libEGL.dll
      HINTS ${_hints}
      PATH_SUFFIXES bin lib bin/x64 bin/arm64)
    find_file(BONGO_CAT_ANGLE_GLES_RUNTIME
      NAMES libGLESv2.dll
      HINTS ${_hints}
      PATH_SUFFIXES bin lib bin/x64 bin/arm64)
  elseif(APPLE)
    find_library(BONGO_CAT_GLES_LIBRARY
      NAMES GLESv2 libGLESv2
      HINTS ${_hints}
      PATH_SUFFIXES lib)
    find_library(BONGO_CAT_EGL_LIBRARY
      NAMES EGL libEGL
      HINTS ${_hints}
      PATH_SUFFIXES lib)
    find_file(BONGO_CAT_ANGLE_EGL_RUNTIME
      NAMES libEGL.dylib
      HINTS ${_hints}
      PATH_SUFFIXES lib)
    find_file(BONGO_CAT_ANGLE_GLES_RUNTIME
      NAMES libGLESv2.dylib
      HINTS ${_hints}
      PATH_SUFFIXES lib)
  endif()

  if(NOT BONGO_CAT_ANGLE_INCLUDE_DIR OR NOT BONGO_CAT_GLES_LIBRARY)
    message(FATAL_ERROR
      "BONGO_CAT_USE_GLES=ON on ${CMAKE_SYSTEM_NAME} requires ANGLE "
      "(GLES3/gl3.h and libGLESv2). Set -DBONGO_CAT_ANGLE_DIR=<path> or "
      "place ANGLE under vendor/angle.")
  endif()

  target_include_directories(bongo_cat_gles SYSTEM INTERFACE
    "${BONGO_CAT_ANGLE_INCLUDE_DIR}")
  target_link_libraries(bongo_cat_gles INTERFACE "${BONGO_CAT_GLES_LIBRARY}")
  if(BONGO_CAT_EGL_LIBRARY)
    target_link_libraries(bongo_cat_gles INTERFACE "${BONGO_CAT_EGL_LIBRARY}")
  endif()
  target_compile_definitions(bongo_cat_gles INTERFACE BONGO_CAT_USE_ANGLE=1)

  set(_runtime_files "")
  if(BONGO_CAT_ANGLE_EGL_RUNTIME)
    list(APPEND _runtime_files "${BONGO_CAT_ANGLE_EGL_RUNTIME}")
  endif()
  if(BONGO_CAT_ANGLE_GLES_RUNTIME)
    list(APPEND _runtime_files "${BONGO_CAT_ANGLE_GLES_RUNTIME}")
  endif()
  if(WIN32)
    foreach(_optional d3dcompiler_47.dll vk_swiftshader.dll vulkan-1.dll)
      find_file(_optional_path
        NAMES "${_optional}"
        HINTS ${_hints}
        PATH_SUFFIXES bin lib bin/x64 bin/arm64)
      if(_optional_path)
        list(APPEND _runtime_files "${_optional_path}")
      endif()
      unset(_optional_path CACHE)
    endforeach()
  endif()

  set(BONGO_CAT_ANGLE_RUNTIME_FILES "${_runtime_files}" CACHE INTERNAL
    "ANGLE shared libraries staged alongside BongoCat")
  set(BONGO_CAT_GL_TARGET bongo_cat_gles PARENT_SCOPE)
  set(BONGO_CAT_ANGLE_ACTIVE ON PARENT_SCOPE)
  message(STATUS "ANGLE GLES 3.0 backend enabled: include=${BONGO_CAT_ANGLE_INCLUDE_DIR} gles=${BONGO_CAT_GLES_LIBRARY}")
endfunction()

function(bongo_cat_stage_angle_runtime target)
  if(NOT BONGO_CAT_ANGLE_ACTIVE OR NOT BONGO_CAT_ANGLE_RUNTIME_FILES)
    return()
  endif()

  if(APPLE)
    set_property(TARGET ${target} APPEND PROPERTY BUILD_RPATH
      "@executable_path/../Frameworks" "@executable_path")
    set_property(TARGET ${target} APPEND PROPERTY INSTALL_RPATH
      "@executable_path/../Frameworks" "@executable_path")
    get_target_property(_is_bundle ${target} MACOSX_BUNDLE)
    if(_is_bundle)
      set(_dest "$<TARGET_BUNDLE_CONTENT_DIR:${target}>/Frameworks")
    else()
      set(_dest "$<TARGET_FILE_DIR:${target}>")
    endif()
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E make_directory "${_dest}"
      VERBATIM)
    foreach(_lib IN LISTS BONGO_CAT_ANGLE_RUNTIME_FILES)
      add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_lib}" "${_dest}"
        VERBATIM)
    endforeach()
  elseif(WIN32)
    foreach(_lib IN LISTS BONGO_CAT_ANGLE_RUNTIME_FILES)
      add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
          "${_lib}" "$<TARGET_FILE_DIR:${target}>"
        VERBATIM)
    endforeach()
    install(FILES ${BONGO_CAT_ANGLE_RUNTIME_FILES}
      DESTINATION . COMPONENT Runtime)
  endif()
endfunction()
