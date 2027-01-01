# The card reader's program, for ESP-IDF v5.5
cmake_minimum_required(VERSION 3.16)

# What `hello` says to the game: how much of the link this program knows.
set(PROJECT_VER "10")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(ez2port_reader)
