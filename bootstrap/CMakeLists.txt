add_library(haste_bootstrap SHARED bootstrap.cpp)
set_target_properties(haste_bootstrap PROPERTIES PREFIX "" OUTPUT_NAME "Haste.Bootstrap")
target_link_libraries(haste_bootstrap PRIVATE haste_warnings)
