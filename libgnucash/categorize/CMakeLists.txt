# CMakeLists.txt for libgnucash/categorize
# Added 2026-12-24 for gnucash-shunk-ext: suggesting categories for imported transactions.
# Changed 2026-12-25: adding rules to the settings.
# Changed 2026-12-26: Boost's json library can be compiled from its headers; asking an outside program.

add_subdirectory(test)

set(categorize_HEADERS
  gnc-categorize.hpp
  gnc-categorize-ask.hpp
  gnc-categorize-sync.hpp
  gnc-categorize-messages.hpp
  gnc-categorize-rules.hpp
  gnc-categorize-settings.hpp
  gnc-categorize-text.hpp
  gnc-local-categorizer.hpp
)

set(categorize_book_HEADERS gnc-categorize-book.hpp)
set(categorize_book_SOURCES gnc-categorize-book.cpp)

set(categorize_SOURCES
  gnc-categorize-ask.cpp
  gnc-categorize-rules.cpp
  gnc-categorize-settings.cpp
  gnc-categorize-sync.cpp
  gnc-categorize-text.cpp
  gnc-local-categorizer.cpp
)

if (NOT TARGET Boost::json)
  list(APPEND categorize_SOURCES boost-json.cpp)
endif()

add_library(gnc-categorize ${categorize_SOURCES} ${categorize_HEADERS})
# JSON is read with Boost's property_tree, which needs only Boost's headers, and rules are added
# with Boost's json library, which keeps numbers and the order of the settings.
target_link_libraries(gnc-categorize PkgConfig::GLIB2)
if (TARGET Boost::json)
  target_link_libraries(gnc-categorize Boost::json)
endif()
if (LIBINTL_LIBRARY)
  target_link_libraries(gnc-categorize ${LIBINTL_LIBRARY})
endif()
target_compile_definitions(gnc-categorize PRIVATE -DG_LOG_DOMAIN=\"gnc.categorize\")
target_include_directories(gnc-categorize PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
  PRIVATE ${CMAKE_BINARY_DIR}/common ${LIBINTL_INCLUDE_PATH})
set_source_files_properties (${categorize_SOURCES} PROPERTIES OBJECT_DEPENDS ${CONFIG_H})

# Reading past transactions from a book needs the engine, so it is a library of its own.
add_library(gnc-categorize-book ${categorize_book_SOURCES} ${categorize_book_HEADERS})
target_link_libraries(gnc-categorize-book PUBLIC gnc-categorize gnc-engine PRIVATE gnc-core-utils)
target_compile_definitions(gnc-categorize-book PRIVATE -DG_LOG_DOMAIN=\"gnc.categorize\")
target_include_directories(gnc-categorize-book PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
  PRIVATE ${CMAKE_BINARY_DIR}/common ${LIBINTL_INCLUDE_PATH})
set_source_files_properties (${categorize_book_SOURCES} PROPERTIES OBJECT_DEPENDS ${CONFIG_H})

if (APPLE)
  set_target_properties(gnc-categorize gnc-categorize-book PROPERTIES INSTALL_NAME_DIR "${CMAKE_INSTALL_FULL_LIBDIR}")
endif()

if (COVERAGE)
  add_coverage_target(gnc-categorize)
  add_coverage_target(gnc-categorize-book)
endif()

install(TARGETS gnc-categorize gnc-categorize-book
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

set_local_dist(categorize_DIST_local CMakeLists.txt boost-json.cpp ${categorize_SOURCES} ${categorize_HEADERS}
  ${categorize_book_SOURCES} ${categorize_book_HEADERS})
set(categorize_DIST ${categorize_DIST_local} ${test_categorize_DIST} PARENT_SCOPE)
