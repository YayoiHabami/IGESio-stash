/**
 * @file tests/graphics_gl/gl_test_context_glfw.cpp
 * @brief GLFWの非表示ウィンドウによる、テスト用OpenGLコンテキストの作成
 * @author Yayoi Habami
 * @date 2026-12-15
 * @copyright 2026 Yayoi Habami
 * @note macOS以外で使用する. ウィンドウは非表示のまま作成し、画面には
 *       何も表示しない. ディスプレイの無い環境 (Linuxでは仮想ディスプレイが
 *       無い場合) では作成に失敗する.
 */
#include "gl_test_context.h"

#include <memory>
#include <string>
#include <vector>

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

namespace igesio::graphics::test {

namespace {

/// @brief 非表示ウィンドウの幅 [px]
/// @note 描画は自前のフレームバッファオブジェクトに対して行うため、
///       ウィンドウの大きさは結果に影響しない
constexpr int kWindowWidth = 64;
/// @brief 非表示ウィンドウの高さ [px]
constexpr int kWindowHeight = 64;

/// @brief 直近のGLFWのエラーの説明を取得する
/// @return 書き換え可能な文字列への参照
std::string& LastGlfwError() {
    static std::string message;
    return message;
}

/// @brief GLFWのエラーを記録する
/// @param code GLFWのエラーコード
/// @param description エラーの説明
void RecordGlfwError(const int code, const char* description) {
    LastGlfwError() = "GLFW error " + std::to_string(code) + ": " +
                      (description != nullptr ? description : "");
}

/// @brief GLFWライブラリの初期化と終了を管理するクラス
class GlfwLibrary {
 public:
    /// @brief エラーの記録を設定し、GLFWを初期化する
    GlfwLibrary() {
        glfwSetErrorCallback(&RecordGlfwError);
        initialized_ = (glfwInit() == GLFW_TRUE);
    }

    /// @brief GLFWを終了する
    ~GlfwLibrary() {
        if (initialized_) glfwTerminate();
    }

    GlfwLibrary(const GlfwLibrary&) = delete;
    GlfwLibrary& operator=(const GlfwLibrary&) = delete;

    /// @brief 初期化に成功したか判定する
    /// @return 成功した場合はtrue
    bool IsInitialized() const { return initialized_; }

 private:
    /// @brief 初期化に成功したか
    bool initialized_ = false;
};

/// @brief GLFWを初期化する (プロセスで1回)
/// @return 初期化に成功している場合はtrue
bool EnsureGlfwInitialized() {
    static const GlfwLibrary library;
    return library.IsInitialized();
}

/// @brief GLFWの非表示ウィンドウが持つコンテキスト
class GlfwTestContext : public GLTestContext {
 public:
    /// @brief ウィンドウのコンテキストをカレントにする
    /// @param window 作成済みのウィンドウ. このオブジェクトが破棄する
    explicit GlfwTestContext(GLFWwindow* window) : window_(window) {
        glfwMakeContextCurrent(window_);
    }

    /// @brief カレントコンテキストを解除し、ウィンドウを破棄する
    ~GlfwTestContext() override {
        glfwMakeContextCurrent(nullptr);
        glfwDestroyWindow(window_);
    }

    GlfwTestContext(const GlfwTestContext&) = delete;
    GlfwTestContext& operator=(const GlfwTestContext&) = delete;

    /// @brief OpenGL関数のローダを取得する
    /// @return `glfwGetProcAddress`
    GLProcLoader Loader() const override {
        return reinterpret_cast<GLProcLoader>(glfwGetProcAddress);
    }

 private:
    /// @brief コンテキストを持つ非表示ウィンドウ
    GLFWwindow* window_;
};

/// @brief コンテキストの種類から、要求するバージョンの候補を取得する
/// @param kind コンテキストの種類
/// @return 先頭から順に試すバージョン
std::vector<GLVersion> RequestedVersions(const ContextKind kind) {
    switch (kind) {
        case ContextKind::kMinimum:
            return {kMinGLVersion};
        case ContextKind::kLatest:
            return {{4, 6}, {4, 5}, {4, 4}, {4, 3}, {4, 2}, kMinGLVersion};
        case ContextKind::kBelowMinimum:
            return {{3, 3}};
    }
    return {};
}

/// @brief 指定バージョンのcoreプロファイルのコンテキストを持つ、非表示ウィンドウを作成する
/// @param version 要求するOpenGLバージョン
/// @return 作成できなかった場合はnullptr
GLFWwindow* CreateHiddenWindow(const GLVersion version) {
    glfwDefaultWindowHints();
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, version.major);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, version.minor);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
    return glfwCreateWindow(kWindowWidth, kWindowHeight,
                            "igesio graphics test", nullptr, nullptr);
}

}  // namespace



GLTestContextResult CreateGLTestContext(const ContextKind kind) {
    if (!EnsureGlfwInitialized()) {
        return {nullptr, "glfwInit failed: " + LastGlfwError()};
    }

    for (const auto& version : RequestedVersions(kind)) {
        GLFWwindow* window = CreateHiddenWindow(version);
        if (window != nullptr) {
            return {std::make_unique<GlfwTestContext>(window), {}};
        }
    }
    return {nullptr, "glfwCreateWindow failed: " + LastGlfwError()};
}

}  // namespace igesio::graphics::test
