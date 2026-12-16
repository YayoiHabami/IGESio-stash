# 実OpenGLコンテキストを用いるテスト
# コンテキストを作成できない環境では、各テストは実行時にスキップする.
# 環境変数IGESIO_REQUIRE_GL_CONTEXTに0以外の値を設定すると、スキップではなく失敗として扱う.
set(TEST_SOURCES
    gl_test_context.cpp
    image_utils.cpp
    render_test_utils.cpp
    test_entity_render_context.cpp
    test_gl_backend_context.cpp
    test_line_width_context.cpp
    test_mesh_render_context.cpp
    test_nurbs_render_context.cpp
    test_screenshot_context.cpp
    test_shader_availability_context.cpp
    test_texture_unit_context.cpp
)

# コンテキストの作成はプラットフォームごとに実装を分ける.
# macOSではウィンドウを伴わないCGLのコンテキストを使い、GLFWを必要としない
# (ウィンドウサーバーに接続できないCIの実行環境でも動作させるため)
if(APPLE)
    list(APPEND TEST_SOURCES gl_test_context_cgl.cpp)
else()
    include(${PROJECT_SOURCE_DIR}/cmake/fetch_glfw.cmake)
    list(APPEND TEST_SOURCES gl_test_context_glfw.cpp)
endif()

# 拡張が登録する独自のシェーダーの検証は、対応する拡張が有効な場合のみ
if(IGESIO_ENABLE_INSPECTION_EXTENSION)
    list(APPEND TEST_SOURCES test_inspection_render_context.cpp)
endif()

add_executable(test_graphics_gl ${TEST_SOURCES})
target_link_libraries(test_graphics_gl PRIVATE gtest gtest_main igesio)
if(APPLE)
    # CGLとOpenGL関数の実体はOpenGLフレームワークにある
    target_link_libraries(test_graphics_gl PRIVATE OpenGL::GL)
    # macOSはOpenGLを非推奨としており、CGLの使用で警告が出るため抑止する
    target_compile_definitions(test_graphics_gl PRIVATE GL_SILENCE_DEPRECATION)
else()
    target_link_libraries(test_graphics_gl PRIVATE glfw)
endif()

if(WIN32)
    # 環境変数の取得に用いるstd::getenvへの、MSVCランタイムの非推奨警告を抑止する
    target_compile_definitions(test_graphics_gl PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

# 同ディレクトリのヘルパー (gl_test_context.h等) を引く
target_include_directories(test_graphics_gl PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

add_test(NAME test_graphics_gl COMMAND test_graphics_gl)
