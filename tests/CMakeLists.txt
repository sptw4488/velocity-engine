add_executable(test_core test_core.cpp)
target_link_libraries(test_core PRIVATE velocity_core)
target_compile_definitions(test_core PRIVATE VELOCITY_TEST_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
add_test(NAME core_unit COMMAND test_core)

add_executable(test_alloc test_alloc.c)
target_link_libraries(test_alloc PRIVATE velocity_alloc Threads::Threads)
target_compile_definitions(test_alloc PRIVATE _GNU_SOURCE)
add_test(NAME alloc_unit COMMAND test_alloc)
add_test(NAME alloc_bench_smoke
  COMMAND velocity-allocator-bench --allocator velocity --operations 4000 --frag-blocks 256 --json)
add_test(NAME alloc_bench_glibc_smoke
  COMMAND velocity-allocator-bench --allocator glibc --operations 4000 --frag-blocks 256 --json)
add_test(NAME alloc_bench_steady_smoke
  COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test_alloc_steady.sh
    $<TARGET_FILE:velocity-allocator-bench>)

add_test(NAME cli_config_validate
  COMMAND velocity config validate --config ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/valid.conf)
add_test(NAME cli_config_invalid
  COMMAND velocity config validate --config ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/invalid.conf)
set_tests_properties(cli_config_invalid PROPERTIES WILL_FAIL TRUE)
add_test(NAME cli_profile_list COMMAND velocity profile list)
add_test(NAME cli_doctor_json COMMAND velocity --json doctor)
add_test(NAME cli_report_json COMMAND velocity --json report)
add_test(NAME cli_monitor_smoke COMMAND velocity monitor --count 2 --interval 20)
add_test(NAME cli_benchmark_smoke COMMAND velocity --json benchmark --iterations 5)
add_test(NAME cli_cpu_smoke COMMAND velocity --json cpu --interval 20 --count 1)
add_test(NAME cli_cpu_thread_perf_smoke COMMAND velocity --json cpu --perf-threads --interval 20 --count 1)
add_test(NAME cli_memory_smoke COMMAND velocity --json memory)
add_test(NAME cli_gpu_smoke COMMAND velocity --json gpu)
add_test(NAME cli_frames_smoke COMMAND velocity --json frames ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/frames.csv)
add_test(NAME cli_opt_bench_smoke COMMAND velocity --json benchmark --compare-optimizations --iterations 20)
add_test(NAME cli_modes_bench_smoke COMMAND velocity --json benchmark --modes --iterations 20)
add_test(NAME cli_alloc_bench_smoke COMMAND velocity --json benchmark --allocators --iterations 2000)

add_executable(test_memory_eval test_memory_eval.cpp)
target_link_libraries(test_memory_eval PRIVATE velocity_core ${CMAKE_DL_LIBS})
target_compile_definitions(test_memory_eval PRIVATE
  VELOCITY_TEST_ALLOCATOR_BENCH="$<TARGET_FILE:velocity-allocator-bench>")
add_test(NAME memory_eval_unit COMMAND test_memory_eval)
add_test(NAME cli_memory_eval_status
  COMMAND velocity --json memory-eval status)
add_test(NAME cli_memory_eval_run_smoke
  COMMAND velocity --json memory-eval run --eval-allocators glibc
    --operations 2000 --frag-blocks 128 --runs 1 --threads 1 --timeout 60)
add_test(NAME cli_memory_eval_velocity_disabled
  COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test_memory_eval.sh
    $<TARGET_FILE:velocity> ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/memory_eval.conf)

if(TARGET velocity_alloc_shim)
  add_executable(shim_selftest shim_selftest.c)
  target_link_libraries(shim_selftest PRIVATE velocity_alloc Threads::Threads)
  target_compile_options(shim_selftest PRIVATE -fno-builtin)
  add_test(NAME shim_semantics
    COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test_shim.sh
      $<TARGET_FILE:velocity_alloc_shim> $<TARGET_FILE:shim_selftest>)
  set_tests_properties(shim_semantics PROPERTIES LABELS "unit;allocator;shim")
endif()

add_library(fake_gl SHARED fake_gl.c)
set_target_properties(fake_gl PROPERTIES OUTPUT_NAME fakegl)

add_executable(preload_helper preload_helper.c)
target_link_libraries(preload_helper PRIVATE fake_gl)
set_target_properties(preload_helper PROPERTIES BUILD_RPATH "${CMAKE_CURRENT_BINARY_DIR}")
set_target_properties(preload_helper PROPERTIES ENABLE_EXPORTS ON)
add_executable(preload_threads preload_threads.c)
target_link_libraries(preload_threads PRIVATE fake_gl Threads::Threads)
set_target_properties(preload_threads PROPERTIES BUILD_RPATH "${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME preload_gl_safety
  COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test_preload.sh
    $<TARGET_FILE:velocity_runtime> $<TARGET_FILE:preload_helper> $<TARGET_FILE:preload_threads>)

add_test(NAME real_gl_preload_env_isolation
  COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test_real_gl_env.sh
    ${CMAKE_CURRENT_SOURCE_DIR}/test_real_gl.sh)

add_test(NAME runtime_abi
  COMMAND ${CMAKE_COMMAND} -E env
    VELOCITY_TEST_LIB=$<TARGET_FILE:velocity_runtime>
    ${CMAKE_CURRENT_SOURCE_DIR}/test_runtime.sh)

add_test(NAME install_uninstall
  COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test_install.sh ${CMAKE_BINARY_DIR})

if(TARGET velocity_vk_layer)
  find_library(VULKAN_LOADER_LIBRARY NAMES vulkan)
  if(VULKAN_LOADER_LIBRARY)
  add_executable(vk_smoke vk_smoke.cpp)
  target_include_directories(vk_smoke PRIVATE ${VULKAN_INCLUDE_DIR})
  target_link_libraries(vk_smoke PRIVATE ${VULKAN_LOADER_LIBRARY} ${CMAKE_DL_LIBS})
  add_test(NAME vulkan_layer_smoke
    COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test_vulkan_layer.sh
      ${CMAKE_BINARY_DIR}/layer $<TARGET_FILE:vk_smoke>)
  set_tests_properties(vulkan_layer_smoke PROPERTIES SKIP_RETURN_CODE 77 LABELS "real;graphics;vulkan")
  add_executable(vk_swapchain_smoke vk_swapchain_smoke.cpp)
  target_include_directories(vk_swapchain_smoke PRIVATE ${VULKAN_INCLUDE_DIR})
  target_link_libraries(vk_swapchain_smoke PRIVATE ${VULKAN_LOADER_LIBRARY} ${CMAKE_DL_LIBS})
  add_test(NAME vulkan_swapchain_smoke
    COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test_vulkan_swapchain.sh
      ${CMAKE_BINARY_DIR}/layer $<TARGET_FILE:vk_swapchain_smoke>)
  set_tests_properties(vulkan_swapchain_smoke PROPERTIES SKIP_RETURN_CODE 77 LABELS "real;graphics;vulkan")
  endif()
endif()

add_test(NAME launch_wrapper
  COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test_launch.sh
    ${CMAKE_SOURCE_DIR}/scripts/velocity-launch.sh ${CMAKE_BINARY_DIR})

add_test(NAME cli_monitor_json
  COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test_monitor.sh $<TARGET_FILE:velocity>)
add_test(NAME benchmark_harness
  COMMAND python3 ${CMAKE_SOURCE_DIR}/scripts/benchmark.py
    --velocity $<TARGET_FILE:velocity> --repeats 1 --iterations 10 --modes --output ${CMAKE_CURRENT_BINARY_DIR}/bench.md)

find_package(X11 QUIET)
find_library(GL_LIBRARY NAMES GL)
find_library(EGL_LIBRARY NAMES EGL)
if(X11_FOUND AND GL_LIBRARY)
  add_executable(glx_smoke glx_smoke.c)
  target_include_directories(glx_smoke PRIVATE ${X11_INCLUDE_DIR})
  target_link_libraries(glx_smoke PRIVATE ${X11_LIBRARIES} ${GL_LIBRARY})
  set(GLX_SMOKE_TARGET glx_smoke)
endif()
if(EGL_LIBRARY)
  add_executable(egl_smoke egl_smoke.c)
  target_link_libraries(egl_smoke PRIVATE ${EGL_LIBRARY})
  set(EGL_SMOKE_TARGET egl_smoke)
endif()
if(GLX_SMOKE_TARGET AND EGL_SMOKE_TARGET)
  add_test(NAME real_gl_preload
    COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test_real_gl.sh
      $<TARGET_FILE:velocity_runtime> $<TARGET_FILE:glx_smoke> $<TARGET_FILE:egl_smoke>)
  set_tests_properties(real_gl_preload PROPERTIES SKIP_RETURN_CODE 77 LABELS "real;graphics")
endif()

if(TARGET velocity_vk_layer)
  if(TARGET vk_smoke)
    add_test(NAME proton_env_preservation
      COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test_proton_env.sh
        ${CMAKE_SOURCE_DIR}/scripts/velocity-launch.sh
        $<TARGET_FILE:vk_smoke> ${CMAKE_BINARY_DIR}/layer ${CMAKE_BINARY_DIR})
    set_tests_properties(proton_env_preservation PROPERTIES SKIP_RETURN_CODE 77 LABELS "real;compat")
  endif()
endif()

# Label all tests by evidence category (see docs/TESTING.md).
set_tests_properties(core_unit PROPERTIES LABELS "unit;fixture")
set_tests_properties(alloc_unit PROPERTIES LABELS "unit;allocator")
set_tests_properties(alloc_bench_smoke alloc_bench_glibc_smoke alloc_bench_steady_smoke PROPERTIES LABELS "perf;allocator")
foreach(t cli_config_validate cli_config_invalid cli_profile_list cli_doctor_json cli_report_json
    cli_monitor_smoke cli_benchmark_smoke cli_cpu_smoke cli_cpu_thread_perf_smoke cli_memory_smoke
    cli_gpu_smoke cli_frames_smoke cli_opt_bench_smoke cli_modes_bench_smoke cli_alloc_bench_smoke cli_monitor_json
    cli_memory_eval_status cli_memory_eval_run_smoke cli_memory_eval_velocity_disabled)
  set_tests_properties(${t} PROPERTIES LABELS "cli;integration")
endforeach()
set_tests_properties(memory_eval_unit PROPERTIES LABELS "unit;allocator")
set_tests_properties(preload_gl_safety PROPERTIES LABELS "mock;preload")
set_tests_properties(real_gl_preload_env_isolation PROPERTIES LABELS "mock;script;preload")
set_tests_properties(runtime_abi PROPERTIES LABELS "compile;abi")
set_tests_properties(install_uninstall PROPERTIES LABELS "integration;packaging" RESOURCE_LOCK install_manifest)
set_tests_properties(launch_wrapper PROPERTIES LABELS "unit;script")
set_tests_properties(benchmark_harness PROPERTIES LABELS "perf;integration")
add_test(NAME install_lifecycle
  COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test_install_lifecycle.sh ${CMAKE_BINARY_DIR})
set_tests_properties(install_lifecycle PROPERTIES LABELS "integration;packaging" RESOURCE_LOCK install_manifest)

add_test(NAME long_run_stability
  COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test_stability.sh $<TARGET_FILE:velocity>)
set_tests_properties(long_run_stability PROPERTIES LABELS "perf;stability")
