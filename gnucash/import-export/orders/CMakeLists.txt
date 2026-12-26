# CMakeLists.txt for gnucash/import-export/orders
# Added 2026-12-25 for gnucash-shunk-ext: importing orders, such as Amazon's.

add_subdirectory(test)

# Reading order files and keeping the orders in the book, with no user interface.
set(orders_SOURCES gnc-order-files.cpp gnc-order-book.cpp gnc-order-match.cpp)
set(orders_HEADERS gnc-order-files.hpp gnc-order-book.hpp gnc-order-match.hpp)

add_library(gnc-orders ${orders_SOURCES} ${orders_HEADERS})
target_link_libraries(gnc-orders gnc-engine gnc-categorize-book PkgConfig::GLIB2)
target_include_directories(gnc-orders PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
  PRIVATE ${CMAKE_BINARY_DIR}/common ${CMAKE_SOURCE_DIR}/libgnucash/engine)
target_compile_definitions(gnc-orders PRIVATE -DG_LOG_DOMAIN=\"gnc.import.orders\")

# The Import Orders command.
set(order_import_SOURCES gnc-plugin-order-import.cpp)
set(order_import_HEADERS gnc-plugin-order-import.h)

add_library(gnc-order-import ${order_import_SOURCES} ${order_import_HEADERS})
target_link_libraries(gnc-order-import gnc-orders gnc-generic-import gnc-gnome gnc-gnome-utils gnc-app-utils gnc-engine PkgConfig::GTK3)
target_include_directories(gnc-order-import PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} PRIVATE ${CMAKE_SOURCE_DIR}/gnucash/gnome)
target_compile_definitions(gnc-order-import PRIVATE -DG_LOG_DOMAIN=\"gnc.import.orders\")

if (APPLE)
  set_target_properties (gnc-orders gnc-order-import PROPERTIES INSTALL_NAME_DIR "${CMAKE_INSTALL_FULL_LIBDIR}/gnucash")
endif()

install(TARGETS gnc-orders gnc-order-import
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}/gnucash
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}/gnucash
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

set_local_dist(orders_DIST_local CMakeLists.txt ${orders_SOURCES} ${orders_HEADERS}
  ${order_import_SOURCES} ${order_import_HEADERS})
set(orders_DIST ${orders_DIST_local} ${test_orders_DIST} PARENT_SCOPE)
