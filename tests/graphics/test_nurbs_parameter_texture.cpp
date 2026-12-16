/**
 * @file tests/graphics/test_nurbs_parameter_texture.cpp
 * @brief NURBS曲線/曲面の描画クラスが、パラメータをバッファテクスチャで渡すことの検証
 * @author Yayoi Habami
 * @date 2026-12-15
 * @copyright 2026 Yayoi Habami
 * @note テスト対象:
 *       - `RationalBSplineCurveGraphics`と`RationalBSplineSurfaceGraphics`の
 *         同期 (`Synchronize`): 転送するバッファテクスチャの数、形式、内容
 *       - 描画 (`Draw`): サンプラーとテクスチャユニットの対応、描画後の
 *         テクスチャユニットの復元
 *       - テクセル数の上限を超えた場合の扱い (描画しない、途中まで作成した
 *         リソースを残さない)
 *       - 再同期と`Cleanup`でのリソースの解放
 * @note MockOpenGLの記録を、サンプラー名→ユニット→テクスチャ→バッファ→内容の
 *       順にたどり、シェーダーの各サンプラーから見える内容を検証する.
 *       GPU上で評価した形状の正しさは、実コンテキストのテスト
 *       (tests/graphics_gl) で確認する.
 * @note TODO: 同期と描画は例外を投げない (上限超過は描画しない状態になる) ため、
 *       エラーケースは無い.
 * @note TODO: シェーダーが扱える次数は5まで (`MAX_DEGREE`) であり、6次以上の
 *       エンティティを弾く処理は描画クラスに無い. 6次以上は対象外とする.
 */
#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "mock_open_gl.h"

#include "igesio/common/errors.h"
#include "igesio/numerics/core/matrix.h"
#include "igesio/entities/curves/rational_b_spline_curve.h"
#include "igesio/entities/surfaces/rational_b_spline_surface.h"
#include "igesio/models/assembly.h"
#include "igesio/models/scene.h"
#include "igesio/graphics/core/buffer_texture.h"
#include "igesio/graphics/core/draw_context.h"
#include "igesio/graphics/core/i_entity_graphics.h"
#include "igesio/graphics/factory.h"
#include "igesio/graphics/renderer.h"

namespace {

namespace i_graph = igesio::graphics;
namespace i_ent = igesio::entities;
namespace i_mod = igesio::models;
namespace gl = igesio::graphics::gl;
using igesio::Vector3d;
using i_graph::ShaderId;
using i_graph::test::MockOpenGL;

/// @brief float化した値の比較の許容誤差
constexpr float kTol = 1e-6f;
/// @brief 描画時に渡すビューポートのサイズ
constexpr std::pair<float, float> kViewport{800.0f, 600.0f};
/// @brief 描画時に渡す任意のプログラムID (モックは実プログラムを必要としない)
constexpr gl::Uint kProgram = 1u;

/// @brief 2次の有理B-Spline曲線を作成する
/// @return 制御点5個、クランプ一様ノット (8個)、重みが互いに異なる曲線.
///         必要なテクセル数は、参照点4、ノット8、制御点5
/// @note 制御点の数を参照点の数 (4) と変えてあるため、転送された配列の長さで
///       両者を区別できる
std::shared_ptr<i_ent::RationalBSplineCurve> MakeRationalCurve() {
    igesio::Matrix3Xd control_points(3, 5);
    control_points << 0.0, 1.0, 2.0, 3.0, 4.0,
                      0.0, 2.0, -1.0, 2.0, 0.0,
                      0.0, 0.0, 1.0, 0.0, 0.5;
    return i_ent::MakeClampedBSplineCurve(
            2, control_points, {1.0, 2.0, 0.5, 1.5, 3.0});
}

/// @brief 制御点が3×2 (u方向3、v方向2) の有理Bezier曲面を作成する
/// @return 次数 (2, 1)、重みが互いに異なる曲面.
///         必要なテクセル数は、参照点16、uノット6、vノット4、制御点6
/// @note 制御点の格子を非正方にしてあるため、uとvの取り違えを検出できる
std::shared_ptr<i_ent::RationalBSplineSurface> MakeNonSquareRationalSurface() {
    const std::vector<std::vector<Vector3d>> grid{
        {{0.0, 0.0, 0.0}, {0.0, 3.0, 0.5}},
        {{1.0, 0.0, 1.0}, {1.0, 3.0, 1.5}},
        {{2.0, 0.0, 0.0}, {2.0, 3.0, 0.5}}};
    const std::vector<std::vector<double>> weights{
        {1.0, 2.0}, {3.0, 4.0}, {5.0, 6.0}};
    return i_ent::MakeBezierSurface(grid, weights);
}

/// @brief 制御点が5×5の双2次B-Spline曲面を作成する
/// @return z = 0.1 * i * jのなだらかな曲面.
///         必要なテクセル数は、参照点16、uノット8、vノット8、制御点25
/// @note 最後に転送する制御点のテクセル数が最大のため、上限の設定次第で
///       「途中まで転送してから失敗する」状況を作れる
std::shared_ptr<i_ent::RationalBSplineSurface> MakeFiveByFiveSurface() {
    std::vector<std::vector<Vector3d>> grid(5, std::vector<Vector3d>(5));
    for (int i = 0; i < 5; ++i) {
        for (int j = 0; j < 5; ++j) {
            grid[i][j] = Vector3d(i, j, 0.1 * i * j);
        }
    }
    return i_ent::MakeClampedBSplineSurface({2, 2}, grid);
}

/// @brief パラメータ範囲の端が単精度で正確に表せない、双3次のB-Spline曲面を作成する
/// @return 制御点6×6、ノットの定義域0.0〜1.0のうち、uは0.2〜0.8、
///         vは0.1〜0.6だけを使う曲面
/// @note 0.8と0.6は、単精度に丸めると元の値よりわずかに大きくなる. 参照点の
///       パラメータを単精度で計算すると、範囲の端を超えて評価に失敗する
std::shared_ptr<i_ent::RationalBSplineSurface> MakeSubRangeSurface() {
    std::vector<std::vector<Vector3d>> grid(6, std::vector<Vector3d>(6));
    for (int i = 0; i < 6; ++i) {
        for (int j = 0; j < 6; ++j) {
            grid[i][j] = Vector3d(i, j, 0.15 * (i - 2) * (j - 3));
        }
    }
    const std::vector<double> knots{
        0.0, 0.0, 0.0, 0.0, 1.0 / 3.0, 2.0 / 3.0, 1.0, 1.0, 1.0, 1.0};
    return i_ent::MakeRationalBSplineSurface(
            {3, 3}, grid, knots, knots, {},
            std::array<double, 4>{0.2, 0.8, 0.1, 0.6});
}

/// @brief サンプラーから見えるバッファテクスチャの内容を取得する
/// @param mock 呼び出しを記録したモック
/// @param sampler シェーダーの`samplerBuffer`型uniformの名前
/// @return サンプラーに設定されたユニットにバインドされたテクスチャが参照する
///         バッファの内容. サンプラーが未設定の場合、または対応する
///         テクスチャやバッファが見つからない場合は空
std::vector<float> ValuesBoundToSampler(const MockOpenGL& mock,
                                        const std::string& sampler) {
    const auto unit_it = mock.last_int_by_name.find(sampler);
    if (unit_it == mock.last_int_by_name.end()) return {};
    const gl::Enum unit =
            gl::kTexture0 + static_cast<gl::Enum>(unit_it->second);

    // そのユニットに最後にバインドされたバッファテクスチャを探す
    gl::Uint texture = 0;
    for (const auto& call : mock.bind_texture_calls) {
        if (call.unit == unit && call.target == gl::kTextureBuffer &&
            call.texture != 0) {
            texture = call.texture;
        }
    }
    if (texture == 0) return {};

    // テクスチャが参照するバッファと、そのバッファに転送された内容を探す
    gl::Uint buffer = 0;
    for (const auto& call : mock.tex_buffer_calls) {
        if (call.texture == texture) buffer = call.buffer;
    }
    std::vector<float> values;
    for (const auto& upload : mock.texture_buffer_uploads) {
        if (upload.buffer == buffer) values = upload.values;
    }
    return values;
}

/// @brief サンプラーに設定されたテクスチャユニット番号を取得する
/// @param mock 呼び出しを記録したモック
/// @param sampler サンプラーの名前
/// @return ユニット番号. 未設定の場合は-1
gl::Int UnitOf(const MockOpenGL& mock, const std::string& sampler) {
    const auto it = mock.last_int_by_name.find(sampler);
    return (it == mock.last_int_by_name.end()) ? -1 : it->second;
}

/// @brief RGBA32Fの配列の1テクセルのxyzが、期待する点と一致することを検査する
/// @param values RGBA32Fの配列 (1テクセルがfloat 4つ)
/// @param texel テクセルの番号
/// @param expected 期待する点
void ExpectTexelXyz(const std::vector<float>& values, const std::size_t texel,
                    const Vector3d& expected) {
    ASSERT_GE(values.size(), (texel + 1) * 4);
    for (int k = 0; k < 3; ++k) {
        EXPECT_NEAR(values[texel * 4 + k], static_cast<float>(expected[k]),
                    kTol)
                << "texel " << texel << ", component " << k;
    }
}

/// @brief float配列が、doubleの配列をfloat化したものと一致することを検査する
/// @param values 検査するfloat配列
/// @param expected 期待する値 (double)
void ExpectFloatsEqual(const std::vector<float>& values,
                       const std::vector<double>& expected) {
    ASSERT_EQ(values.size(), expected.size());
    for (std::size_t i = 0; i < values.size(); ++i) {
        EXPECT_NEAR(values[i], static_cast<float>(expected[i]), kTol)
                << "index " << i;
    }
}

/// @brief 転送された配列のうち、指定の形式のテクスチャの数を取得する
/// @param mock 呼び出しを記録したモック
/// @param internal_format テクスチャの内部フォーマット
/// @return 該当するTexBufferの呼び出し回数
int CountTexBufferCalls(const MockOpenGL& mock,
                        const gl::Enum internal_format) {
    int count = 0;
    for (const auto& call : mock.tex_buffer_calls) {
        if (call.internal_format == internal_format) ++count;
    }
    return count;
}

/// @brief テクセル数の上限と、描画可能になるかの期待値
struct TexelLimitCase {
    /// @brief テクセル数の上限 (`IOpenGL::MaxTextureBufferSize`)
    gl::Int limit;
    /// @brief 描画可能になるか
    bool drawable;
};

/// @brief 曲線のテクセル数の上限の検証用のフィクスチャ
class NurbsCurveTexelLimitTest
        : public ::testing::TestWithParam<TexelLimitCase> {};

/// @brief 曲面のテクセル数の上限の検証用のフィクスチャ
class NurbsSurfaceTexelLimitTest
        : public ::testing::TestWithParam<TexelLimitCase> {};

}  // namespace



/**
 * 曲線 (126): 同期
 */

// 同期で、参照点、ノット、制御点の3つのバッファテクスチャを転送する
TEST(NurbsCurveTextureTest, Synchronize_UploadsParameterTextures) {
    auto mock = std::make_shared<MockOpenGL>();
    const auto graphics =
            i_graph::CreateEntityGraphics(MakeRationalCurve(), mock);
    ASSERT_NE(graphics, nullptr);

    EXPECT_TRUE(graphics->IsDrawable());
    EXPECT_EQ(mock->tex_buffer_calls.size(), 3u);
    // ノットはR32F、制御点と参照点はRGBA32F
    EXPECT_EQ(CountTexBufferCalls(*mock, gl::kR32F), 1);
    EXPECT_EQ(CountTexBufferCalls(*mock, gl::kRgba32F), 2);
    EXPECT_EQ(mock->generated_textures - mock->deleted_textures, 3);
    EXPECT_EQ(mock->generated_buffers - mock->deleted_buffers, 3);
}

// テクセル数の上限が、必要な最大のテクセル数 (ノットの8) 以上の場合のみ
// 描画可能になり、満たない場合は作成済みのリソースを残さない
TEST_P(NurbsCurveTexelLimitTest, Synchronize_TexelLimit) {
    const auto& param = GetParam();
    auto mock = std::make_shared<MockOpenGL>();
    mock->max_texture_buffer_size = param.limit;

    const auto graphics =
            i_graph::CreateEntityGraphics(MakeRationalCurve(), mock);
    ASSERT_NE(graphics, nullptr);

    EXPECT_EQ(graphics->IsDrawable(), param.drawable);
    EXPECT_EQ(mock->generated_textures - mock->deleted_textures,
              param.drawable ? 3 : 0);
    EXPECT_EQ(mock->generated_buffers - mock->deleted_buffers,
              param.drawable ? 3 : 0);
}

INSTANTIATE_TEST_SUITE_P(
        NurbsCurve, NurbsCurveTexelLimitTest,
        ::testing::Values(
                // 境界値: 上限が必要な最大のテクセル数 (8) と等しい
                TexelLimitCase{8, true},
                // 境界値: 上限が1つ足りない (参照点は転送でき、ノットで失敗する)
                TexelLimitCase{7, false},
                // 境界値: 最初に転送する参照点 (4) から失敗する
                TexelLimitCase{3, false},
                // 退化: 上限が0
                TexelLimitCase{0, false}));

// 形状を編集して再同期すると、古いテクスチャを解放して作り直す
TEST(NurbsCurveTextureTest, Synchronize_AfterEdit_ReplacesTextures) {
    auto mock = std::make_shared<MockOpenGL>();
    const auto curve = MakeRationalCurve();
    const auto graphics = i_graph::CreateEntityGraphics(curve, mock);
    ASSERT_NE(graphics, nullptr);

    const Vector3d moved(10.0, 20.0, 30.0);
    curve->SetControlPointAt(0, moved);
    ASSERT_TRUE(graphics->NeedsResync());
    graphics->Synchronize();

    EXPECT_EQ(mock->deleted_textures, 3);
    EXPECT_EQ(mock->generated_textures, 6);
    // 再同期後の描画では、編集後の制御点がサンプラーから見える
    graphics->Draw(kProgram, kViewport, i_graph::DrawContext{});
    ExpectTexelXyz(ValuesBoundToSampler(*mock, "controlPointsWithWeightsT"),
                   0, moved);
}

// Cleanupで、すべてのテクスチャとバッファを解放する
TEST(NurbsCurveTextureTest, Cleanup_ReleasesAllTextures) {
    auto mock = std::make_shared<MockOpenGL>();
    const auto graphics =
            i_graph::CreateEntityGraphics(MakeRationalCurve(), mock);
    ASSERT_NE(graphics, nullptr);

    graphics->Cleanup();

    EXPECT_FALSE(graphics->IsDrawable());
    EXPECT_EQ(mock->generated_textures, mock->deleted_textures);
    EXPECT_EQ(mock->generated_buffers, mock->deleted_buffers);
}



/**
 * 曲線 (126): 描画
 */

// ノットのサンプラーから、ノットベクトルが見える
TEST(NurbsCurveTextureTest, Draw_BindsKnotsToKnotSampler) {
    auto mock = std::make_shared<MockOpenGL>();
    const auto curve = MakeRationalCurve();
    const auto graphics = i_graph::CreateEntityGraphics(curve, mock);
    ASSERT_NE(graphics, nullptr);

    graphics->Draw(kProgram, kViewport, i_graph::DrawContext{});

    ExpectFloatsEqual(ValuesBoundToSampler(*mock, "knotsT"), curve->Knots());
}

// 制御点のサンプラーから、(x, y, z, 重み) の並びで制御点と重みが見える
TEST(NurbsCurveTextureTest, Draw_BindsControlPointsWithWeights) {
    auto mock = std::make_shared<MockOpenGL>();
    const auto curve = MakeRationalCurve();
    const auto graphics = i_graph::CreateEntityGraphics(curve, mock);
    ASSERT_NE(graphics, nullptr);

    graphics->Draw(kProgram, kViewport, i_graph::DrawContext{});

    const auto values =
            ValuesBoundToSampler(*mock, "controlPointsWithWeightsT");
    const auto count = static_cast<std::size_t>(curve->NumControlPoints());
    ASSERT_EQ(values.size(), count * 4);
    for (std::size_t i = 0; i < count; ++i) {
        ExpectTexelXyz(values, i, curve->ControlPoints().col(i));
        EXPECT_NEAR(values[i * 4 + 3],
                    static_cast<float>(curve->Weights()[i]), kTol)
                << "weight " << i;
    }
}

// 参照点のサンプラーから、曲線の始点から終点までの4点が見える
TEST(NurbsCurveTextureTest, Draw_BindsReferencePointsOnCurve) {
    auto mock = std::make_shared<MockOpenGL>();
    const auto curve = MakeRationalCurve();
    const auto graphics = i_graph::CreateEntityGraphics(curve, mock);
    ASSERT_NE(graphics, nullptr);

    graphics->Draw(kProgram, kViewport, i_graph::DrawContext{});

    const auto values = ValuesBoundToSampler(*mock, "refPoints");
    ASSERT_EQ(values.size(), 4u * 4u);
    const auto [start, end] = curve->GetParameterRange();
    const auto first = curve->TryGetDefinedPointAt(start);
    const auto last = curve->TryGetDefinedPointAt(end);
    ASSERT_TRUE(first.has_value());
    ASSERT_TRUE(last.has_value());
    ExpectTexelXyz(values, 0, *first);
    ExpectTexelXyz(values, 3, *last);
}

// 3つのサンプラーには、最初のバッファテクスチャ用ユニット以降の、
// 互いに異なるユニットを割り当てる (面のテクスチャが使うユニット0は使わない)
TEST(NurbsCurveTextureTest,
     Draw_AssignsDistinctUnitsFromFirstBufferTextureUnit) {
    auto mock = std::make_shared<MockOpenGL>();
    const auto graphics =
            i_graph::CreateEntityGraphics(MakeRationalCurve(), mock);
    ASSERT_NE(graphics, nullptr);

    graphics->Draw(kProgram, kViewport, i_graph::DrawContext{});

    const gl::Int knots = UnitOf(*mock, "knotsT");
    const gl::Int control = UnitOf(*mock, "controlPointsWithWeightsT");
    const gl::Int reference = UnitOf(*mock, "refPoints");
    EXPECT_GE(knots, i_graph::kFirstBufferTextureUnit);
    EXPECT_GE(control, i_graph::kFirstBufferTextureUnit);
    EXPECT_GE(reference, i_graph::kFirstBufferTextureUnit);
    EXPECT_NE(knots, control);
    EXPECT_NE(knots, reference);
    EXPECT_NE(control, reference);
}

// 描画後は、有効なテクスチャユニットをユニット0に戻す
TEST(NurbsCurveTextureTest, Draw_RestoresActiveTextureUnitZero) {
    auto mock = std::make_shared<MockOpenGL>();
    const auto graphics =
            i_graph::CreateEntityGraphics(MakeRationalCurve(), mock);
    ASSERT_NE(graphics, nullptr);

    graphics->Draw(kProgram, kViewport, i_graph::DrawContext{});

    ASSERT_FALSE(mock->active_texture_calls.empty());
    EXPECT_EQ(mock->active_texture_calls.back(), gl::kTexture0);
}

// 描画可能でない場合は、描画コールを発行しない
TEST(NurbsCurveTextureTest, Draw_NotDrawable_EmitsNoDrawCall) {
    auto mock = std::make_shared<MockOpenGL>();
    mock->max_texture_buffer_size = 0;
    const auto graphics =
            i_graph::CreateEntityGraphics(MakeRationalCurve(), mock);
    ASSERT_NE(graphics, nullptr);
    ASSERT_FALSE(graphics->IsDrawable());

    graphics->Draw(kProgram, kViewport, i_graph::DrawContext{});

    EXPECT_EQ(mock->draw_arrays_calls + mock->draw_elements_calls, 0);
}



/**
 * 曲面 (128): 同期
 */

// 同期で、参照点、uノット、vノット、制御点の4つのバッファテクスチャを転送する
TEST(NurbsSurfaceTextureTest, Synchronize_UploadsParameterTextures) {
    auto mock = std::make_shared<MockOpenGL>();
    const auto graphics = i_graph::CreateEntityGraphics(
            MakeNonSquareRationalSurface(), mock);
    ASSERT_NE(graphics, nullptr);

    EXPECT_TRUE(graphics->IsDrawable());
    EXPECT_EQ(mock->tex_buffer_calls.size(), 4u);
    // uノットとvノットはR32F、制御点と参照点はRGBA32F
    EXPECT_EQ(CountTexBufferCalls(*mock, gl::kR32F), 2);
    EXPECT_EQ(CountTexBufferCalls(*mock, gl::kRgba32F), 2);
    EXPECT_EQ(mock->generated_textures - mock->deleted_textures, 4);
}

// 境界値: パラメータ範囲の端が単精度で正確に表せない曲面も、描画可能になる
TEST(NurbsSurfaceTextureTest,
     Synchronize_RangeEndsNotExactInSinglePrecision) {
    auto mock = std::make_shared<MockOpenGL>();
    const auto graphics =
            i_graph::CreateEntityGraphics(MakeSubRangeSurface(), mock);
    ASSERT_NE(graphics, nullptr);

    EXPECT_TRUE(graphics->IsDrawable());
    EXPECT_EQ(mock->tex_buffer_calls.size(), 4u);
}

// テクセル数の上限が、必要な最大のテクセル数 (制御点の25) 以上の場合のみ
// 描画可能になり、満たない場合は作成済みのテクスチャを残さない
TEST_P(NurbsSurfaceTexelLimitTest, Synchronize_TexelLimit) {
    const auto& param = GetParam();
    auto mock = std::make_shared<MockOpenGL>();
    mock->max_texture_buffer_size = param.limit;

    const auto graphics =
            i_graph::CreateEntityGraphics(MakeFiveByFiveSurface(), mock);
    ASSERT_NE(graphics, nullptr);

    EXPECT_EQ(graphics->IsDrawable(), param.drawable);
    EXPECT_EQ(mock->generated_textures - mock->deleted_textures,
              param.drawable ? 4 : 0);
    // 境界エッジ用のバッファは残るため、バッファはCleanup後にまとめて検査する
    graphics->Cleanup();
    EXPECT_EQ(mock->generated_buffers, mock->deleted_buffers);
}

INSTANTIATE_TEST_SUITE_P(
        NurbsSurface, NurbsSurfaceTexelLimitTest,
        ::testing::Values(
                // 境界値: 上限が必要な最大のテクセル数 (25) と等しい
                TexelLimitCase{25, true},
                // 境界値: 上限が1つ足りない
                // (参照点、uノット、vノットは転送でき、制御点で失敗する)
                TexelLimitCase{24, false},
                // 境界値: 最初に転送する参照点 (16) から失敗する
                TexelLimitCase{15, false},
                // 退化: 上限が0
                TexelLimitCase{0, false}));

// 形状を編集して再同期すると、古いテクスチャを解放して作り直す
TEST(NurbsSurfaceTextureTest, Synchronize_AfterEdit_ReplacesTextures) {
    auto mock = std::make_shared<MockOpenGL>();
    const auto surface = MakeNonSquareRationalSurface();
    const auto graphics = i_graph::CreateEntityGraphics(surface, mock);
    ASSERT_NE(graphics, nullptr);

    const Vector3d moved(10.0, 20.0, 30.0);
    surface->SetControlPointAt(0, 0, moved);
    ASSERT_TRUE(graphics->NeedsResync());
    graphics->Synchronize();

    EXPECT_EQ(mock->deleted_textures, 4);
    EXPECT_EQ(mock->generated_textures, 8);
    graphics->Draw(kProgram, ShaderId::kRationalBSplineSurface, kViewport,
                   i_graph::DrawContext{});
    ExpectTexelXyz(ValuesBoundToSampler(*mock, "controlPointsWithWeights"), 0,
                   moved);
}

// Cleanupで、すべてのテクスチャとバッファを解放する
TEST(NurbsSurfaceTextureTest, Cleanup_ReleasesAllTextures) {
    auto mock = std::make_shared<MockOpenGL>();
    const auto graphics = i_graph::CreateEntityGraphics(
            MakeNonSquareRationalSurface(), mock);
    ASSERT_NE(graphics, nullptr);

    graphics->Cleanup();

    EXPECT_FALSE(graphics->IsDrawable());
    EXPECT_EQ(mock->generated_textures, mock->deleted_textures);
    EXPECT_EQ(mock->generated_buffers, mock->deleted_buffers);
}



/**
 * 曲面 (128): 描画
 */

// uノットとvノットのサンプラーから、それぞれの方向のノットベクトルが見える
TEST(NurbsSurfaceTextureTest, Draw_BindsKnotsToKnotSamplers) {
    auto mock = std::make_shared<MockOpenGL>();
    const auto surface = MakeNonSquareRationalSurface();
    const auto graphics = i_graph::CreateEntityGraphics(surface, mock);
    ASSERT_NE(graphics, nullptr);

    graphics->Draw(kProgram, ShaderId::kRationalBSplineSurface, kViewport,
                   i_graph::DrawContext{});

    // uノットは6個、vノットは4個で長さが異なるため、取り違えを検出できる
    ExpectFloatsEqual(ValuesBoundToSampler(*mock, "knotsU"), surface->UKnots());
    ExpectFloatsEqual(ValuesBoundToSampler(*mock, "knotsV"), surface->VKnots());
}

// 制御点のサンプラーから、番号 i * (v方向の制御点数) + j のテクセルとして
// 制御点P(i, j)と重みW(i, j)が見える
TEST(NurbsSurfaceTextureTest, Draw_BindsControlPointsInUThenVOrder) {
    auto mock = std::make_shared<MockOpenGL>();
    const auto surface = MakeNonSquareRationalSurface();
    const auto graphics = i_graph::CreateEntityGraphics(surface, mock);
    ASSERT_NE(graphics, nullptr);

    graphics->Draw(kProgram, ShaderId::kRationalBSplineSurface, kViewport,
                   i_graph::DrawContext{});

    const auto values = ValuesBoundToSampler(*mock, "controlPointsWithWeights");
    const auto [num_u, num_v] = surface->NumControlPoints();
    ASSERT_EQ(values.size(), static_cast<std::size_t>(num_u) * num_v * 4);
    for (unsigned int i = 0; i < num_u; ++i) {
        for (unsigned int j = 0; j < num_v; ++j) {
            const std::size_t texel = static_cast<std::size_t>(i) * num_v + j;
            ExpectTexelXyz(values, texel, surface->ControlPointAt(i, j));
            EXPECT_NEAR(values[texel * 4 + 3],
                        static_cast<float>(surface->WeightAt(i, j)), kTol)
                    << "weight (" << i << ", " << j << ")";
        }
    }
}

// 参照点のサンプラーから、パラメータ範囲の4隅を含む4×4の格子点が見える
TEST(NurbsSurfaceTextureTest, Draw_BindsReferencePointsOnSurface) {
    auto mock = std::make_shared<MockOpenGL>();
    const auto surface = MakeNonSquareRationalSurface();
    const auto graphics = i_graph::CreateEntityGraphics(surface, mock);
    ASSERT_NE(graphics, nullptr);

    graphics->Draw(kProgram, ShaderId::kRationalBSplineSurface, kViewport,
                   i_graph::DrawContext{});

    const auto values = ValuesBoundToSampler(*mock, "refPoints");
    ASSERT_EQ(values.size(), 16u * 4u);
    const auto range = surface->GetParameterRange();
    // 格子点 (i, j) はテクセル i * 4 + j. 4隅は (0,0)、(0,3)、(3,0)、(3,3)
    const auto corner_00 = surface->TryGetDefinedPointAt(range[0], range[2]);
    const auto corner_03 = surface->TryGetDefinedPointAt(range[0], range[3]);
    const auto corner_30 = surface->TryGetDefinedPointAt(range[1], range[2]);
    const auto corner_33 = surface->TryGetDefinedPointAt(range[1], range[3]);
    ASSERT_TRUE(corner_00 && corner_03 && corner_30 && corner_33);
    ExpectTexelXyz(values, 0, *corner_00);
    ExpectTexelXyz(values, 3, *corner_03);
    ExpectTexelXyz(values, 12, *corner_30);
    ExpectTexelXyz(values, 15, *corner_33);
}

// 境界値: 範囲を制限した曲面では、参照点の4隅が制限後の範囲の4隅になる
TEST(NurbsSurfaceTextureTest,
     Draw_SubRange_BindsReferencePointsAtRangeCorners) {
    auto mock = std::make_shared<MockOpenGL>();
    const auto surface = MakeSubRangeSurface();
    const auto graphics = i_graph::CreateEntityGraphics(surface, mock);
    ASSERT_NE(graphics, nullptr);

    graphics->Draw(kProgram, ShaderId::kRationalBSplineSurface, kViewport,
                   i_graph::DrawContext{});

    const auto values = ValuesBoundToSampler(*mock, "refPoints");
    ASSERT_EQ(values.size(), 16u * 4u);
    const auto corner_00 = surface->TryGetDefinedPointAt(0.2, 0.1);
    const auto corner_33 = surface->TryGetDefinedPointAt(0.8, 0.6);
    ASSERT_TRUE(corner_00 && corner_33);
    ExpectTexelXyz(values, 0, *corner_00);
    ExpectTexelXyz(values, 15, *corner_33);
}

// 4つのサンプラーには、最初のバッファテクスチャ用ユニット以降の、
// 互いに異なるユニットを割り当てる (面のテクスチャが使うユニット0は使わない)
TEST(NurbsSurfaceTextureTest,
     Draw_AssignsDistinctUnitsFromFirstBufferTextureUnit) {
    auto mock = std::make_shared<MockOpenGL>();
    const auto graphics = i_graph::CreateEntityGraphics(
            MakeNonSquareRationalSurface(), mock);
    ASSERT_NE(graphics, nullptr);

    graphics->Draw(kProgram, ShaderId::kRationalBSplineSurface, kViewport,
                   i_graph::DrawContext{});

    const std::vector<gl::Int> units{
        UnitOf(*mock, "knotsU"), UnitOf(*mock, "knotsV"),
        UnitOf(*mock, "controlPointsWithWeights"), UnitOf(*mock, "refPoints")};
    for (std::size_t i = 0; i < units.size(); ++i) {
        EXPECT_GE(units[i], i_graph::kFirstBufferTextureUnit) << "sampler " << i;
        for (std::size_t j = i + 1; j < units.size(); ++j) {
            EXPECT_NE(units[i], units[j]) << "samplers " << i << " and " << j;
        }
    }
}

// 描画後は、有効なテクスチャユニットをユニット0に戻す
TEST(NurbsSurfaceTextureTest, Draw_RestoresActiveTextureUnitZero) {
    auto mock = std::make_shared<MockOpenGL>();
    const auto graphics = i_graph::CreateEntityGraphics(
            MakeNonSquareRationalSurface(), mock);
    ASSERT_NE(graphics, nullptr);

    graphics->Draw(kProgram, ShaderId::kRationalBSplineSurface, kViewport,
                   i_graph::DrawContext{});

    ASSERT_FALSE(mock->active_texture_calls.empty());
    EXPECT_EQ(mock->active_texture_calls.back(), gl::kTexture0);
}



/**
 * レンダラ単位: 描画可能でない場合 (要Initialize、失敗時はskip)
 */

// バッファテクスチャを転送できなかった曲線と曲面は、どの表示モードでも
// 描画コールを発行しない (曲面は境界エッジも描画しない)
TEST(NurbsTextureRendererTest, Draw_NotDrawable_EmitsNoDrawCall) {
    auto mock = std::make_shared<MockOpenGL>();
    mock->max_texture_buffer_size = 0;
    i_graph::EntityRenderer renderer(mock);
    try {
        renderer.Initialize();
    } catch (const igesio::ImplementationError& e) {
        GTEST_SKIP() << "シェーダー初期化不可: " << e.what();
    }
    auto root = i_mod::MakeAssembly();
    root->AddEntity(MakeRationalCurve());
    root->AddEntity(MakeNonSquareRationalSurface());
    i_mod::Scene scene(root);
    renderer.SetScene(&scene);

    for (const auto mode : {i_graph::DisplayMode::kShaded,
                            i_graph::DisplayMode::kWireFrame,
                            i_graph::DisplayMode::kNoEdge}) {
        renderer.SetDisplayMode(mode);
        renderer.Draw();
        EXPECT_EQ(mock->draw_arrays_calls + mock->draw_elements_calls, 0)
                << "display mode " << static_cast<int>(mode);
    }
}
