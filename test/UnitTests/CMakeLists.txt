cmake_minimum_required(VERSION 3.18)
project(LgiUnitTests LANGUAGES C CXX)

# Configure this directory separately, then build the LgiUnitTests target.
# On Windows, put lgi/deps/build-x64/bin on PATH when running the executable.

# The existing date/time test requires a debug build.
if (CMAKE_CONFIGURATION_TYPES)
	set(CMAKE_CONFIGURATION_TYPES Debug CACHE STRING "Supported configurations" FORCE)
elseif (NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
elseif (NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
	message(FATAL_ERROR "The LGI unit tests require a Debug build")
endif()

set(LGI_LIB_ONLY ON)
add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../.." "${CMAKE_CURRENT_BINARY_DIR}/lgi" EXCLUDE_FROM_ALL)
target_compile_definitions(lgi PUBLIC LGI_UNIT_TESTS)

if (WIN32)
	set_target_properties(lgi PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
endif()

add_executable(LgiUnitTests
	src/AutoPtrTest.cpp
	src/BitsTest.cpp
	src/ContainerTests.cpp
	src/CssTest.cpp
	src/JsonTest.cpp
	src/MatrixTest.cpp
	src/NetworkTests.cpp
	src/PathTest.cpp
	src/RangeTest.cpp
	src/StringClassTests.cpp
	src/StringTests.cpp
	src/UnitTests.cpp
	src/VectorTest.cpp
	src/XmlTest.cpp
	${LGI_DIR}/src/common/General/New.cpp
	${LGI_DIR}/src/common/Text/TextConvert.cpp
)

if (WIN32)
	target_sources(LgiUnitTests PRIVATE src/FileLockTest.cpp src/SkinTest.cpp)
elseif (CMAKE_SYSTEM_NAME STREQUAL "Linux")
	target_sources(LgiUnitTests PRIVATE src/LinuxTests.cpp)
endif()

target_link_libraries(LgiUnitTests PRIVATE lgi)
target_compile_features(LgiUnitTests PRIVATE cxx_std_17)
