cmake_minimum_required(VERSION 3.10)

# Link the C++ runtime statically on Windows so the DLL needs no VC++ redistributable.
if (WIN32)
	if (POLICY CMP0091)
		cmake_policy(SET CMP0091 NEW)
	endif()
	set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
endif()

project(LgeVhacd LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

if (NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
	set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(BUILD_TESTS "Build and register the ctest executables (tests/*.cpp)" OFF)
option(BUILD_TOOLS "Build the benchmark tool (tools/vhacd_bench.cpp)" OFF)
option(ENABLE_ASAN "Build the library and tests with -fsanitize=address,undefined (Linux, for the tests)" OFF)
set(LGE_VHACD_DEV_INSTALL_DIR "" CACHE STRING "Optional extra install directory (e.g. a Unity project Plugins folder)")

find_package(Threads REQUIRED)

if (WIN32)
	set(PLATFORM_FOLDER windows/x86_64)
else()
	set(PLATFORM_FOLDER linux/x86_64)
endif()

add_library(lge_vhacd SHARED src/lge_vhacd.cpp)
target_include_directories(lge_vhacd PRIVATE include)
# SYSTEM: keep warnings of the vendored header out of the build.
target_include_directories(lge_vhacd SYSTEM PRIVATE third_party/v-hacd)
target_link_libraries(lge_vhacd PRIVATE Threads::Threads)
target_compile_definitions(lge_vhacd PRIVATE LGE_VHACD_BUILD=1)

if (WIN32)
	set_target_properties(lge_vhacd PROPERTIES OUTPUT_NAME lge_vhacd PREFIX "" SUFFIX ".dll")
else()
	set_target_properties(lge_vhacd PROPERTIES OUTPUT_NAME lge_vhacd PREFIX "lib" SUFFIX ".so")
endif()

if (MSVC)
	target_compile_options(lge_vhacd PRIVATE /W3 /O2 /EHsc /utf-8 /permissive-)
	target_compile_definitions(lge_vhacd PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
else()
	target_compile_options(lge_vhacd PRIVATE -Wall -Wextra -fPIC -fvisibility=hidden -fvisibility-inlines-hidden -O3)
	if (ENABLE_ASAN)
		target_compile_options(lge_vhacd PRIVATE -O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined)
		target_link_options(lge_vhacd PRIVATE -fsanitize=address,undefined)
	else()
		# Static libstdc++/libgcc so the library loads in Unity on distros with an older libstdc++.
		target_link_libraries(lge_vhacd PRIVATE -static-libstdc++ -static-libgcc)
	endif()
	# Export only lge_vhacd_* symbols.
	target_link_libraries(lge_vhacd PRIVATE
		-Wl,--exclude-libs,ALL -Wl,-Bsymbolic
		-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/exports.map)
	if (NOT ENABLE_ASAN)
		target_link_libraries(lge_vhacd PRIVATE -Wl,--no-undefined)
	endif()
	set_target_properties(lge_vhacd PROPERTIES LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/exports.map)
endif()

function(lge_vhacd_executable name source)
	add_executable(${name} ${source})
	target_include_directories(${name} PRIVATE include)
	target_link_libraries(${name} PRIVATE lge_vhacd Threads::Threads ${CMAKE_DL_LIBS})
	if (NOT MSVC)
		target_compile_options(${name} PRIVATE -Wall -Wextra)
		if (ENABLE_ASAN)
			target_compile_options(${name} PRIVATE -O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined)
			target_link_options(${name} PRIVATE -fsanitize=address,undefined)
		endif()
	endif()
endfunction()

if (BUILD_TESTS)
	enable_testing()
	lge_vhacd_executable(decompose_test tests/decompose_test.cpp)
	add_test(NAME decompose_test COMMAND decompose_test)
	set_tests_properties(decompose_test PROPERTIES TIMEOUT 600)
endif()

if (BUILD_TOOLS)
	lge_vhacd_executable(vhacd_bench tools/vhacd_bench.cpp)
endif()

# A DLL is a RUNTIME artifact for CMake, a .so is a LIBRARY artifact.
set(LGE_VHACD_DEFAULT_INSTALL_DIR
	${CMAKE_CURRENT_SOURCE_DIR}/../packages/com.lge-ros2.vhacd/Runtime/Plugins/${PLATFORM_FOLDER})
install(TARGETS lge_vhacd LIBRARY DESTINATION ${LGE_VHACD_DEFAULT_INSTALL_DIR} RUNTIME DESTINATION ${LGE_VHACD_DEFAULT_INSTALL_DIR})

if (LGE_VHACD_DEV_INSTALL_DIR)
	install(TARGETS lge_vhacd LIBRARY DESTINATION ${LGE_VHACD_DEV_INSTALL_DIR} RUNTIME DESTINATION ${LGE_VHACD_DEV_INSTALL_DIR})
endif()
