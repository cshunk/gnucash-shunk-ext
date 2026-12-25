# CMakeLists.txt for libgnucash/categorize/test
# Added 2026-12-24 for gnucash-shunk-ext.

set(categorize_test_INCLUDES ${CMAKE_SOURCE_DIR}/libgnucash/categorize)
set(categorize_test_LIBS gnc-categorize gtest)

gnc_add_test(test-gnc-local-categorizer gtest-gnc-local-categorizer.cpp
  categorize_test_INCLUDES categorize_test_LIBS)

set_dist_list(test_categorize_DIST CMakeLists.txt gtest-gnc-local-categorizer.cpp)
