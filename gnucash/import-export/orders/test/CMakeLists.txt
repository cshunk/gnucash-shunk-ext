# CMakeLists.txt for gnucash/import-export/orders/test
# Added 2026-12-25 for gnucash-shunk-ext.

set(order_storage_test_INCLUDES ${CMAKE_BINARY_DIR}/common ${CMAKE_SOURCE_DIR}/libgnucash/engine)
set(order_storage_test_LIBS gnc-engine gtest)
gnc_add_test(test-order-storage gtest-order-storage.cpp
  order_storage_test_INCLUDES order_storage_test_LIBS)

set(order_import_test_INCLUDES ${CMAKE_BINARY_DIR}/common ${CMAKE_SOURCE_DIR}/libgnucash/engine
  ${CMAKE_SOURCE_DIR}/gnucash/import-export/orders)
set(order_import_test_LIBS gnc-orders gnc-engine gtest)
gnc_add_test(test-order-import gtest-order-import.cpp
  order_import_test_INCLUDES order_import_test_LIBS)

gnc_add_test(test-order-match gtest-order-match.cpp
  order_import_test_INCLUDES order_import_test_LIBS)

set_dist_list(test_orders_DIST CMakeLists.txt gtest-order-storage.cpp gtest-order-import.cpp
  gtest-order-match.cpp)
