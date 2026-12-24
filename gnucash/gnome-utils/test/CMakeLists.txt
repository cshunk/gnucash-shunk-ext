# Modified 2026-12-21 for gnucash-shunk-ext: added the cloud saving test.

set(GNOME_UTILS_GUI_TEST_INCLUDE_DIRS
  ${CMAKE_BINARY_DIR}/common
  ${CMAKE_SOURCE_DIR}/gnucash/gnome-utils
  ${CMAKE_SOURCE_DIR}/libgnucash/engine
  ${GUILE_INCLUDE_DIRS}
)
set(GNOME_UTILS_GUI_TEST_LIBS
  test-core
  gnc-gnome-utils
)

set(GUILE_DEPENDS
  scm-gnome-utils
  test-core
  gnc-test-engine
  gnc-app-utils
  gnc-core-utils
  gnc-engine
)

gnc_add_scheme_test_targets(scm-test-load-gnome-utils-module
    SOURCES "test-load-gnome-utils-module.scm"
    OUTPUT_DIR "tests"
    DEPENDS "${GUILE_DEPENDS}")

gnc_add_scheme_tests(test-load-gnome-utils-module.scm)

set(file_cloud_test_INCLUDES
  ${CMAKE_BINARY_DIR}/common
  ${CMAKE_SOURCE_DIR}/gnucash/gnome-utils
  ${CMAKE_SOURCE_DIR}/libgnucash/cloud/test
  ${GIO_INCLUDE_DIRS}
)
set(file_cloud_test_LIBS gnc-gnome-utils gnc-cloud ${GIO_LDFLAGS} gtest)
gnc_add_test_with_guile(test-gnc-file-cloud gtest-gnc-file-cloud.cpp
  file_cloud_test_INCLUDES file_cloud_test_LIBS "GSETTINGS_SCHEMA_DIR=${SCHEMADIR_BUILD}")
if (COMPILE_GSCHEMAS)
  add_dependencies(test-gnc-file-cloud compiled-schemas)
endif()

set_dist_list(test_gnome_utils_DIST CMakeLists.txt test-load-gnome-utils-module.scm
  gtest-gnc-file-cloud.cpp)
