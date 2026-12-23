add_executable(paperly_store_test store_test.cpp)
target_link_libraries(paperly_store_test PRIVATE paperly_store)
paperly_first_party(paperly_store_test)
add_test(NAME store_capture COMMAND paperly_store_test)

add_executable(paperly_migration_test migration_test.cpp)
target_compile_definitions(paperly_migration_test PRIVATE NOMINMAX)
target_link_libraries(paperly_migration_test PRIVATE paperly_store)
paperly_first_party(paperly_migration_test)
add_test(NAME phase_one_migration
         COMMAND paperly_migration_test "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/phase_one.sql")

add_executable(paperly_surface_test surface_test.cpp ../src/win/surface.cpp ../src/win/text.cpp
  ../src/win/theme.cpp ../src/win/uia.cpp)
target_include_directories(paperly_surface_test PRIVATE ../src/win)
target_compile_definitions(paperly_surface_test PRIVATE UNICODE _UNICODE WINVER=0x0A00 _WIN32_WINNT=0x0A00 NOMINMAX)
target_link_libraries(paperly_surface_test PRIVATE paperly_store comdlg32 ole32 oleacc oleaut32 gdiplus uuid shell32 user32 gdi32)
paperly_first_party(paperly_surface_test)
add_test(NAME writing_surface COMMAND paperly_surface_test)

add_executable(paperly_library_test library_test.cpp)
target_link_libraries(paperly_library_test PRIVATE paperly_store)
paperly_first_party(paperly_library_test)
add_test(NAME phase_four_library COMMAND paperly_library_test)

add_executable(paperly_motion_test motion_test.cpp)
target_include_directories(paperly_motion_test PRIVATE ../src/win)
target_compile_definitions(paperly_motion_test PRIVATE UNICODE _UNICODE NOMINMAX)
target_link_libraries(paperly_motion_test PRIVATE paperly_store)
paperly_first_party(paperly_motion_test)
add_test(NAME phase_five_motion COMMAND paperly_motion_test)

add_executable(paperly_export_test export_test.cpp ../src/win/text.cpp)
target_include_directories(paperly_export_test PRIVATE ../src/win)
target_compile_definitions(paperly_export_test PRIVATE UNICODE _UNICODE NOMINMAX)
target_link_libraries(paperly_export_test PRIVATE paperly_export comdlg32 ole32 uuid shell32 user32)
paperly_first_party(paperly_export_test)
add_test(NAME phase_six_export COMMAND paperly_export_test)

# U0 foundations: theme tokens, the command table, the chrome canvas and accessibility.
set(PAPERLY_UI_DEFINITIONS UNICODE _UNICODE WINVER=0x0A00 _WIN32_WINNT=0x0A00 NOMINMAX)

add_executable(paperly_theme_test theme_test.cpp ../src/win/theme.cpp)
target_include_directories(paperly_theme_test PRIVATE ../src/win)
target_compile_definitions(paperly_theme_test PRIVATE ${PAPERLY_UI_DEFINITIONS})
target_link_libraries(paperly_theme_test PRIVATE advapi32 user32)
paperly_first_party(paperly_theme_test)
add_test(NAME ui_theme COMMAND paperly_theme_test)

add_executable(paperly_commands_test commands_test.cpp ../src/win/commands.cpp)
target_include_directories(paperly_commands_test PRIVATE ../src/win ../src/store)
target_compile_definitions(paperly_commands_test PRIVATE ${PAPERLY_UI_DEFINITIONS})
target_link_libraries(paperly_commands_test PRIVATE user32)
paperly_first_party(paperly_commands_test)
add_test(NAME ui_commands COMMAND paperly_commands_test)

add_executable(paperly_canvas_test canvas_test.cpp ../src/win/canvas.cpp)
target_include_directories(paperly_canvas_test PRIVATE ../src/win)
target_compile_definitions(paperly_canvas_test PRIVATE ${PAPERLY_UI_DEFINITIONS})
target_link_libraries(paperly_canvas_test PRIVATE comctl32 gdi32 user32)
paperly_first_party(paperly_canvas_test)
add_test(NAME ui_canvas COMMAND paperly_canvas_test)

add_executable(paperly_uia_test uia_test.cpp ../src/win/uia.cpp)
target_include_directories(paperly_uia_test PRIVATE ../src/win)
target_compile_definitions(paperly_uia_test PRIVATE ${PAPERLY_UI_DEFINITIONS})
target_link_libraries(paperly_uia_test PRIVATE ole32 oleacc oleaut32 uuid user32)
paperly_first_party(paperly_uia_test)
add_test(NAME ui_accessibility COMMAND paperly_uia_test)

# U3: typed shortcuts, one-step undo, history limits and Copy as Markdown.
add_executable(paperly_shortcuts_test shortcuts_test.cpp)
target_compile_definitions(paperly_shortcuts_test PRIVATE NOMINMAX)
target_link_libraries(paperly_shortcuts_test PRIVATE paperly_store)
paperly_first_party(paperly_shortcuts_test)
add_test(NAME ui_shortcuts COMMAND paperly_shortcuts_test)

# U6: smart paste, and the round trip with Copy as Markdown.
add_executable(paperly_markdown_test markdown_test.cpp)
target_compile_definitions(paperly_markdown_test PRIVATE NOMINMAX)
target_link_libraries(paperly_markdown_test PRIVATE paperly_store)
paperly_first_party(paperly_markdown_test)
add_test(NAME ui_markdown COMMAND paperly_markdown_test)

# U4: writing.ini through Preferences, shared by the window and the Settings page.
add_executable(paperly_preferences_test preferences_test.cpp ../src/win/preferences.cpp)
target_include_directories(paperly_preferences_test PRIVATE ../src/win)
target_compile_definitions(paperly_preferences_test PRIVATE ${PAPERLY_UI_DEFINITIONS})
target_link_libraries(paperly_preferences_test PRIVATE kernel32)
paperly_first_party(paperly_preferences_test)
add_test(NAME ui_preferences COMMAND paperly_preferences_test)

# U5: spaced review intervals, the due list and answers.
add_executable(paperly_schedule_test schedule_test.cpp)
target_compile_definitions(paperly_schedule_test PRIVATE NOMINMAX)
target_link_libraries(paperly_schedule_test PRIVATE paperly_store)
paperly_first_party(paperly_schedule_test)
add_test(NAME ui_schedule COMMAND paperly_schedule_test)

# U6: an earlier version read against the note as it is now.
add_executable(paperly_compare_test compare_test.cpp)
target_compile_definitions(paperly_compare_test PRIVATE NOMINMAX)
target_link_libraries(paperly_compare_test PRIVATE paperly_store)
paperly_first_party(paperly_compare_test)
add_test(NAME ui_compare COMMAND paperly_compare_test)

# U6: the daily backup, which copies to keep, and how it gives way.
add_executable(paperly_autobackup_test autobackup_test.cpp)
target_compile_definitions(paperly_autobackup_test PRIVATE NOMINMAX)
target_link_libraries(paperly_autobackup_test PRIVATE paperly_store)
if(MINGW)
  target_link_options(paperly_autobackup_test PRIVATE -municode)
endif()
paperly_first_party(paperly_autobackup_test)
add_test(NAME ui_autobackup COMMAND paperly_autobackup_test)
