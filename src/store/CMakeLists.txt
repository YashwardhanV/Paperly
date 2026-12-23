set(archive "${PROJECT_SOURCE_DIR}/deps/sqlite-amalgamation-3530400.zip")
set(unpacked "${CMAKE_CURRENT_BINARY_DIR}/sqlite-amalgamation-3530400")
file(SHA256 "${archive}" actual_hash)
if(NOT actual_hash STREQUAL "1e71ddf93849c6a6ecf58b827c0692073d2dd7ee40196158068f7b29f422e87d")
  message(FATAL_ERROR "The vendored SQLite archive failed verification")
endif()
if(NOT EXISTS "${unpacked}/sqlite3.c")
  file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${CMAKE_CURRENT_BINARY_DIR}")
endif()

add_library(paperly_sqlite STATIC "${unpacked}/sqlite3.c")
target_include_directories(paperly_sqlite PUBLIC "${unpacked}")
target_compile_definitions(paperly_sqlite PRIVATE SQLITE_ENABLE_FTS5 SQLITE_OMIT_LOAD_EXTENSION)

add_library(paperly_store STATIC
    store.cpp note_store.cpp document_store.cpp editor_document.cpp
    history.cpp library.cpp migration.cpp library_file.cpp shortcuts.cpp markdown.cpp schedule.cpp compare.cpp autobackup.cpp)
target_include_directories(paperly_store PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(paperly_store PRIVATE NOMINMAX)
target_link_libraries(paperly_store PUBLIC paperly_sqlite)
paperly_first_party(paperly_store)
