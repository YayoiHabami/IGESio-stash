/**
 * @file tests/graphics_gl/test_gl_backend_context.cpp
 * @brief 実OpenGLコンテキストに対する、GLバックエンドの生成と能力の検証
 * @author Yayoi Habami
 * @date 2026-12-15
 * @copyright 2026 Yayoi Habami
 * @note テスト対象:
 *       - `CreateGLBackend`: 最低バージョン以上のコンテキストでの生成、
 *         最低バージョン未満のコンテキストと、関数を取得できないローダでの例外
 *       - `IOpenGL::ContextVersion` / `IOpenGL::GL43` /
 *         `IOpenGL::MaxTextureBufferSize`
 *       - `IOpenGL43::DispatchCompute` / `IOpenGL43::GLMemoryBarrier`
 *         (コンピュートシェーダーでバッファに書き込み、読み戻す)
 * @note コンテキストを作成できない環境ではスキップする
 *       (gl_test_context.hを参照).
 * @note TODO: 最低バージョン未満のコンテキストは、要求より新しいバージョンを
 *       返すドライバ (Mesa等) では作成できないため、その場合はスキップする.
 *       OpenGL 4.2のコンテキスト (`GL43`がnullptrになる境界のすぐ内側) は、
 *       4.2を返すドライバが手元に無いため未検証.
 */
#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <string>
#include <vector>

#include "igesio/common/errors.h"
#include "igesio/graphics/core/gl_backend.h"
#include "igesio/graphics/core/gl_types.h"
#include "igesio/graphics/core/i_open_gl.h"

#include "gl_test_context.h"

namespace {

namespace i_graph = igesio::graphics;
namespace gl = igesio::graphics::gl;
using i_graph::GLVersion;
using i_graph::test::ContextKind;
using i_graph::test::ContextKindName;
using i_graph::test::GLContextKindTest;
using i_graph::test::GLContextTest;

/// @brief OpenGL 4.3 (`IOpenGL::GL43`を取得できる最初のバージョン)
constexpr GLVersion kGL43 = {4, 3};

/// @brief GL_MAX_TEXTURE_BUFFER_SIZEの値
constexpr gl::Enum kMaxTextureBufferSizeName = 0x8C2B;

/// @brief OpenGL 4.1の仕様が保証する、GL_MAX_TEXTURE_BUFFER_SIZEの最小値
constexpr gl::Int kSpecMinTextureBufferSize = 65536;

/// @brief コンピュートシェーダーの計算結果を比較する際の許容誤差
/// @note 期待値はいずれも単精度で正確に表せる整数値である
constexpr float kComputeTolerance = 1e-6f;

/// @brief コンピュートシェーダーが書き込む要素の数
constexpr std::size_t kNumComputeValues = 64;

/// @brief コンピュートシェーダーのローカルワークグループの大きさ
/// @note `kComputeShaderSource`の`local_size_x`と一致させる
constexpr gl::Uint kComputeLocalSize = 16;

/// @brief バッファの各要素に`i * scale + 1`を書き込むコンピュートシェーダー
const char* const kComputeShaderSource = R"(#version 430 core
layout(local_size_x = 16) in;
layout(std430, binding = 0) buffer Values {
    float values[];
};
uniform float scale;
void main() {
    uint i = gl_GlobalInvocationID.x;
    values[i] = float(i) * scale + 1.0;
}
)";

/// @brief どの関数も取得できないローダ
/// @return 常にnullptr
void* LoadNothing(const char*) {
    return nullptr;
}

/// @brief コンピュートシェーダーのプログラムを作成する
/// @param gl バックエンド
/// @param source コンピュートシェーダーのソース
/// @return リンク済みのプログラムのID. コンパイルまたはリンクに失敗した
///         場合は0
gl::Uint CreateComputeProgram(i_graph::IOpenGL& gl, const char* source) {
    const gl::Uint shader = gl.CreateShader(gl::kComputeShader);
    gl.ShaderSource(shader, 1, &source, nullptr);
    gl.CompileShader(shader);
    gl::Int compiled = 0;
    gl.GetShaderiv(shader, gl::kCompileStatus, &compiled);

    const gl::Uint program = gl.CreateProgram();
    gl.AttachShader(program, shader);
    gl.LinkProgram(program);
    gl::Int linked = 0;
    gl.GetProgramiv(program, gl::kLinkStatus, &linked);
    gl.DeleteShader(shader);

    if (compiled == 0 || linked == 0) {
        gl.DeleteProgram(program);
        return 0;
    }
    return program;
}

/// @brief コンテキストの種類ごとに、バックエンドの能力を検証するフィクスチャ
class GLBackendKindTest : public GLContextKindTest {};

/// @brief 特定の種類のコンテキストで、バックエンドを検証するフィクスチャ
class GLBackendContextTest : public GLContextTest {};

}  // namespace



/**
 * コンテキストの能力
 */

// ContextVersion: GL_VERSIONの文字列と一致し、最低バージョン以上である
TEST_P(GLBackendKindTest, ContextVersion_MatchesVersionString) {
    const GLVersion reported =
            i_graph::test::QueryContextVersion(context_->Loader());

    EXPECT_EQ(gl_->ContextVersion(), reported);
    EXPECT_GE(gl_->ContextVersion(), i_graph::kMinGLVersion);
}

// GL43: コンテキストがOpenGL 4.3以上の場合に限り取得できる
TEST_P(GLBackendKindTest, GL43_AvailableOnlyFromVersion43) {
    const bool expected = gl_->ContextVersion() >= kGL43;

    EXPECT_EQ(gl_->GL43() != nullptr, expected);
}

// MaxTextureBufferSize: ドライバの報告値と一致し、仕様の最小値以上である
TEST_P(GLBackendKindTest, MaxTextureBufferSize_MatchesDriverValue) {
    gl::Int reported = 0;
    gl_->GetIntegerv(kMaxTextureBufferSizeName, &reported);

    EXPECT_EQ(gl_->MaxTextureBufferSize(), reported);
    EXPECT_GE(gl_->MaxTextureBufferSize(), kSpecMinTextureBufferSize);
}

// バックエンドの生成直後に、OpenGLのエラーが残っていない
TEST_P(GLBackendKindTest, GetError_NoErrorAfterCreation) {
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
}

INSTANTIATE_TEST_SUITE_P(
        GLBackend, GLBackendKindTest,
        ::testing::Values(
                // 最低バージョン (OpenGL 4.1) を要求したコンテキスト
                ContextKind::kMinimum,
                // 環境で作成できる最新バージョンのコンテキスト
                ContextKind::kLatest),
        ContextKindName());



/**
 * CreateGLBackend
 */

// 境界のすぐ内側: 最低バージョンを要求したコンテキストでは生成できる
TEST_F(GLBackendContextTest, CreateGLBackend_MinimumContext) {
    if (!Acquire(ContextKind::kMinimum)) return;

    EXPECT_NO_THROW(i_graph::CreateGLBackend(context_->Loader()));
}

// 境界のすぐ外側: 最低バージョンに満たないコンテキストでは例外を投げる
TEST_F(GLBackendContextTest,
       CreateGLBackend_ThrowsImplementationErrorWhenContextIsBelowMinimum) {
    if (!Acquire(ContextKind::kBelowMinimum)) return;
    const GLVersion version = ContextVersion();
    if (version >= i_graph::kMinGLVersion) {
        GTEST_SKIP() << "the driver returned OpenGL " << version.major << "."
                     << version.minor << " for a below-minimum request";
    }

    EXPECT_THROW(i_graph::CreateGLBackend(context_->Loader()),
                 igesio::ImplementationError);
}

// 関数を1つも取得できないローダでは例外を投げる (コンテキストは不要)
TEST(GLBackendLoaderTest,
     CreateGLBackend_ThrowsImplementationErrorWhenFunctionsCannotBeLoaded) {
    EXPECT_THROW(i_graph::CreateGLBackend(&LoadNothing),
                 igesio::ImplementationError);
}



/**
 * IOpenGL43 (コンピュートシェーダー)
 */

// コンピュートシェーダーがバッファに書き込んだ値を、CPUから読み戻せる
TEST_F(GLBackendContextTest, Compute_DispatchWritesShaderStorageBuffer) {
    if (!Acquire(ContextKind::kLatest)) return;
    i_graph::IOpenGL43* gl43 = gl_->GL43();
    if (gl43 == nullptr) {
        GTEST_SKIP() << "compute shaders require OpenGL 4.3 or later";
    }
    constexpr float kScale = 2.0f;

    const gl::Uint program = CreateComputeProgram(*gl_, kComputeShaderSource);
    ASSERT_NE(program, 0u);

    // すべて0のバッファを作成し、バインディングポイント0に関連付ける
    const std::vector<float> zeros(kNumComputeValues, 0.0f);
    const auto num_bytes =
            static_cast<gl::Sizeiptr>(zeros.size() * sizeof(float));
    gl::Uint buffer = 0;
    gl_->GenBuffers(1, &buffer);
    gl_->BindBuffer(gl::kShaderStorageBuffer, buffer);
    gl_->BufferData(gl::kShaderStorageBuffer, num_bytes, zeros.data(),
                    gl::kStaticDraw);
    gl_->BindBufferBase(gl::kShaderStorageBuffer, 0, buffer);

    gl_->UseProgram(program);
    gl_->Uniform1f(gl_->GetUniformLocation(program, "scale"), kScale);
    gl43->DispatchCompute(
            static_cast<gl::Uint>(kNumComputeValues) / kComputeLocalSize, 1, 1);
    gl43->GLMemoryBarrier(gl::kAllBarrierBits);

    std::vector<float> values(kNumComputeValues, -1.0f);
    gl_->GetBufferSubData(gl::kShaderStorageBuffer, 0, num_bytes,
                          values.data());
    const gl::Enum error = gl_->GetError();

    gl_->UseProgram(0);
    gl_->DeleteBuffers(1, &buffer);
    gl_->DeleteProgram(program);

    EXPECT_EQ(error, gl::kNoError);
    for (std::size_t i = 0; i < values.size(); ++i) {
        EXPECT_NEAR(values[i], static_cast<float>(i) * kScale + 1.0f,
                    kComputeTolerance)
                << "index " << i;
    }
}
