/**
 * @file examples/gui/gl_context.h
 * @brief サンプルGUI共通の、OpenGLコンテキスト付きウィンドウの作成関数
 * @author Yayoi Habami
 * @date 2026-12-15
 * @copyright 2026 Yayoi Habami
 * @note graphicsモジュールはOpenGL 4.1 core以上のコンテキストで動作する.
 *       コンピュートシェーダー等のOpenGL 4.3以降の機能を使う拡張は、コンテキストが
 *       対応する場合にのみ有効になるため、利用可能な最新バージョンを要求する.
 */
#ifndef EXAMPLES_GUI_GL_CONTEXT_H_
#define EXAMPLES_GUI_GL_CONTEXT_H_

#include <array>
#include <cstddef>
#include <utility>

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>



namespace igesio::graphics {

/// @brief ImGuiのOpenGL3バックエンドに渡すGLSLのバージョン文字列
/// @note graphicsモジュールの最低バージョン (OpenGL 4.1) に合わせる
constexpr char kImGuiGlslVersion[] = "#version 410 core";

/// @brief 利用可能な最新のcoreプロファイルのコンテキストを持つウィンドウを作成する
/// @param width ウィンドウの幅 [px]
/// @param height ウィンドウの高さ [px]
/// @param title ウィンドウのタイトル
/// @return 作成したウィンドウ. OpenGL 4.1 coreのコンテキストも作成できない
///         場合はnullptr
/// @note 新しいバージョンから順に要求し、最初に作成できたものを返す.
///       OpenGL 4.1を要求したときに、それより新しいバージョンのコンテキストが
///       返るかはドライバに依存するため、明示的に新しいバージョンから試す.
///       macOSはOpenGL 4.1までの対応のため、4.1のみを要求する.
/// @note バージョンとプロファイル以外のウィンドウヒント (GLFW_SAMPLES等) は、
///       呼び出し前に設定しておくこと. `glfwInit`の後に呼び出すこと.
inline GLFWwindow* CreateWindowWithLatestGLContext(
        const int width, const int height, const char* title) {
#ifdef __APPLE__
    constexpr std::array<std::pair<int, int>, 1> kVersions = {{{4, 1}}};
#else
    constexpr std::array<std::pair<int, int>, 3> kVersions = {
        {{4, 6}, {4, 3}, {4, 1}}};
#endif

    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    // coreプロファイル要求時のmacOSで必須のヒント (他環境では実質無影響)
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);

    // 最後の候補以外は、非対応のバージョンを要求した際のエラー通知を抑止する
    // (対応していないことは想定内であり、次の候補を試すため)
    const GLFWerrorfun error_callback = glfwSetErrorCallback(nullptr);
    GLFWwindow* window = nullptr;
    for (std::size_t i = 0; i < kVersions.size() && window == nullptr; ++i) {
        if (i + 1 == kVersions.size()) glfwSetErrorCallback(error_callback);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, kVersions[i].first);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, kVersions[i].second);
        window = glfwCreateWindow(width, height, title, nullptr, nullptr);
    }
    glfwSetErrorCallback(error_callback);
    return window;
}

}  // namespace igesio::graphics

#endif  // EXAMPLES_GUI_GL_CONTEXT_H_
