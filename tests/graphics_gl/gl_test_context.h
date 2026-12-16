/**
 * @file tests/graphics_gl/gl_test_context.h
 * @brief 実OpenGLコンテキストを用いるテストのための、コンテキストの作成とフィクスチャ
 * @author Yayoi Habami
 * @date 2026-12-15
 * @copyright 2026 Yayoi Habami
 * @note コンテキストの作成はプラットフォームごとに実装を分ける.
 *       macOS以外ではGLFWの非表示ウィンドウ (gl_test_context_glfw.cpp)、
 *       macOSではウィンドウを伴わないCGLのコンテキスト
 *       (gl_test_context_cgl.cpp) を用いる. いずれも画面には何も表示しない.
 * @note macOSのコンテキストは既定のフレームバッファを持たない. このため、
 *       描画の検証は`EntityRenderer::CaptureScreenshot` (自前のフレームバッファ
 *       オブジェクトに描画する) を通して行うこと.
 * @note コンテキストを作成できない環境 (ディスプレイの無いCI等) では、
 *       テストをスキップする. 環境変数`IGESIO_REQUIRE_GL_CONTEXT`に`0`以外の
 *       値を設定した場合は、スキップではなく失敗として扱う.
 */
#ifndef TESTS_GRAPHICS_GL_GL_TEST_CONTEXT_H_
#define TESTS_GRAPHICS_GL_GL_TEST_CONTEXT_H_

#include <gtest/gtest.h>

#include <memory>
#include <string>

#include "igesio/graphics/core/gl_types.h"
#include "igesio/graphics/core/i_open_gl.h"



namespace igesio::graphics::test {

/// @brief テストで作成するコンテキストの種類
enum class ContextKind {
    /// @brief graphicsモジュールが要求する最低バージョン (OpenGL 4.1 core)
    /// @note ドライバによっては、要求より新しいバージョンのコンテキストが
    ///       作成される. 実際のバージョンは`IOpenGL::ContextVersion`で確認する
    kMinimum,
    /// @brief 環境で作成できる最新バージョン (OpenGL 4.6〜4.1 core)
    kLatest,
    /// @brief 最低バージョンに満たないバージョン
    /// @note macOS以外ではOpenGL 3.3 core、macOSではOpenGL 2.1を要求する
    kBelowMinimum
};

/// @brief コンテキストの種類を表示用の文字列に変換する
/// @param kind コンテキストの種類
/// @return テスト名の接尾辞にも使える、英数字のみの文字列
std::string ToString(ContextKind kind);

/// @brief パラメータ化テストの名前に、コンテキストの種類を用いるための関数オブジェクト
struct ContextKindName {
    /// @brief テストのパラメータを名前に変換する
    /// @param info テストのパラメータ
    /// @return `ToString`の戻り値
    std::string operator()(
            const ::testing::TestParamInfo<ContextKind>& info) const {
        return ToString(info.param);
    }
};

/// @brief テスト用のOpenGLコンテキスト
/// @note 作成時にカレントコンテキストとなり、破棄時に解放される.
///       同時に保持するコンテキストは1つまでとすること
class GLTestContext {
 public:
    /// @brief デストラクタ
    virtual ~GLTestContext() = default;

    /// @brief OpenGL関数のローダを取得する
    /// @return `CreateGLBackend`に渡せるローダ
    virtual GLProcLoader Loader() const = 0;
};

/// @brief コンテキストの作成結果
struct GLTestContextResult {
    /// @brief 作成したコンテキスト. 作成できなかった場合はnullptr
    std::unique_ptr<GLTestContext> context;
    /// @brief 作成できなかった理由. 作成できた場合は空
    std::string failure_reason;
};

/// @brief テスト用のOpenGLコンテキストを作成してカレントにする
/// @param kind コンテキストの種類
/// @return コンテキスト、または作成できなかった理由
/// @note プラットフォームごとのソースファイルで定義する
GLTestContextResult CreateGLTestContext(ContextKind kind);

/// @brief カレントコンテキストのOpenGLバージョンを取得する
/// @param loader OpenGL関数のローダ
/// @return GL_VERSIONの文字列の先頭から読み取ったバージョン.
///         読み取れなかった場合は{0, 0}
/// @note graphicsモジュールのバックエンドを介さずに取得する. 最低バージョンに
///       満たないコンテキストではバックエンドを生成できないため
GLVersion QueryContextVersion(GLProcLoader loader);

/// @brief カレントコンテキストの説明を取得する
/// @param loader OpenGL関数のローダ
/// @return GL_VERSIONとGL_RENDERERを含む1行の文字列
std::string DescribeContext(GLProcLoader loader);

/// @brief 環境変数の値を取得する
/// @param name 環境変数の名前
/// @return 設定されていない場合は空文字列
std::string ReadEnvironmentVariable(const std::string& name);

/// @brief コンテキストを作成できない場合に、テストを失敗として扱うか判定する
/// @return 環境変数`IGESIO_REQUIRE_GL_CONTEXT`に`0`以外の値が設定されている
///         場合はtrue
bool IsGLContextRequired();

/// @brief 実OpenGLコンテキストを用いるテストのフィクスチャ
/// @note テスト本体の先頭で`Acquire`を呼び、falseの場合は直ちにreturnすること.
///       コンテキストの種類をパラメータとするテストでは`GLContextKindTest`を
///       用いる (`SetUp`で`Acquire`を呼ぶ)
/// @note レンダラ等、OpenGLのリソースを持つオブジェクトはテスト本体の
///       ローカル変数とすること. フィクスチャのコンテキストより先に破棄される
class GLContextTest : public ::testing::Test {
 protected:
    /// @brief コンテキストを作成し、バックエンドを生成する
    /// @param kind コンテキストの種類
    /// @return 作成できた場合はtrue. falseの場合、テストはスキップまたは
    ///         失敗として記録済みである
    /// @note 保持中のコンテキストがある場合は、先に破棄する.
    ///       `kBelowMinimum`ではバックエンドを生成しない (`gl_`はnullptr)
    bool Acquire(ContextKind kind);

    /// @brief 保持中のバックエンドとコンテキストを破棄する
    void Release();

    /// @brief 後始末として、保持中のバックエンドとコンテキストを破棄する
    void TearDown() override;

    /// @brief 保持中のコンテキストのバージョンを取得する
    /// @return コンテキストを保持していない場合は{0, 0}
    GLVersion ContextVersion() const;

    /// @brief 保持中のコンテキスト. 保持していない場合はnullptr
    std::unique_ptr<GLTestContext> context_;
    /// @brief 保持中のコンテキストに対するバックエンド. 無い場合はnullptr
    std::shared_ptr<IOpenGL> gl_;

 private:
    /// @brief コンテキストを使えないことを、スキップまたは失敗として記録する
    /// @param reason 使えない理由
    void ReportUnavailable(const std::string& reason);

    /// @brief テストをスキップとして記録する
    /// @param reason スキップの理由
    void RecordSkip(const std::string& reason);

    /// @brief テストを失敗として記録する
    /// @param reason 失敗の理由
    void RecordFailure(const std::string& reason);
};

/// @brief コンテキストの種類をパラメータとするテストのフィクスチャ
/// @note `SetUp`でパラメータの種類のコンテキストを作成する. 作成できない
///       場合は、テスト本体を実行しない
class GLContextKindTest
        : public GLContextTest,
          public ::testing::WithParamInterface<ContextKind> {
 protected:
    /// @brief パラメータの種類のコンテキストを作成する
    void SetUp() override;
};

}  // namespace igesio::graphics::test

#endif  // TESTS_GRAPHICS_GL_GL_TEST_CONTEXT_H_
