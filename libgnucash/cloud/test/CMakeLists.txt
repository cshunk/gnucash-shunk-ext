# CMakeLists.txt for libgnucash/cloud/test
# Added 2026-12-19 for gnucash-shunk-ext.

set(cloud_test_INCLUDES ${CMAKE_SOURCE_DIR}/libgnucash/cloud)
set(cloud_test_LIBS gnc-cloud gtest)

gnc_add_test(test-gnc-cloud-sync gtest-gnc-cloud-sync.cpp
  cloud_test_INCLUDES cloud_test_LIBS)

set(cloud_s3_test_INCLUDES ${cloud_test_INCLUDES} ${GIO_INCLUDE_DIRS})
set(cloud_s3_test_LIBS gnc-cloud ${GIO_LDFLAGS} gtest)
gnc_add_test(test-gnc-cloud-s3-store gtest-gnc-cloud-s3-store.cpp
  cloud_s3_test_INCLUDES cloud_s3_test_LIBS)

gnc_add_test(test-gnc-cloud-google gtest-gnc-cloud-google.cpp
  cloud_s3_test_INCLUDES cloud_s3_test_LIBS)

gnc_add_test(test-gnc-cloud-secrets gtest-gnc-cloud-secrets.cpp
  cloud_test_INCLUDES cloud_test_LIBS)

set_dist_list(test_cloud_DIST CMakeLists.txt gtest-gnc-cloud-google.cpp gtest-gnc-cloud-s3-store.cpp gtest-gnc-cloud-secrets.cpp gtest-gnc-cloud-sync.cpp
  fake-s3-server.hpp fake-store.hpp)
