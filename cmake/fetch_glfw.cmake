# ---------------------------------------------------------------
# GLFWを取得する
# ---------------------------------------------------------------
# GUIのサンプル (examples/gui) と、実OpenGLコンテキストを用いるテスト
# (tests/graphics_gl) で共有する。どちらから先にincludeしても、取得は
# 1回だけ行われ、`glfw`ターゲットが使えるようになる。

include_guard(GLOBAL)

include(FetchContent)

FetchContent_Declare(
    glfw
    GIT_REPOSITORY https://github.com/glfw/glfw.git
    GIT_TAG 3.3.8
)
set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)

FetchContent_MakeAvailable(glfw)
