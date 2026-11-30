cmake_minimum_required(VERSION 3.24)
project(fileclipboard_consumers LANGUAGES C CXX)

find_package(fileclipboard CONFIG REQUIRED)
enable_testing()

add_executable(consumer_c99 c99.c)
set_target_properties(consumer_c99 PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
target_link_libraries(consumer_c99 PRIVATE fileclipboard::fileclipboard)
add_test(NAME consumer.c99 COMMAND consumer_c99)

add_executable(consumer_cpp cpp.cpp)
set_target_properties(consumer_cpp PROPERTIES CXX_STANDARD 11 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
target_link_libraries(consumer_cpp PRIVATE fileclipboard::fileclipboard)
add_test(NAME consumer.cpp COMMAND consumer_cpp)
