if(WIN32)
  enable_language(RC)
  target_sources(bongo_cat_runtime PRIVATE
    src/platform/windows/windows.c
    src/platform/windows/windows_menu.c
    src/platform/windows/windows_directory.c
    src/platform/windows/windows_package.c
    src/platform/windows/windows_startup.c
    src/platform/windows/windows_borderless.c
    src/platform/windows/windows_capture.c
    src/platform/windows/windows_pointer.c
    src/platform/windows/windows_dialog.c
    src/platform/windows/windows_direct_input.c
    src/platform/windows/windows_input.c
    src/platform/windows/windows_popup.c
    src/platform/windows/windows_layered.c
    src/platform/windows/windows_layered_state.c
    src/platform/windows/windows_opacity.c
    src/platform/windows/windows_tray.c
    src/platform/windows/windows_assets.c
    src/platform/windows/windows_diagnostics.c
    src/platform/windows/windows_capture_probe.c)
  target_include_directories(bongo_cat_runtime PRIVATE
    src/platform/windows)
  target_link_libraries(bongo_cat_runtime PRIVATE
    dinput8 dxguid dwmapi ole32 shell32 user32 uuid windowscodecs advapi32
    winhttp)
elseif(APPLE)
  enable_language(OBJC)
  target_sources(bongo_cat_runtime PRIVATE
    src/platform/macos/macos.m
    src/platform/macos/macos_preferences.m
    src/platform/macos/macos_input.m
    src/platform/macos/macos_keys.m
    src/platform/macos/macos_menu.m
    src/platform/macos/macos_tray.m)
  target_link_libraries(bongo_cat_runtime PRIVATE "-framework Cocoa"
    "-framework ApplicationServices")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_package(X11 REQUIRED)
  if(NOT TARGET X11::Xi OR NOT TARGET X11::Xfixes)
    message(FATAL_ERROR
      "Linux native build requires XInput2 and Xfixes development packages")
  endif()
  find_package(Fontconfig REQUIRED)
  find_package(PkgConfig REQUIRED)
  # Variable font instancing needs HarfBuzz 6+; CFF2 downgrade uses 13+ when present.
  pkg_check_modules(HARFBUZZ_SUBSET REQUIRED IMPORTED_TARGET harfbuzz-subset>=6)
  target_link_libraries(bongo_cat_runtime PRIVATE
    Fontconfig::Fontconfig PkgConfig::HARFBUZZ_SUBSET)

  if(BUILD_TESTING)
    add_executable(bongo_cat_font_resolver_tests tests/ui/test_font_resolver.c)
    target_include_directories(bongo_cat_font_resolver_tests PRIVATE
      src/ui/rendering tests/support)
    target_link_libraries(bongo_cat_font_resolver_tests PRIVATE
      bongo_cat_runtime bongo_cat_warnings Fontconfig::Fontconfig)
    add_test(NAME font-resolver COMMAND bongo_cat_font_resolver_tests)
    set_tests_properties(font-resolver PROPERTIES ENVIRONMENT "LC_ALL=C;FC_LANG=en")
  endif()
  target_sources(bongo_cat_runtime PRIVATE
    src/platform/linux/linux.c
    src/platform/linux/linux_menu.c
    src/platform/linux/linux_x11.c)
  target_link_libraries(bongo_cat_runtime PRIVATE
    X11::X11 X11::Xi X11::Xfixes m)
  option(BONGO_CAT_WAYLAND_INPUT "Build opt-in Wayland pet input (KeyboardMonitor and ScreenCast)" OFF)
  if(BONGO_CAT_WAYLAND_INPUT)
    find_package(Threads REQUIRED)
    pkg_check_modules(WAYLAND_PET REQUIRED IMPORTED_TARGET
      libsystemd gio-unix-2.0 libpipewire-0.3)
    target_sources(bongo_cat_runtime PRIVATE
      src/platform/linux/linux_wayland_input.c
      src/platform/linux/linux_wayland_paw.c
      src/platform/linux/linux_wayland_portal.c
      src/platform/linux/linux_wayland_cursor.c)
    target_include_directories(bongo_cat_runtime PRIVATE src/platform/linux)
    target_compile_definitions(bongo_cat_runtime PRIVATE BONGO_CAT_WAYLAND_INPUT)
    target_link_libraries(bongo_cat_runtime PRIVATE PkgConfig::WAYLAND_PET Threads::Threads)
  endif()
  target_link_libraries(bongo_cat_core PRIVATE m)
else()
  message(FATAL_ERROR "No native runtime for ${CMAKE_SYSTEM_NAME}")
endif()
