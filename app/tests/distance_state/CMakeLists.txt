cmake_minimum_required(VERSION 3.20.5)
find_package(Zephyr REQUIRED)
project(distance_state)

get_filename_component(root ../.. ABSOLUTE BASE_DIR ${CMAKE_CURRENT_SOURCE_DIR})
list(APPEND CMAKE_MODULE_PATH ${ZEPHYR_BASE}/modules/nanopb)
include(nanopb)
set(NANOPB_GENERATE_CPP_STANDALONE OFF)
nanopb_generate_cpp(sources headers RELPATH ${root} ${root}/protos/state_control_msg.proto)
target_include_directories(app PRIVATE ${CMAKE_CURRENT_BINARY_DIR} ${root}/include ${root}/src/zbus/state)
target_sources(app PRIVATE main.c ${sources} ${headers}
    ${root}/src/zbus/channels/state_channel.c
    ${root}/src/zbus/state/state_aggregator.c)