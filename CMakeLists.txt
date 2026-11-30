cmake_minimum_required(VERSION 3.20)
project(IrisFG CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
add_executable(irisfg main.cpp)
target_compile_definitions(irisfg PRIVATE _SILENCE_EXPERIMENTAL_COROUTINE_DEPRECATION_WARNINGS)
target_link_libraries(irisfg d3d11 dxgi d3dcompiler windowsapp)
add_custom_command(TARGET irisfg POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/frame.hlsl $<TARGET_FILE_DIR:irisfg>)
