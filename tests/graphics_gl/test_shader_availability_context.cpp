/**
 * @file tests/graphics_gl/test_shader_availability_context.cpp
 * @brief 実OpenGLコンテキストでの、シェーダーのコンパイルとバージョンごとの可否の検証
 * @author Yayoi Habami
 * @date 2026-12-15
 * @copyright 2026 Yayoi Habami
 * @note テスト対象:
 *       - `EntityRenderer::Initialize`: 組み込みシェーダーが、最低バージョン
 *         (OpenGL 4.1) と最新バージョンの両方のコンテキストでコンパイルと
 *         リンクに成功すること
 *       - `ShaderInfo::min_gl_version`: OpenGL 4.3の機能 (シェーダーストレージ
 *         バッファ) を使うシェーダーが、4.3以上のコンテキストでのみコンパイル
 *         され、4.3未満のコンテキストでは例外にならずに除外されること
 *       - `EntityRenderer::SetShaderOverride`: 上記のシェーダーへの差し替えが、
 *         4.3以上のコンテキストでのみ描画に使われること
 * @note 可否の判定そのもの (バージョンの比較) は、モックを用いる
 *       tests/graphics/test_shader_availability.cppで検証する. ここでは、
 *       実際のGLSLと実際のドライバで同じ結果になることを確認する.
 * @note ShaderRegistryに登録解除は無いため、登録は名前ごとに1回に限る.
 *       登録したシェーダーは、同じプロセスの以降のテストでも、4.3以上の
 *       コンテキストではコンパイルされる.
 * @note コンテキストを作成できない環境ではスキップする
 *       (gl_test_context.hを参照).
 * @note TODO: 要求するバージョンを誤って低く登録したシェーダー (4.3のGLSLを
 *       4.1で使えると登録した場合) が`Initialize`で例外になることは、登録を
 *       取り消せず以降のテストに影響するため検証しない.
 */
#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "igesio/common/errors.h"
#include "igesio/numerics/core/matrix.h"
#include "igesio/entities/curves/line.h"
#include "igesio/entities/surfaces/ruled_surface.h"
#include "igesio/graphics/core/draw_context.h"
#include "igesio/graphics/core/gl_types.h"
#include "igesio/graphics/core/shader_code.h"
#include "igesio/graphics/core/shader_id.h"
#include "igesio/graphics/renderer.h"
#include "igesio/graphics/shader_registry.h"

#include "gl_test_context.h"
#include "image_utils.h"
#include "render_test_utils.h"

namespace {

namespace i_graph = igesio::graphics;
namespace i_ent = igesio::entities;
namespace i_test = igesio::graphics::test;
namespace gl = igesio::graphics::gl;
using igesio::Vector3d;
using i_graph::GLVersion;
using i_graph::ShaderId;
using i_test::ContextKind;

/// @brief OpenGL 4.3 (シェーダーストレージバッファが使える最初のバージョン)
constexpr GLVersion kGL43 = {4, 3};

/// @brief 差し替えたシェーダーが出力する色 (純粋な緑)
/// @note 陰影付きの面では現れない色とし、差し替えが使われたことを判別する
constexpr i_test::Rgb kTintRgb = {0, 255, 0};

/// @brief すべての組み込みシェーダーを取得する
/// @return 組み込みシェーダーのShaderIdの一覧
std::vector<ShaderId> BuiltinShaders() {
    return {ShaderId::kGeneralCurve, ShaderId::kCircularArc,
            ShaderId::kEllipse, ShaderId::kCopiousData, ShaderId::kSegment,
            ShaderId::kLine, ShaderId::kPoint,
            ShaderId::kRationalBSplineCurve, ShaderId::kSurfaceEdge,
            ShaderId::kGeneralSurface, ShaderId::kRationalBSplineSurface};
}

/// @brief 汎用の面と同じ頂点属性を受け取る、OpenGL 4.3の頂点シェーダー
const char* const kTintVertexSource = R"(#version 430 core
layout(location = 0) in vec3 aPos;
uniform mat4 model;
uniform mat4 view;
uniform mat4 projection;
void main() {
    gl_Position = projection * view * model * vec4(aPos, 1.0);
}
)";

/// @brief シェーダーストレージバッファの色をそのまま出力する、OpenGL 4.3の
///        フラグメントシェーダー
/// @note シェーダーストレージバッファはOpenGL 4.3で追加された機能であり、
///       OpenGL 4.1のGLSLではコンパイルできない
const char* const kTintFragmentSource = R"(#version 430 core
layout(std430, binding = 0) buffer Tint {
    vec4 tint;
};
out vec4 fragColor;
void main() {
    fragColor = tint;
}
)";

/// @brief OpenGL 4.3を要求する、面塗りのシェーダーを取得する (初回のみ登録)
/// @return 登録済みのShaderId
ShaderId GL43TintShader() {
    const std::string name = "TestContextGL43TintFill";
    if (const auto found = i_graph::ShaderRegistry::Find(name)) return *found;

    i_graph::ShaderInfo info;
    info.name = name;
    info.code = i_graph::ShaderCode(kTintVertexSource, kTintFragmentSource);
    info.uses_lighting = false;
    info.category = i_graph::ShaderDrawCategory::kSurfaceFill;
    info.min_gl_version = kGL43;
    return i_graph::ShaderRegistry::Register(info);
}

/// @brief 2つの線分を結ぶ線織面を作成する
/// @return 4×3の、わずかにねじれた四辺形の面.
///         面塗りは`ShaderId::kGeneralSurface`で描かれる
std::shared_ptr<i_ent::RuledSurface> MakeRuledQuad() {
    const auto line1 = i_ent::MakeLine(
            Vector3d(0.0, 0.0, 0.0), Vector3d(4.0, 0.0, 0.0));
    const auto line2 = i_ent::MakeLine(
            Vector3d(0.0, 3.0, 1.0), Vector3d(4.0, 3.0, 0.0));
    return i_ent::MakeRuledSurface(line1, line2);
}

/// @brief 画像のうち、指定の色と一致する画素数を計算する
/// @param image 画像
/// @param color 数える色
/// @return 色が完全に一致する画素の数
std::size_t CountPixelsOfColor(const i_test::Image& image,
                               const i_test::Rgb& color) {
    std::size_t count = 0;
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            if (image.At(x, y) == color) ++count;
        }
    }
    return count;
}

/// @brief コンテキストの種類ごとに、シェーダーの可否を検証するフィクスチャ
class ShaderAvailabilityContextTest : public i_test::GLContextKindTest {};

}  // namespace



/**
 * コンパイル
 */

// 組み込みシェーダーは、どちらのコンテキストでもコンパイルとリンクに成功する
TEST_P(ShaderAvailabilityContextTest, Initialize_CompilesBuiltinShaders) {
    i_graph::EntityRenderer renderer(gl_);

    ASSERT_NO_THROW(renderer.Initialize());

    EXPECT_TRUE(renderer.IsInitialized());
    for (const auto id : BuiltinShaders()) {
        EXPECT_TRUE(renderer.IsShaderAvailable(id));
    }
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
}

// OpenGL 4.3を要求するシェーダーは、4.3以上のコンテキストでのみコンパイルされ、
// 4.3未満のコンテキストでは例外にならずに除外される
TEST_P(ShaderAvailabilityContextTest,
       Initialize_CompilesGL43ShaderOnlyWhenContextSupportsIt) {
    const ShaderId shader = GL43TintShader();
    const bool expected = gl_->ContextVersion() >= kGL43;
    i_graph::EntityRenderer renderer(gl_);

    ASSERT_NO_THROW(renderer.Initialize());

    EXPECT_EQ(renderer.IsShaderAvailable(shader), expected);
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
}



/**
 * 差し替え
 */

// OpenGL 4.3を要求するシェーダーへの差し替えは、4.3以上のコンテキストでは
// 描画に使われ、4.3未満のコンテキストでは無視されて元のシェーダーで描画される
TEST_P(ShaderAvailabilityContextTest,
       Draw_UsesGL43OverrideOnlyWhenContextSupportsIt) {
    const ShaderId shader = GL43TintShader();
    const bool supported = gl_->GL43() != nullptr;
    auto setup = i_test::MakeRenderSetup(gl_);
    setup.root->AddEntity(MakeRuledQuad());
    auto& renderer = *setup.renderer;
    renderer.SetDisplayMode(i_graph::DisplayMode::kNoEdge);
    renderer.Camera().SetStandardView(i_graph::StandardView::kIso);
    renderer.FitView();

    // 差し替え先のシェーダーが読む色のバッファを用意する.
    // シェーダーストレージバッファは4.3未満のコンテキストでは作成できない
    gl::Uint tint_buffer = 0;
    if (supported) {
        const std::array<float, 4> tint = {0.0f, 1.0f, 0.0f, 1.0f};
        gl_->GenBuffers(1, &tint_buffer);
        gl_->BindBuffer(gl::kShaderStorageBuffer, tint_buffer);
        gl_->BufferData(
                gl::kShaderStorageBuffer,
                static_cast<gl::Sizeiptr>(tint.size() * sizeof(float)),
                tint.data(), gl::kStaticDraw);
    }
    int setup_calls = 0;
    i_graph::ShaderOverride shader_override;
    shader_override.shader = shader;
    shader_override.setup = [&setup_calls, tint_buffer](
                                    i_graph::IOpenGL& backend, gl::Uint) {
        ++setup_calls;
        backend.BindBufferBase(gl::kShaderStorageBuffer, 0, tint_buffer);
    };
    renderer.SetShaderOverride(ShaderId::kGeneralSurface, shader_override);

    const auto image = i_test::Capture(renderer);
    const gl::Enum error = gl_->GetError();
    if (supported) gl_->DeleteBuffers(1, &tint_buffer);

    const std::size_t foreground =
            i_test::MakeForegroundMask(image, i_test::kBackgroundRgb).Count();
    const std::size_t tinted = CountPixelsOfColor(image, kTintRgb);
    EXPECT_EQ(error, gl::kNoError);
    ASSERT_GT(foreground, 0u);
    if (supported) {
        EXPECT_EQ(tinted, foreground);
        EXPECT_GT(setup_calls, 0);
    } else {
        EXPECT_EQ(tinted, 0u);
        EXPECT_EQ(setup_calls, 0);
    }
}

INSTANTIATE_TEST_SUITE_P(
        ShaderAvailability, ShaderAvailabilityContextTest,
        ::testing::Values(
                // 最低バージョン (OpenGL 4.1) を要求したコンテキスト.
                // 4.3を要求するシェーダーは除外される
                ContextKind::kMinimum,
                // 環境で作成できる最新バージョンのコンテキスト.
                // 4.3以上であれば、4.3を要求するシェーダーも使える
                ContextKind::kLatest),
        i_test::ContextKindName());
