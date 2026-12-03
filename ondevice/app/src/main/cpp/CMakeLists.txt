# libspawn.so: runs the tools as child processes and hands back their exit status and peak memory (wait4's rusage),
# which java's ProcessBuilder can't
cmake_minimum_required(VERSION 3.22)
project(spawn CXX)
add_library(spawn SHARED spawn.cpp)
target_link_libraries(spawn PRIVATE log)
target_link_options(spawn PRIVATE -Wl,-z,max-page-size=16384)
