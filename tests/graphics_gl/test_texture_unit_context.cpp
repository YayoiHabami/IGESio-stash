/**
 * @file tests/graphics_gl/test_texture_unit_context.cpp
 * @brief 面のテクスチャと、NURBSのバッファテクスチャが共存できることの検証
 * @author Yayoi Habami
 * @date 2026-12-15
 * @copyright 2026 Yayoi Habami
 * @note テスト対象:
 *       - `RationalBSplineSurfaceGraphics` / `RationalBSplineCurveGraphics`が
 *         バッファテクスチャに使うテクスチャユニット (1番以降) と、面の
 *         テクスチャ (`MaterialProperty::texture`; ユニット0) の共存
 *       - 描画後に、アクティブなテクスチャユニットが0番に戻っていること
 *       - テクスチャの設定が、他のエンティティの描画に影響しないこと
 *       - RGBのテクスチャが、幅が4の倍数でない場合も正しく表示されること
 * @note テクスチャユニットの割り当てに誤りがあると、面のテクスチャの代わりに
 *       バッファテクスチャが参照される、またはその逆が起きる. 前者は面の色、
 *       後者は形状の崩れとして現れるため、色と形状の両方を確認する.
 * @note コンテキストを作成できない環境ではスキップする
 *       (gl_test_context.hを参照).
 * @note TODO: テクスチャの縦方向 (v方向) の向きは検証しない.
 */
#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

#include "igesio/numerics/core/matrix.h"
#include "igesio/entities/curves/line.h"
#include "igesio/entities/curves/rational_b_spline_curve.h"
#include "igesio/entities/interfaces/i_surface.h"
#include "igesio/entities/surfaces/rational_b_spline_surface.h"
#include "igesio/entities/surfaces/ruled_surface.h"
#include "igesio/graphics/core/camera.h"
#include "igesio/graphics/core/draw_context.h"
#include "igesio/graphics/core/gl_types.h"
#include "igesio/graphics/core/material_property.h"
#include "igesio/graphics/core/ray.h"
#include "igesio/graphics/core/texture.h"
#include "igesio/graphics/renderer.h"

#include "gl_test_context.h"
#include "image_utils.h"
#include "render_test_utils.h"

namespace {

namespace i_graph = igesio::graphics;
namespace i_ent = igesio::entities;
namespace i_test = igesio::graphics::test;
namespace gl = igesio::graphics::gl;
using igesio::Vector3d;
using i_test::ContextKind;

/// @brief GL_ACTIVE_TEXTUREの値
constexpr gl::Enum kActiveTextureName = 0x84E0;

/// @brief テスト用のテクスチャの1辺の画素数
constexpr unsigned int kTextureSize = 8;

/// @brief ある色成分が他の成分より強いとみなす、成分の差の下限
/// @note 陰影によって明るさが変わっても、色相は保たれることを利用する
constexpr int kDominanceMargin = 60;

/// @brief 形状のずれとして許容する距離 [px]
constexpr int kShapeTolerancePx = 3;

/// @brief 色を確認する標本点の、パラメータ範囲に対する位置 (0.0〜1.0) の組
/// @note 面の縁とテクスチャの色の境界を避けた位置とする
struct SamplePosition {
    /// @brief u方向の位置
    double u_ratio;
    /// @brief v方向の位置
    double v_ratio;
};

/// @brief テクスチャの左半分 (u方向の前半) に対応する標本点
constexpr std::array<SamplePosition, 6> kFirstHalfSamples = {{
    {0.15, 0.25}, {0.25, 0.5}, {0.35, 0.75},
    {0.15, 0.75}, {0.25, 0.25}, {0.35, 0.5}}};

/// @brief テクスチャの右半分 (u方向の後半) に対応する標本点
constexpr std::array<SamplePosition, 6> kSecondHalfSamples = {{
    {0.65, 0.25}, {0.75, 0.5}, {0.85, 0.75},
    {0.65, 0.75}, {0.75, 0.25}, {0.85, 0.5}}};

/// @brief 画素の色合いの分類
enum class Tone {
    /// @brief 赤が他の成分より強い
    kRed,
    /// @brief 青が他の成分より強い
    kBlue,
    /// @brief どちらでもない
    kOther
};

/// @brief 画素の色合いを分類する
/// @param color 画素の色
/// @return 赤または青が他の2成分より`kDominanceMargin`以上強い場合はその色合い
Tone ClassifyTone(const i_test::Rgb& color) {
    const int r = color[0];
    const int g = color[1];
    const int b = color[2];
    if (r >= g + kDominanceMargin && r >= b + kDominanceMargin) {
        return Tone::kRed;
    }
    if (b >= r + kDominanceMargin && b >= g + kDominanceMargin) {
        return Tone::kBlue;
    }
    return Tone::kOther;
}

/// @brief 左半分が赤、右半分が青の、指定の幅のRGBのテクスチャを作成する
/// @param width テクスチャの幅 [px]
/// @return 横方向 (面のu方向に対応) の中央で色が切り替わる、高さkTextureSizeの
///         テクスチャ. 縦方向には一様である
/// @note 幅が奇数の場合、中央の列は青になる
i_graph::Texture MakeRedBlueTextureOfWidth(const unsigned int width) {
    std::vector<unsigned char> data;
    data.reserve(static_cast<std::size_t>(width) * kTextureSize * 3);
    for (unsigned int y = 0; y < kTextureSize; ++y) {
        for (unsigned int x = 0; x < width; ++x) {
            const bool is_first_half = x < width / 2;
            data.push_back(is_first_half ? 255 : 0);
            data.push_back(0);
            data.push_back(is_first_half ? 0 : 255);
        }
    }
    return i_graph::Texture(width, kTextureSize, false, data.data());
}

/// @brief 左半分が赤、右半分が青のテクスチャを作成する
/// @return 横方向 (面のu方向に対応) の中央で色が切り替わるテクスチャ.
///         縦方向には一様である
i_graph::Texture MakeRedBlueTexture() {
    return MakeRedBlueTextureOfWidth(kTextureSize);
}

/// @brief 赤一色のテクスチャを作成する
/// @return 全画素が赤のテクスチャ
i_graph::Texture MakeRedTexture() {
    std::vector<unsigned char> data;
    data.reserve(static_cast<std::size_t>(kTextureSize) * kTextureSize * 3);
    for (unsigned int i = 0; i < kTextureSize * kTextureSize; ++i) {
        data.push_back(255);
        data.push_back(0);
        data.push_back(0);
    }
    return i_graph::Texture(kTextureSize, kTextureSize, false, data.data());
}

/// @brief テクスチャを貼る材質を作成する
/// @param texture 貼るテクスチャ
/// @return テクスチャの使用を有効にした材質
i_graph::MaterialProperty MakeTexturedMaterial(const i_graph::Texture& texture) {
    i_graph::MaterialProperty material;
    material.texture = texture;
    material.use_texture = true;
    return material;
}

/// @brief ほぼ平坦な双3次のNURBS曲面を作成する
/// @param x_offset 曲面をx方向にずらす量
/// @return x方向に4、y方向に3の広がりを持つ、制御点4×4の曲面.
///         u方向がx方向に対応する
/// @note 自分自身を隠さない形状とし、面上の点の色をそのまま確認できるようにする
std::shared_ptr<i_ent::RationalBSplineSurface> MakeFlatNurbsSurface(
        const double x_offset) {
    std::vector<std::vector<Vector3d>> grid(4, std::vector<Vector3d>(4));
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            const bool is_inner = (i == 1 || i == 2) && (j == 1 || j == 2);
            grid[i][j] = Vector3d(x_offset + 4.0 * i / 3.0, j,
                                  is_inner ? 0.3 : 0.0);
        }
    }
    return i_ent::MakeBezierSurface(grid);
}

/// @brief 2つの線分を結ぶ、平坦な線織面を作成する
/// @param x_offset 面をx方向にずらす量
/// @return x方向に4、y方向に3の広がりを持つ四辺形.
///         面塗りは汎用の面のシェーダーで描かれる
std::shared_ptr<i_ent::RuledSurface> MakeFlatRuledSurface(
        const double x_offset) {
    const auto line1 = i_ent::MakeLine(
            Vector3d(x_offset, 0.0, 0.0), Vector3d(x_offset + 4.0, 0.0, 0.0));
    const auto line2 = i_ent::MakeLine(
            Vector3d(x_offset, 3.0, 0.0), Vector3d(x_offset + 4.0, 3.0, 0.0));
    return i_ent::MakeRuledSurface(line1, line2);
}

/// @brief 曲面の上を通らない位置にある、3次のNURBS曲線を作成する
/// @return y方向に離した位置 (y=5付近) にある、制御点5個の曲線
std::shared_ptr<i_ent::RationalBSplineCurve> MakeSeparateNurbsCurve() {
    igesio::Matrix3Xd control_points(3, 5);
    control_points << 0.0, 1.0, 2.0, 3.0, 4.0,
                      5.0, 6.0, 4.5, 6.0, 5.0,
                      0.0, 0.0, 0.0, 0.0, 0.0;
    return i_ent::MakeClampedBSplineCurve(
            3, control_points, {1.0, 2.0, 0.5, 2.0, 1.0});
}

/// @brief 曲面上の標本点が描画された画素の色合いを数える
/// @param image 描画結果の画像
/// @param surface 曲面
/// @param camera 描画に用いたカメラ
/// @param samples 標本点の位置
/// @param tone 数える色合い
/// @return 画素の色合いがtoneである標本点の数
template <std::size_t N>
std::size_t CountSamplesOfTone(
        const i_test::Image& image, const i_ent::ISurface& surface,
        const i_graph::Camera& camera,
        const std::array<SamplePosition, N>& samples, const Tone tone) {
    const auto range = surface.GetParameterRange();
    std::size_t count = 0;
    for (const auto& sample : samples) {
        const double u = range[0] + (range[1] - range[0]) * sample.u_ratio;
        const double v = range[2] + (range[3] - range[2]) * sample.v_ratio;
        const auto point = surface.TryGetPointAt(u, v);
        if (!point.has_value()) continue;
        const auto screen = i_graph::WorldToScreen(
                camera, image.width, image.height, *point);
        if (!screen.has_value()) continue;

        const int x = static_cast<int>(screen->x());
        const int y = static_cast<int>(screen->y());
        if (x < 0 || y < 0 || x >= image.width || y >= image.height) continue;
        if (ClassifyTone(image.At(x, y)) == tone) ++count;
    }
    return count;
}

/// @brief エッジを描かない表示モードで、Scene全体が収まるように視点を合わせる
/// @param renderer レンダラ
void PrepareView(i_graph::EntityRenderer& renderer) {
    renderer.SetDisplayMode(i_graph::DisplayMode::kNoEdge);
    renderer.Camera().SetStandardView(i_graph::StandardView::kIso);
    renderer.FitView();
}

/// @brief コンテキストの種類ごとに、テクスチャユニットの共存を検証するフィクスチャ
class TextureUnitContextTest : public i_test::GLContextKindTest {};

/// @brief テクスチャの幅ごとに、面に表示される色を検証するフィクスチャ
class TextureWidthContextTest
        : public i_test::GLContextTest,
          public ::testing::WithParamInterface<unsigned int> {};

}  // namespace



/**
 * NURBS曲面のテクスチャ
 */

// テクスチャを貼ったNURBS曲面は、テクスチャの色で、正しい形状に描画される
TEST_P(TextureUnitContextTest, Draw_TexturedNurbsSurface) {
    const auto surface = MakeFlatNurbsSurface(0.0);
    auto setup = i_test::MakeRenderSetup(gl_);
    setup.root->AddEntity(surface);
    auto& renderer = *setup.renderer;
    renderer.SetMaterialProperty(
            surface->GetID(), MakeTexturedMaterial(MakeRedBlueTexture()));
    PrepareView(renderer);

    const auto image = i_test::Capture(renderer);

    // 色: u方向の前半は赤、後半は青になる
    EXPECT_EQ(CountSamplesOfTone(image, *surface, renderer.Camera(),
                                 kFirstHalfSamples, Tone::kRed),
              kFirstHalfSamples.size());
    EXPECT_EQ(CountSamplesOfTone(image, *surface, renderer.Camera(),
                                 kSecondHalfSamples, Tone::kBlue),
              kSecondHalfSamples.size());
    // 形状: バッファテクスチャ (ノットと制御点) が正しく参照されている
    const auto comparison = i_test::CompareMasks(
            i_test::MakeForegroundMask(image, i_test::kBackgroundRgb),
            i_test::MakeSurfaceReferenceMask(
                    *surface, renderer.Camera(), image.width, image.height),
            kShapeTolerancePx);
    EXPECT_EQ(comparison.stray_count, 0u);
    EXPECT_EQ(comparison.missing_count, 0u);
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
}

// テクスチャを貼らないNURBS曲面は、テクスチャの色にならない
TEST_P(TextureUnitContextTest, Draw_UntexturedNurbsSurface) {
    const auto surface = MakeFlatNurbsSurface(0.0);
    auto setup = i_test::MakeRenderSetup(gl_);
    setup.root->AddEntity(surface);
    auto& renderer = *setup.renderer;
    PrepareView(renderer);

    const auto image = i_test::Capture(renderer);

    EXPECT_EQ(CountSamplesOfTone(image, *surface, renderer.Camera(),
                                 kFirstHalfSamples, Tone::kRed),
              0u);
    EXPECT_EQ(CountSamplesOfTone(image, *surface, renderer.Camera(),
                                 kSecondHalfSamples, Tone::kBlue),
              0u);
}

// 描画後は、アクティブなテクスチャユニットが0番に戻っている
TEST_P(TextureUnitContextTest, Draw_RestoresActiveTextureUnit) {
    const auto surface = MakeFlatNurbsSurface(0.0);
    auto setup = i_test::MakeRenderSetup(gl_);
    setup.root->AddEntity(surface);
    setup.root->AddEntity(MakeSeparateNurbsCurve());
    auto& renderer = *setup.renderer;
    renderer.SetMaterialProperty(
            surface->GetID(), MakeTexturedMaterial(MakeRedBlueTexture()));
    PrepareView(renderer);

    i_test::Capture(renderer);

    gl::Int active_unit = 0;
    gl_->GetIntegerv(kActiveTextureName, &active_unit);
    EXPECT_EQ(static_cast<gl::Enum>(active_unit), gl::kTexture0);
}



/**
 * 他のエンティティとの共存
 */

// 一方のNURBS曲面にテクスチャを貼っても、もう一方のNURBS曲面の描画は変わらない
TEST_P(TextureUnitContextTest, Draw_TextureDoesNotAffectOtherNurbsSurface) {
    const auto textured = MakeFlatNurbsSurface(0.0);
    const auto other = MakeFlatNurbsSurface(6.0);
    auto setup = i_test::MakeRenderSetup(gl_);
    setup.root->AddEntity(textured);
    setup.root->AddEntity(other);
    auto& renderer = *setup.renderer;
    PrepareView(renderer);
    const auto before = i_test::Capture(renderer);

    renderer.SetMaterialProperty(
            textured->GetID(), MakeTexturedMaterial(MakeRedBlueTexture()));
    const auto after = i_test::Capture(renderer);

    // 色が変わった画素は、テクスチャを貼った曲面の範囲に限られる
    const auto changed = i_test::MakeDifferenceMask(before, after);
    const auto textured_region = i_test::Dilate(
            i_test::MakeSurfaceReferenceMask(
                    *textured, renderer.Camera(), after.width, after.height),
            kShapeTolerancePx);
    EXPECT_GT(changed.Count(), 0u);
    EXPECT_EQ(i_test::CountOutside(changed, textured_region), 0u);
    EXPECT_EQ(CountSamplesOfTone(after, *textured, renderer.Camera(),
                                 kFirstHalfSamples, Tone::kRed),
              kFirstHalfSamples.size());
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
}

// NURBS曲面と同じSceneにある汎用の面にも、テクスチャが正しく貼られる
// (NURBSの描画がテクスチャユニット0の状態を壊さない)
TEST_P(TextureUnitContextTest, Draw_TexturedGeneralSurfaceWithNurbsSurface) {
    const auto ruled = MakeFlatRuledSurface(0.0);
    const auto nurbs = MakeFlatNurbsSurface(6.0);
    auto setup = i_test::MakeRenderSetup(gl_);
    setup.root->AddEntity(ruled);
    setup.root->AddEntity(nurbs);
    auto& renderer = *setup.renderer;
    PrepareView(renderer);
    const auto before = i_test::Capture(renderer);

    renderer.SetMaterialProperty(
            ruled->GetID(), MakeTexturedMaterial(MakeRedTexture()));
    const auto after = i_test::Capture(renderer);

    // 汎用の面は赤くなり、NURBS曲面の範囲は変わらない
    const auto changed = i_test::MakeDifferenceMask(before, after);
    const auto ruled_region = i_test::Dilate(
            i_test::MakeSurfaceReferenceMask(
                    *ruled, renderer.Camera(), after.width, after.height),
            kShapeTolerancePx);
    EXPECT_EQ(CountSamplesOfTone(after, *ruled, renderer.Camera(),
                                 kFirstHalfSamples, Tone::kRed),
              kFirstHalfSamples.size());
    EXPECT_EQ(i_test::CountOutside(changed, ruled_region), 0u);
    // NURBS曲面の形状も保たれている
    const auto nurbs_reference = i_test::MakeSurfaceReferenceMask(
            *nurbs, renderer.Camera(), after.width, after.height);
    EXPECT_EQ(i_test::CountOutside(
                      nurbs_reference,
                      i_test::Dilate(i_test::MakeForegroundMask(
                                             after, i_test::kBackgroundRgb),
                                     kShapeTolerancePx)),
              0u);
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
}

// NURBS曲線とテクスチャ付きのNURBS曲面を同時に描画しても、どちらの形状も保たれる
// (曲線と曲面は、同じ番号のテクスチャユニットを別のバッファテクスチャに使う)
TEST_P(TextureUnitContextTest, Draw_NurbsCurveWithTexturedNurbsSurface) {
    const auto surface = MakeFlatNurbsSurface(0.0);
    const auto curve = MakeSeparateNurbsCurve();
    auto setup = i_test::MakeRenderSetup(gl_);
    setup.root->AddEntity(surface);
    setup.root->AddEntity(curve);
    auto& renderer = *setup.renderer;
    renderer.SetMaterialProperty(
            surface->GetID(), MakeTexturedMaterial(MakeRedBlueTexture()));
    PrepareView(renderer);

    const auto image = i_test::Capture(renderer);

    const auto reference = i_test::Union(
            i_test::MakeSurfaceReferenceMask(
                    *surface, renderer.Camera(), image.width, image.height),
            i_test::MakeCurveReferenceMask(
                    *curve, renderer.Camera(), image.width, image.height));
    const auto comparison = i_test::CompareMasks(
            i_test::MakeForegroundMask(image, i_test::kBackgroundRgb),
            reference, kShapeTolerancePx);
    EXPECT_GT(comparison.rendered_count, 0u);
    EXPECT_EQ(comparison.stray_count, 0u);
    EXPECT_EQ(comparison.missing_count, 0u);
    EXPECT_EQ(CountSamplesOfTone(image, *surface, renderer.Camera(),
                                 kFirstHalfSamples, Tone::kRed),
              kFirstHalfSamples.size());
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
}

INSTANTIATE_TEST_SUITE_P(
        TextureUnit, TextureUnitContextTest,
        ::testing::Values(
                // 最低バージョン (OpenGL 4.1) を要求したコンテキスト
                ContextKind::kMinimum,
                // 環境で作成できる最新バージョンのコンテキスト
                ContextKind::kLatest),
        i_test::ContextKindName());



/**
 * テクスチャの幅
 */

// RGBのテクスチャは、幅が4の倍数でなくても、左半分が赤、右半分が青に見える
TEST_P(TextureWidthContextTest, Draw_RgbTextureOfWidth) {
    if (!Acquire(ContextKind::kMinimum)) return;
    const auto surface = MakeFlatNurbsSurface(0.0);
    auto setup = i_test::MakeRenderSetup(gl_);
    setup.root->AddEntity(surface);
    auto& renderer = *setup.renderer;
    renderer.SetMaterialProperty(
            surface->GetID(),
            MakeTexturedMaterial(MakeRedBlueTextureOfWidth(GetParam())));
    PrepareView(renderer);

    const auto image = i_test::Capture(renderer);

    EXPECT_EQ(CountSamplesOfTone(image, *surface, renderer.Camera(),
                                 kFirstHalfSamples, Tone::kRed),
              kFirstHalfSamples.size());
    EXPECT_EQ(CountSamplesOfTone(image, *surface, renderer.Camera(),
                                 kSecondHalfSamples, Tone::kBlue),
              kSecondHalfSamples.size());
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
}

INSTANTIATE_TEST_SUITE_P(
        TextureWidth, TextureWidthContextTest,
        ::testing::Values(
                // 代表値: 4の倍数の幅 (1行のバイト数が4の倍数になる)
                8u,
                // 境界値: 1行のバイト数を4で割った余りが3、2、1になる幅
                13u, 14u, 15u));
