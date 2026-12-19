# CMakeLists.txt for libgnucash/cloud/test
# Added 2026-12-19 for gnucash-shunk-ext.

set(cloud_test_INCLUDES ${CMAKE_SOURCE_DIR}/libgnucash/cloud)
set(cloud_test_LIBS gnc-cloud gtest)

gnc_add_test(test-gnc-cloud-sync "gtest-gnc-cloud-sync.cpp;folder-store.cpp"
  cloud_test_INCLUDES cloud_test_LIBS)

set_dist_list(test_cloud_DIST CMakeLists.txt gtest-gnc-cloud-sync.cpp folder-store.cpp
  folder-store.hpp)
