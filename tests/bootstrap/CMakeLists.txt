# Runs the real bootstrap DLL against a fake mscoree.dll, which fails on any call to the wrong vtable slot.
add_library(fake_mscoree SHARED fake_mscoree.cpp)
set_target_properties(fake_mscoree PROPERTIES PREFIX "" OUTPUT_NAME mscoree)
target_link_libraries(fake_mscoree PRIVATE haste_warnings)

add_executable(bootstrap_test bootstrap_test.cpp)
target_link_options(bootstrap_test PRIVATE -municode)
target_link_libraries(bootstrap_test PRIVATE haste_warnings)
add_dependencies(bootstrap_test fake_mscoree haste_bootstrap)
