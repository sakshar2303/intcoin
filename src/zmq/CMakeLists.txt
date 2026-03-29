# INTcoin ZMQ Notifications
#
# ZMQ support is optional. When ZeroMQ is found, USE_ZMQ is defined
# and the notification interface is compiled. Otherwise, this library
# is an empty stub.

set(ZMQ_HEADERS
    zmqconfig.h
    zmqnotificationinterface.h
)

set(ZMQ_SOURCES
    zmqnotificationinterface.cpp
)

add_library(intcoin_zmq STATIC ${ZMQ_SOURCES} ${ZMQ_HEADERS})

target_include_directories(intcoin_zmq
    PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(intcoin_zmq
    PUBLIC
        intcoin_primitives
        intcoin_util
)

# Link ZeroMQ if available
if(ZeroMQ_FOUND)
    target_link_libraries(intcoin_zmq PUBLIC ${ZeroMQ_LIBRARIES})
    target_include_directories(intcoin_zmq PUBLIC ${ZeroMQ_INCLUDE_DIRS})
    target_compile_definitions(intcoin_zmq PUBLIC USE_ZMQ)
    message(STATUS "ZMQ notifications enabled")
endif()
