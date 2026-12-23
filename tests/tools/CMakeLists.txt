add_executable(kwinshot kwinshot.cpp)
target_link_libraries(kwinshot PRIVATE Qt6::Gui Qt6::DBus)
