/**
 * @file tests/graphics_gl/test_line_width_context.cpp
 * @brief 線の太さが、エンティティの線の太さ番号どおりに描画されるかの検証
 * @author Yayoi Habami
 * @date 2026-12-16
 * @copyright 2026 Yayoi Habami
 * @note テスト対象: 太線化ジオメトリシェーダー (wide_line.geom) による線の描画.
 *       coreプロファイルでは`glLineWidth`による1pxを超える線幅が無効なため、
 *       線分をスクリーン空間で線幅分のクアッドに展開して太線を描く.
 *       シェーダーが働かない場合は、線幅によらず1px程度の線になる.
 * @note 線幅 [px] は、線の太さ番号×最大の線の太さ/線の太さの段階数
 *       (レンダラの既定のグローバルパラメータでは10/6) で決まる.
 *       線の太さ番号が0の場合は既定の線幅`kDefaultLineWidth`を用いる.
 * @note 描画された線の平均の太さを、前景の画素数を画面上の線分の長さで
 *       割って求める. 線の向きによらず同じ方法で測れる.
 * @note コンテキストを作成できない環境ではスキップする
 *       (gl_test_context.hを参照).
 * @note TODO: 異常系は検証しない. 負の線の太さ番号は
 *       `EntityBase::SetLineWeightNumber`で拒否され、描画まで届かないため.
 * @note TODO: 射影すると長さが0になる線分 (視線方向の線分) は検証しない.
 *       シェーダーは長さ0の線分を描かないが、射影の浮動小数点の誤差で
 *       わずかな長さが残り、数画素が描かれることがあるため.
 */
#include <gtest/gtest.h>

#include <cmath>
#include <memory>
#include <string>
#include <tuple>

#include "igesio/numerics/core/matrix.h"
#include "igesio/numerics/geometric/bounding_box.h"
#include "igesio/entities/curves/line.h"
#include "igesio/models/global_param.h"
#include "igesio/graphics/core/camera.h"
#include "igesio/graphics/core/gl_types.h"
#include "igesio/graphics/core/i_entity_graphics.h"
#include "igesio/graphics/core/ray.h"
#include "igesio/graphics/renderer.h"

#include "gl_test_context.h"
#include "image_utils.h"
#include "render_test_utils.h"

namespace {

namespace i_graph = igesio::graphics;
namespace i_ent = igesio::entities;
namespace i_mod = igesio::models;
namespace i_test = igesio::graphics::test;
namespace gl = igesio::graphics::gl;
using igesio::Vector3d;
using i_test::ContextKind;

/// @brief 線の太さの測定値と期待値の差として許容する量 [px]
/// @note 水平/垂直の線では、整数でない線幅 (既定値の約1.67px等) が
///       切り捨てまたは切り上げた画素数の帯として塗られるため、1px未満の
///       誤差を許容する. 線分の両端の画素の欠けによる誤差も含む
constexpr double kThicknessTolerancePx = 0.8;

/// @brief 線分の端点の、原点からの距離
constexpr double kHalfLength = 2.0;

/// @brief 画面上の線分の長さの下限 [px]
/// @note 平均の太さを、両端の画素の欠けに影響されずに測るために必要な長さ.
///       `FitFrontViewAroundOrigin`の視点では約140pxになる
constexpr double kMinProjectedLengthPx = 100.0;

/// @brief 検証する線の太さ
struct LineWeightCase {
    /// @brief テスト名に用いる名前
    std::string name;
    /// @brief エンティティに設定する線の太さ番号
    int line_weight_number;
    /// @brief 期待する線幅 [px]
    double expected_width_px;
};

/// @brief 検証する線分の向き
struct DirectionCase {
    /// @brief テスト名に用いる名前
    std::string name;
    /// @brief 線分の向き (xy平面内の単位ベクトル)
    /// @note 正面視では、x軸が画面の右向き、y軸が画面の上向きになる
    Vector3d direction;
};

/// @brief 既定のグローバルパラメータで、線の太さ番号から線幅を計算する
/// @param line_weight_number 線の太さ番号 (1以上)
/// @return 線幅 [px]
double LineWidthOf(const int line_weight_number) {
    return line_weight_number * i_mod::kDefaultMaxLineWeight /
           i_mod::kDefaultLineWeightGradations;
}

/// @brief 原点を中点とする線分を作成する
/// @param direction 線分の向き (単位ベクトル)
/// @param line_weight_number 線の太さ番号
/// @return 長さ`2 * kHalfLength`の線分
std::shared_ptr<i_ent::Line> MakeCenteredLine(
        const Vector3d& direction, const int line_weight_number) {
    auto line = i_ent::MakeLine(-kHalfLength * direction,
                                kHalfLength * direction);
    line->SetLineWeightNumber(line_weight_number);
    return line;
}

/// @brief どの向きの線分も収まるように、正面視で視点を合わせる
/// @param renderer レンダラ
/// @note 正面視ではxy平面が視線に垂直になるため、xy平面内の線分は
///       向きによらず同じ倍率で画面に射影される
/// @note 範囲はxy平面内の正方形とする. その外接球に余白を加えて画像に
///       収めるため、線分の端点は画像の端から離れる
void FitFrontViewAroundOrigin(i_graph::EntityRenderer& renderer) {
    const Vector3d extent(kHalfLength, kHalfLength, 0.0);
    const auto [width, height] = renderer.GetDisplaySize();
    renderer.Camera().SetStandardView(i_graph::StandardView::kFront);
    renderer.Camera().FitToBoundingBox(
            igesio::numerics::BoundingBox(-extent, extent),
            static_cast<float>(width) / static_cast<float>(height));
}

/// @brief 線分を画面に射影した長さを計算する
/// @param renderer 視点を合わせたレンダラ
/// @param start 線分の始点 (ワールド座標)
/// @param end 線分の終点 (ワールド座標)
/// @return 画面上の長さ [px]. 射影できない場合は0
double ProjectedLength(const i_graph::EntityRenderer& renderer,
                       const Vector3d& start, const Vector3d& end) {
    const auto [width, height] = renderer.GetDisplaySize();
    const auto screen_start =
            i_graph::WorldToScreen(renderer.Camera(), width, height, start);
    const auto screen_end =
            i_graph::WorldToScreen(renderer.Camera(), width, height, end);
    if (!screen_start.has_value() || !screen_end.has_value()) return 0.0;
    return std::hypot(screen_end->x() - screen_start->x(),
                      screen_end->y() - screen_start->y());
}

/// @brief テストのパラメータの組から、テストの名前を作成する
/// @param info コンテキストの種類、線の太さ、線分の向きの組
/// @return 「コンテキストの種類_線の太さの名前_向きの名前」
std::string MakeLineWidthCaseName(
        const ::testing::TestParamInfo<
                std::tuple<ContextKind, LineWeightCase, DirectionCase>>& info) {
    return i_test::ToString(std::get<0>(info.param)) + "_" +
           std::get<1>(info.param).name + "_" + std::get<2>(info.param).name;
}

/// @brief 線幅を検証するフィクスチャ
/// @note パラメータは、コンテキストの種類、線の太さ、線分の向きの組
class LineWidthRenderTest
        : public i_test::GLContextTest,
          public ::testing::WithParamInterface<
                  std::tuple<ContextKind, LineWeightCase, DirectionCase>> {
 protected:
    /// @brief パラメータの種類のコンテキストを作成する
    void SetUp() override { Acquire(std::get<0>(GetParam())); }
};

}  // namespace



// 描画された線の平均の太さが、線の太さ番号から決まる線幅と一致する
TEST_P(LineWidthRenderTest, Draw_Line_ThicknessMatchesLineWeight) {
    const auto& weight = std::get<1>(GetParam());
    const auto& direction = std::get<2>(GetParam()).direction;
    auto setup = i_test::MakeRenderSetup(gl_);
    setup.root->AddEntity(
            MakeCenteredLine(direction, weight.line_weight_number));
    auto& renderer = *setup.renderer;
    FitFrontViewAroundOrigin(renderer);

    const auto image = i_test::Capture(renderer);

    const auto foreground =
            i_test::MakeForegroundMask(image, i_test::kBackgroundRgb);
    const double length = ProjectedLength(
            renderer, -kHalfLength * direction, kHalfLength * direction);
    ASSERT_GT(length, kMinProjectedLengthPx);
    const double thickness = static_cast<double>(foreground.Count()) / length;
    if (std::abs(thickness - weight.expected_width_px) >
        kThicknessTolerancePx) {
        i_test::SaveImageForDiagnosis(
                i_test::CurrentTestFileStem() + ".rendered", image);
    }
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
    EXPECT_NEAR(thickness, weight.expected_width_px, kThicknessTolerancePx);
}

INSTANTIATE_TEST_SUITE_P(
        LineWidth, LineWidthRenderTest,
        ::testing::Combine(
                ::testing::Values(ContextKind::kMinimum, ContextKind::kLatest),
                ::testing::Values(
                        // 線の太さ番号0 (境界値): 既定の線幅 (約1.67px) を用いる
                        LineWeightCase{"Weight0", 0,
                                       i_graph::kDefaultLineWidth},
                        // 線の太さ番号3: 5px
                        LineWeightCase{"Weight3", 3, LineWidthOf(3)},
                        // 線の太さ番号6 (既定の段階数の最大): 10px
                        LineWeightCase{"Weight6", 6, LineWidthOf(6)}),
                ::testing::Values(
                        // 水平: 線幅は画像の縦方向に広がる
                        DirectionCase{"Horizontal", Vector3d(1.0, 0.0, 0.0)},
                        // 垂直: 線幅は画像の横方向に広がる. 画像の縦横比が
                        // 1でないため、縦横の換算を取り違えると水平と差が出る
                        DirectionCase{"Vertical", Vector3d(0.0, 1.0, 0.0)},
                        // 斜め45°: 線幅は縦横の両方の成分を持つ
                        DirectionCase{"Diagonal",
                                      Vector3d(1.0, 1.0, 0.0).normalized()})),
        &MakeLineWidthCaseName);
