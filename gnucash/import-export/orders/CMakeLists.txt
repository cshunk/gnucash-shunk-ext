# CMakeLists.txt for gnucash/import-export/orders
# Added 2026-12-25 for gnucash-shunk-ext: importing orders, such as Amazon's.

add_subdirectory(test)

set_local_dist(orders_DIST_local CMakeLists.txt)
set(orders_DIST ${orders_DIST_local} ${test_orders_DIST} PARENT_SCOPE)
