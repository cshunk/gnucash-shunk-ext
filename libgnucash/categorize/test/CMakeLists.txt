# CMakeLists.txt for libgnucash/categorize/test
# Added 2026-12-24 for gnucash-shunk-ext.

set(categorize_test_INCLUDES ${CMAKE_SOURCE_DIR}/libgnucash/categorize)
set(categorize_test_LIBS gnc-categorize gtest)

gnc_add_test(test-gnc-local-categorizer gtest-gnc-local-categorizer.cpp
  categorize_test_INCLUDES categorize_test_LIBS)

set(categorize_book_test_INCLUDES ${categorize_test_INCLUDES} ${CMAKE_SOURCE_DIR}/libgnucash/engine
  ${CMAKE_BINARY_DIR}/common)
set(categorize_book_test_LIBS gnc-categorize-book gnc-engine gtest)
gnc_add_test(test-gnc-categorize-book gtest-gnc-categorize-book.cpp
  categorize_book_test_INCLUDES categorize_book_test_LIBS)

set_dist_list(test_categorize_DIST CMakeLists.txt gtest-gnc-local-categorizer.cpp
  gtest-gnc-categorize-book.cpp)
