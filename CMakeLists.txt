cmake_minimum_required(VERSION 3.20)
project(velocity_engine VERSION 0.2.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

include(GNUInstallDirs)
find_package(Threads REQUIRED)

option(VELOCITY_ENABLE_WERROR "Treat warnings as errors" OFF)
option(VELOCITY_ENABLE_SANITIZERS "Enable ASan/UBSan for development builds" OFF)
option(VELOCITY_ENABLE_TSAN "Enable ThreadSanitizer for development builds" OFF)

add_compile_options(-Wall -Wextra -Wpedantic)
if(VELOCITY_ENABLE_WERROR)
  add_compile_options(-Werror)
endif()
if(VELOCITY_ENABLE_SANITIZERS AND VELOCITY_ENABLE_TSAN)
  message(FATAL_ERROR "VELOCITY_ENABLE_SANITIZERS and VELOCITY_ENABLE_TSAN are mutually exclusive")
endif()
if(VELOCITY_ENABLE_SANITIZERS)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()
if(VELOCITY_ENABLE_TSAN)
  add_compile_options(-fsanitize=thread -fno-omit-frame-pointer)
  add_link_options(-fsanitize=thread)
endif()

set(VELOCITY_CORE_SOURCES
  src/core/config.cpp
  src/core/log.cpp
  src/core/platform.cpp
  src/core/cpu.cpp
  src/core/cpu_process.cpp
  src/core/memory.cpp
  src/core/memory_eval.cpp
  src/core/gpu.cpp
  src/core/frame_stats.cpp
  src/core/frame_trace.cpp
  src/core/profiles.cpp
  src/core/json.cpp
  src/core/monitor.cpp
)

add_library(velocity_core STATIC ${VELOCITY_CORE_SOURCES})
target_include_directories(velocity_core PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(velocity_core PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
target_compile_definitions(velocity_core PUBLIC _GNU_SOURCE)

# Runtime shared library (C ABI)
add_library(velocity_runtime SHARED src/runtime/runtime.cpp src/runtime/preload_gl.cpp)
target_include_directories(velocity_runtime PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(velocity_runtime PRIVATE velocity_core)
set_target_properties(velocity_runtime PROPERTIES
  VERSION ${PROJECT_VERSION}
  SOVERSION ${PROJECT_VERSION_MAJOR}
  OUTPUT_NAME velocity
)

add_executable(velocity src/cli/main.cpp src/cli/commands.cpp)
target_link_libraries(velocity PRIVATE velocity_core)
target_compile_definitions(velocity PRIVATE VELOCITY_CLI=1)

add_executable(velocity-monitor src/monitor/main.cpp)
target_link_libraries(velocity-monitor PRIVATE velocity_core)

option(VELOCITY_BUILD_VULKAN_LAYER "Build the Vulkan diagnostics layer" ON)
if(VELOCITY_BUILD_VULKAN_LAYER)
  find_path(VULKAN_INCLUDE_DIR vulkan/vulkan.h)
  if(VULKAN_INCLUDE_DIR)
    add_library(velocity_vk_layer SHARED src/layer/layer.cpp)
    target_include_directories(velocity_vk_layer PRIVATE ${VULKAN_INCLUDE_DIR})
    target_link_libraries(velocity_vk_layer PRIVATE ${CMAKE_DL_LIBS})
    set_target_properties(velocity_vk_layer PROPERTIES
      OUTPUT_NAME VkLayer_velocity
      PREFIX "lib"
      VERSION ${PROJECT_VERSION}
      SOVERSION 1
    )
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/src/layer/VkLayer_velocity.json.in" VELOCITY_LAYER_TEMPLATE)
    string(REPLACE "@VELOCITY_LAYER_LIBRARY_PATH@" "$<TARGET_FILE:velocity_vk_layer>"
      VELOCITY_LAYER_BUILD_CONTENT "${VELOCITY_LAYER_TEMPLATE}")
    file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/layer/VkLayer_velocity.json"
      CONTENT "${VELOCITY_LAYER_BUILD_CONTENT}")
    file(RELATIVE_PATH VELOCITY_LAYER_REL_LIB
      "${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_DATADIR}/vulkan/explicit_layer.d"
      "${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_LIBDIR}")
    set(VELOCITY_LAYER_LIBRARY_PATH "${VELOCITY_LAYER_REL_LIB}/libVkLayer_velocity.so")
    configure_file(src/layer/VkLayer_velocity.json.in
      "${CMAKE_BINARY_DIR}/layer-install/VkLayer_velocity.json" @ONLY)
    install(TARGETS velocity_vk_layer LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR})
    install(FILES "${CMAKE_BINARY_DIR}/layer-install/VkLayer_velocity.json"
      DESTINATION ${CMAKE_INSTALL_DATADIR}/vulkan/explicit_layer.d)
  else()
    message(STATUS "Vulkan headers not found; Vulkan layer disabled")
  endif()
endif()

add_executable(velocity-alloc-bench src/bench/alloc_bench.cpp)
target_compile_definitions(velocity-alloc-bench PRIVATE VELOCITY_ALLOC_BENCH=1)

# Standalone Velocity Memory allocator prototype (C ABI, not interposing).
add_library(velocity_alloc SHARED src/alloc/alloc.c)
target_include_directories(velocity_alloc PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_compile_definitions(velocity_alloc PRIVATE _GNU_SOURCE)
target_link_libraries(velocity_alloc PRIVATE Threads::Threads)
set_target_properties(velocity_alloc PROPERTIES
  VERSION ${PROJECT_VERSION}
  SOVERSION ${PROJECT_VERSION_MAJOR}
  OUTPUT_NAME velocityalloc
)

option(VELOCITY_BUILD_MEMORY_SHIM
  "Build experimental isolated LD_PRELOAD malloc shim target (never installed or auto-loaded)" OFF)
if(VELOCITY_BUILD_MEMORY_SHIM)
  if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "VELOCITY_BUILD_MEMORY_SHIM is only supported on Linux/glibc")
  endif()
  # Experimental opt-in target: separate from all normal libraries/binaries,
  # never installed, never loaded unless a test explicitly sets LD_PRELOAD.
  add_library(velocity_alloc_shim SHARED src/alloc/alloc_shim.c)
  target_link_libraries(velocity_alloc_shim PRIVATE velocity_alloc)
  target_compile_definitions(velocity_alloc_shim PRIVATE _GNU_SOURCE)
  if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(velocity_alloc_shim PRIVATE -ftls-model=initial-exec)
  endif()
  set_target_properties(velocity_alloc_shim PROPERTIES
    OUTPUT_NAME velocityalloc_shim
    VERSION ${PROJECT_VERSION}
    SOVERSION 0
  )
endif()

add_executable(velocity-allocator-bench src/alloc/allocator_bench.c)
target_link_libraries(velocity-allocator-bench PRIVATE velocity_alloc Threads::Threads ${CMAKE_DL_LIBS})
target_compile_definitions(velocity-allocator-bench PRIVATE _GNU_SOURCE)

install(TARGETS velocity velocity-monitor velocity-alloc-bench
  velocity-allocator-bench
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
install(TARGETS velocity_alloc
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
)
install(PROGRAMS scripts/velocity-launch.sh
  DESTINATION ${CMAKE_INSTALL_BINDIR} RENAME velocity-launch
)
install(PROGRAMS scripts/benchmark.py
  DESTINATION ${CMAKE_INSTALL_DATADIR}/velocity-engine
)
install(TARGETS velocity_runtime
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
)
install(DIRECTORY include/velocity
  DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)
install(FILES config/velocity.conf.example
  DESTINATION ${CMAKE_INSTALL_DATADIR}/velocity-engine
)

include(CTest)
if(BUILD_TESTING)
  add_subdirectory(tests)
endif()
