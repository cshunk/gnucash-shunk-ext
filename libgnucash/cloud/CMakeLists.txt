# CMakeLists.txt for libgnucash/cloud
# Added 2026-12-19 for gnucash-shunk-ext.

add_subdirectory(test)

set(cloud_HEADERS
  gnc-cloud-files.hpp
  gnc-cloud-store.hpp
  gnc-cloud-sync.hpp
)

set(cloud_SOURCES
  gnc-cloud-files.cpp
  gnc-cloud-sync.cpp
)

add_library(gnc-cloud ${cloud_SOURCES} ${cloud_HEADERS})
target_link_libraries(gnc-cloud PkgConfig::GLIB2)
target_compile_definitions(gnc-cloud PRIVATE -DG_LOG_DOMAIN=\"gnc.cloud\")
target_include_directories(gnc-cloud PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

if (APPLE)
  set_target_properties(gnc-cloud PROPERTIES INSTALL_NAME_DIR "${CMAKE_INSTALL_FULL_LIBDIR}")
endif()

if (COVERAGE)
  add_coverage_target(gnc-cloud)
endif()

install(TARGETS gnc-cloud
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

set_local_dist(cloud_DIST_local CMakeLists.txt ${cloud_SOURCES} ${cloud_HEADERS})
set(cloud_DIST ${cloud_DIST_local} ${test_cloud_DIST} PARENT_SCOPE)
