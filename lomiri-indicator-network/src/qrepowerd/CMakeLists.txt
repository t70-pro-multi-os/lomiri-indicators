include_directories("${CMAKE_SOURCE_DIR}/src/")
include_directories("${CMAKE_SOURCE_DIR}/src/qdbus-stubs")
include_directories("${CMAKE_BINARY_DIR}/src/qdbus-stubs")

set(QPOWERD_SOURCES
    qrepowerd.cpp
)

add_library(qrepowerd STATIC ${QPOWERD_SOURCES})

target_link_libraries(
    qrepowerd
    Qt5::Core
    Qt5::DBus
    qdbus-stubs
)
