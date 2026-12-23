add_executable(Paperly WIN32 main.cpp canvas.cpp commands.cpp export.cpp motion.cpp panels.cpp surface.cpp
  activation.cpp text.cpp theme.cpp uia.cpp worker.cpp ui.cpp reader.cpp palette.cpp findbar.cpp toast.cpp banner.cpp empty_state.cpp welcome.cpp keyboard_sheet.cpp
  library_view.cpp toolstrip.cpp formatbar.cpp bubble.cpp slash.cpp sheet.cpp popovers.cpp export_sheet.cpp preferences.cpp settings_view.cpp study_view.cpp slips.cpp review_view.cpp sort_view.cpp versions_view.cpp backup_runner.cpp links_view.cpp Paperly.rc)
target_compile_definitions(Paperly PRIVATE UNICODE _UNICODE WINVER=0x0A00 _WIN32_WINNT=0x0A00 NOMINMAX)
target_link_libraries(Paperly PRIVATE paperly_export paperly_store advapi32 comctl32 comdlg32 dwmapi ole32 oleacc uuid shell32 shlwapi user32 gdi32 imm32 uxtheme version)
if(MSVC)
  target_link_options(Paperly PRIVATE /MANIFEST:NO $<$<CONFIG:Release>:/DEBUG:FULL>)
else()
  target_link_options(Paperly PRIVATE -municode)
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    # Some WinLibs releases append a CRT manifest even when the app embeds its own.
    execute_process(COMMAND "${CMAKE_CXX_COMPILER}" -dumpspecs OUTPUT_VARIABLE gcc_specs)
    string(REGEX MATCH "\\*endfile:[^\n]*\n[^\n]*" endfile "${gcc_specs}")
    string(REPLACE "%{!shared:%:if-exists(default-manifest.o%s)}" "" no_default_manifest "${endfile}")
    if(NOT no_default_manifest STREQUAL endfile)
      file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/app-manifest.specs" CONTENT "${no_default_manifest}\n\n")
      target_link_options(Paperly PRIVATE "-specs=${CMAKE_CURRENT_BINARY_DIR}/app-manifest.specs")
    endif()
  endif()
endif()
paperly_first_party(Paperly)
add_dependencies(Paperly txt pdf epub)

install(TARGETS Paperly RUNTIME DESTINATION .)
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" "${PROJECT_SOURCE_DIR}/packaging/Install-Paperly.ps1"
  "${PROJECT_SOURCE_DIR}/packaging/RELEASE-NOTES.md"
  "${PROJECT_SOURCE_DIR}/packaging/README.md" DESTINATION .)
install(FILES "${PROJECT_SOURCE_DIR}/deps/README.md" DESTINATION . RENAME DEPENDENCIES.md)
