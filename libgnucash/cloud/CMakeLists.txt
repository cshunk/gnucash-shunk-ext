# CMakeLists.txt for libgnucash/cloud
# Added 2026-12-19 for gnucash-shunk-ext.

add_subdirectory(test)

set(cloud_HEADERS
  gnc-cloud-files.hpp
  gnc-cloud-folder-store.hpp
  gnc-cloud-google.hpp
  gnc-cloud-google-auth.hpp
  gnc-cloud-http.hpp
  gnc-cloud-s3-store.hpp
  gnc-cloud-secrets.hpp
  gnc-cloud-store.hpp
  gnc-cloud-sync.hpp
  gnc-cloud-uploader.hpp
)

set(cloud_SOURCES
  gnc-cloud-files.cpp
  gnc-cloud-folder-store.cpp
  gnc-cloud-google.cpp
  gnc-cloud-google-auth.cpp
  gnc-cloud-http.cpp
  gnc-cloud-s3-store.cpp
  gnc-cloud-secrets.cpp
  gnc-cloud-sync.cpp
  gnc-cloud-uploader.cpp
)

add_library(gnc-cloud ${cloud_SOURCES} ${cloud_HEADERS})
find_package(Threads REQUIRED)
# For CURLOPT_PROTOCOLS_STR. Signing for S3 needs 7.75.
find_package(CURL 7.85 REQUIRED)
# GIO waits for the browser to come back from a sign-in.
target_link_libraries(gnc-cloud PkgConfig::GLIB2 ${GIO_LDFLAGS} Threads::Threads CURL::libcurl)
target_compile_definitions(gnc-cloud PRIVATE -DG_LOG_DOMAIN=\"gnc.cloud\")
target_include_directories(gnc-cloud PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
  PRIVATE ${CMAKE_BINARY_DIR}/common ${GIO_INCLUDE_DIRS})
set_source_files_properties (${cloud_SOURCES} PROPERTIES OBJECT_DEPENDS ${CONFIG_H})
# The system's credential storage, and on Windows its random numbers.
if (WIN32)
  target_link_libraries(gnc-cloud advapi32 bcrypt)
elseif (APPLE)
  target_link_libraries(gnc-cloud "-framework Security" "-framework CoreFoundation")
elseif (LIBSECRET_FOUND)
  target_include_directories(gnc-cloud PRIVATE ${LIBSECRET_INCLUDE_DIRS})
  target_link_libraries(gnc-cloud ${LIBSECRET_LDFLAGS})
endif()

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
