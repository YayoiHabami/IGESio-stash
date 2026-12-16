/**
 * @file tests/graphics_gl/gl_test_context_cgl.cpp
 * @brief CGLによる、テスト用OpenGLコンテキストの作成 (macOS)
 * @author Yayoi Habami
 * @date 2026-12-15
 * @copyright 2026 Yayoi Habami
 * @note macOSで使用する. ウィンドウを作成せずにコンテキストだけを作成するため、
 *       ウィンドウサーバーに接続できない環境 (CI等) でも動作する.
 *       このコンテキストは既定のフレームバッファを持たないため、描画は
 *       フレームバッファオブジェクトに対して行う必要がある.
 * @note macOSはOpenGL 4.1より新しいバージョンを提供しないため、`kMinimum`と
 *       `kLatest`はどちらもOpenGL 4.1 coreのコンテキストになる. `kBelowMinimum`は
 *       従来のプロファイル (OpenGL 2.1) を要求する.
 */
#include "gl_test_context.h"

#include <dlfcn.h>

#include <array>
#include <memory>
#include <string>

#include <OpenGL/OpenGL.h>

namespace igesio::graphics::test {

namespace {

/// @brief OpenGLフレームワークから関数のアドレスを取得する
/// @param name 関数名
/// @return 見つからない場合はnullptr
void* LoadGLSymbol(const char* name) {
    return dlsym(RTLD_DEFAULT, name);
}

/// @brief ウィンドウを伴わないCGLのコンテキスト
class CglTestContext : public GLTestContext {
 public:
    /// @brief コンテキストをカレントにする
    /// @param context 作成済みのコンテキスト. このオブジェクトが破棄する
    explicit CglTestContext(const CGLContextObj context) : context_(context) {
        CGLSetCurrentContext(context_);
    }

    /// @brief カレントコンテキストを解除し、コンテキストを破棄する
    ~CglTestContext() override {
        CGLSetCurrentContext(nullptr);
        CGLDestroyContext(context_);
    }

    CglTestContext(const CglTestContext&) = delete;
    CglTestContext& operator=(const CglTestContext&) = delete;

    /// @brief OpenGL関数のローダを取得する
    /// @return OpenGLフレームワークから関数を検索するローダ
    GLProcLoader Loader() const override { return &LoadGLSymbol; }

 private:
    /// @brief CGLのコンテキスト
    CGLContextObj context_;
};

/// @brief コンテキストの種類から、要求するプロファイルを取得する
/// @param kind コンテキストの種類
/// @return CGLのプロファイル
CGLOpenGLProfile ProfileOf(const ContextKind kind) {
    if (kind == ContextKind::kBelowMinimum) return kCGLOGLPVersion_Legacy;
    return kCGLOGLPVersion_GL4_Core;
}

}  // namespace



GLTestContextResult CreateGLTestContext(const ContextKind kind) {
    // ソフトウェアレンダラしか無い環境でも作成できるよう、ハードウェアによる
    // 描画は要求しない. ディスプレイに接続されていないレンダラも許可する
    const std::array<CGLPixelFormatAttribute, 8> attributes = {
        kCGLPFAOpenGLProfile,
        static_cast<CGLPixelFormatAttribute>(ProfileOf(kind)),
        kCGLPFAColorSize, static_cast<CGLPixelFormatAttribute>(24),
        kCGLPFADepthSize, static_cast<CGLPixelFormatAttribute>(24),
        kCGLPFAAllowOfflineRenderers,
        static_cast<CGLPixelFormatAttribute>(0)};

    CGLPixelFormatObj pixel_format = nullptr;
    GLint num_formats = 0;
    CGLError error = CGLChoosePixelFormat(
            attributes.data(), &pixel_format, &num_formats);
    if (error != kCGLNoError || pixel_format == nullptr) {
        return {nullptr, std::string("CGLChoosePixelFormat failed: ") +
                                 CGLErrorString(error)};
    }

    CGLContextObj context = nullptr;
    error = CGLCreateContext(pixel_format, nullptr, &context);
    CGLDestroyPixelFormat(pixel_format);
    if (error != kCGLNoError || context == nullptr) {
        return {nullptr, std::string("CGLCreateContext failed: ") +
                                 CGLErrorString(error)};
    }
    return {std::make_unique<CglTestContext>(context), {}};
}

}  // namespace igesio::graphics::test
