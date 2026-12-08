cmake_minimum_required(VERSION 3.20)

project(shadow_sculpture
    VERSION 0.1.0
    DESCRIPTION "光影雕塑：从二维图像逆向求解三维形体"
    LANGUAGES CXX)

# ---------------------------------------------------------------- 基本设置
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "构建类型" FORCE)
endif()

if(MSVC)
    add_compile_options(/W3)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

# 版本号在编译期注入，避免 CMakeLists 与 C++ 源码两处维护
add_compile_definitions(SHADOW_VERSION="${PROJECT_VERSION}")

# ---------------------------------------------------------------- 第三方
# 只提供头文件路径：stb 是 header-only 的，具体实现由使用它的 .cpp 定义。
add_library(stb INTERFACE)
target_include_directories(stb INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/third_party)

# ---------------------------------------------------------------- 核心库
# 求解器、渲染器、两个前端共用的代码。不依赖 OpenGL，
# 这样命令行工具可以在纯终端环境（无 GPU / 无显示）下运行与做实验。
add_library(shadow_core STATIC
    src/core/version.cpp
    src/core/voxel.cpp
    src/core/image.cpp
    src/core/io.cpp
    src/core/png.cpp
    src/core/target_gen.cpp
    src/solver/projector.cpp
    src/solver/solver.cpp
    src/solver/optimizer.cpp
    src/solver/multires.cpp
    src/solver/trace.cpp
    src/solver/conflict.cpp
    src/solver/components.cpp
)
target_include_directories(shadow_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(shadow_core PUBLIC stb)

# ---------------------------------------------------------------- 测试
enable_testing()

add_executable(test_io tests/test_io.cpp)
target_link_libraries(test_io PRIVATE shadow_core)
add_test(NAME io COMMAND test_io)

add_executable(test_target_gen tests/test_target_gen.cpp)
target_link_libraries(test_target_gen PRIVATE shadow_core)
add_test(NAME target_gen COMMAND test_target_gen)

add_executable(test_projector tests/test_projector.cpp)
target_link_libraries(test_projector PRIVATE shadow_core)
add_test(NAME projector COMMAND test_projector)

add_executable(test_solver tests/test_solver.cpp)
target_link_libraries(test_solver PRIVATE shadow_core)
add_test(NAME solver COMMAND test_solver)

add_executable(test_optimizer tests/test_optimizer.cpp)
target_link_libraries(test_optimizer PRIVATE shadow_core)
add_test(NAME optimizer COMMAND test_optimizer)

add_executable(test_multires tests/test_multires.cpp)
target_link_libraries(test_multires PRIVATE shadow_core)
add_test(NAME multires COMMAND test_multires)

add_executable(test_regularization tests/test_regularization.cpp)
target_link_libraries(test_regularization PRIVATE shadow_core)
add_test(NAME regularization COMMAND test_regularization)

# ---------------------------------------------------------------- 命令行求解器
add_executable(shadow_solver src/cli/main_cli.cpp)
target_link_libraries(shadow_solver PRIVATE shadow_core)

# ---------------------------------------------------------------- Dear ImGui
# 只编译 core 与 glfw/opengl3 两个 backend（不需要 demo 与 examples）。
# opengl3 backend 默认自带一个 GL 加载器，会和 GLEW 冲突；
# 这里用 IMGUI_IMPL_OPENGL_LOADER_CUSTOM 让它改用已包含的 GLEW。
add_library(imgui STATIC
    third_party/imgui/imgui.cpp
    third_party/imgui/imgui_draw.cpp
    third_party/imgui/imgui_tables.cpp
    third_party/imgui/imgui_widgets.cpp
    third_party/imgui/backends/imgui_impl_glfw.cpp
    third_party/imgui/backends/imgui_impl_opengl3.cpp)
target_include_directories(imgui PUBLIC third_party/imgui third_party/imgui/backends)
target_compile_definitions(imgui PUBLIC IMGUI_IMPL_OPENGL_LOADER_CUSTOM)
# 让 opengl3 backend 这个编译单元在包含 ImGui 头之前先拿到 GLEW
set_source_files_properties(third_party/imgui/backends/imgui_impl_opengl3.cpp
    PROPERTIES COMPILE_FLAGS "-include GL/glew.h")

# ---------------------------------------------------------------- 图形界面
# GL 相关代码只出现在这个目标里：shadow_core 保持不依赖 OpenGL，
# 这样命令行工具（求解器、测试）在无 GPU / 无显示的机器上照样能跑。
add_executable(shadow_studio
    src/app/main_gui.cpp
    src/app/ui_panel.cpp
    src/render/gl_app.cpp
    src/render/voxel_renderer.cpp
    src/render/dda_reference.cpp
    src/render/post_process.cpp
    src/render/pip.cpp
    src/render/accumulate.cpp)
target_link_libraries(shadow_studio PRIVATE shadow_core)

# ---------------------------------------------------------------- OpenGL 依赖
# S0.3 只打通构建链路；真正使用在 S2.1。
# 用 pkg-config 而不是 find_package(glfw3)：后者依赖发行版是否提供 cmake 配置，
# pkg-config 在 Ubuntu 上更稳定。
find_package(PkgConfig REQUIRED)
pkg_check_modules(GLFW3 REQUIRED IMPORTED_TARGET glfw3)
pkg_check_modules(GLEW  REQUIRED IMPORTED_TARGET glew)
find_package(OpenGL REQUIRED)

target_link_libraries(shadow_studio PRIVATE
    imgui
    PkgConfig::GLFW3
    PkgConfig::GLEW
    OpenGL::GL)

# ---------------------------------------------------------------- 构建摘要
# 新版 FindOpenGL 用 OPENGL_opengl_LIBRARY，旧版用 OPENGL_gl_LIBRARY，
# 都取不到时说明靠 OpenGL::GL 导入目标传递，这里统一成一个可读的字符串。
if(DEFINED OPENGL_opengl_LIBRARY AND OPENGL_opengl_LIBRARY)
    set(SHADOW_OPENGL_IMPL "${OPENGL_opengl_LIBRARY}")
elseif(DEFINED OPENGL_gl_LIBRARY AND OPENGL_gl_LIBRARY)
    set(SHADOW_OPENGL_IMPL "${OPENGL_gl_LIBRARY}")
else()
    set(SHADOW_OPENGL_IMPL "OpenGL::GL（导入目标）")
endif()

message(STATUS "")
message(STATUS "========== 光影雕塑 构建配置 ==========")
message(STATUS "  版本        : ${PROJECT_VERSION}")
message(STATUS "  构建类型    : ${CMAKE_BUILD_TYPE}")
message(STATUS "  C++ 标准    : C++${CMAKE_CXX_STANDARD}")
message(STATUS "  编译器      : ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
message(STATUS "  GLFW        : ${GLFW3_VERSION}")
message(STATUS "  GLEW        : ${GLEW_VERSION}")
message(STATUS "  OpenGL 库   : ${SHADOW_OPENGL_IMPL}")
message(STATUS "  源码目录    : ${CMAKE_CURRENT_SOURCE_DIR}")
message(STATUS "  构建目录    : ${CMAKE_BINARY_DIR}")
message(STATUS "======================================")
message(STATUS "")
