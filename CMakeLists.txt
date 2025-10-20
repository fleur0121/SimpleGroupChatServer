cmake_minimum_required(VERSION 3.14)

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include_directories(include)

find_package(Threads REQUIRED)

add_executable(server src/server.c)
target_link_libraries(server PRIVATE Threads::Threads)

add_executable(client src/client.c)
target_link_libraries(client PRIVATE Threads::Threads)
