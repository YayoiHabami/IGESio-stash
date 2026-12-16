/**
 * @file tests/graphics_gl/test_nurbs_render_context.cpp
 * @brief NURBS曲線とNURBS曲面の描画結果を、CPUでの評価と突き合わせる検証
 * @author Yayoi Habami
 * @date 2026-12-15
 * @copyright 2026 Yayoi Habami
 * @note テスト対象:
 *       - `RationalBSplineCurveGraphics` / `RationalBSplineSurfaceGraphics`の、
 *         実OpenGLコンテキストでの描画 (バッファテクスチャで渡したノット、
 *         制御点、重みを、テッセレーションシェーダーが正しく評価すること)
 *       - 制御点を編集した後の再転送
 * @note 描画された画素の集合を、エンティティをCPUで評価して画面に射影した
 *       参照形状と比較する. 曲線は通過位置、曲面は画面上の輪郭を比較する.
 *       バッファテクスチャの添字や配列の並びに誤りがあると、形状が参照形状
 *       からずれるため検出できる.
 * @note 曲線と曲面は、テッセレーションの分割数 (1パッチあたり最大64) で十分に
 *       表せる、なだらかな形状に限る. 分割数が足りずに折れ線近似の誤差が
 *       出る形状は、ここでの検証対象ではない.
 * @note コンテキストを作成できない環境ではスキップする
 *       (gl_test_context.hを参照).
 * @note TODO: シェーダーは次数5までにしか対応していない (MAX_DEGREE) が、
 *       次数6以上のエンティティを描画しようとした場合の扱いは未定義のため、
 *       次数6以上は検証しない. 曲面の内部の陰影 (法線) は検証しない.
 */
#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

#include "igesio/numerics/core/matrix.h"
#include "igesio/entities/curves/rational_b_spline_curve.h"
#include "igesio/entities/surfaces/rational_b_spline_surface.h"
#include "igesio/graphics/core/camera.h"
#include "igesio/graphics/core/draw_context.h"
#include "igesio/graphics/core/gl_types.h"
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

/// @brief 曲線の位置のずれとして許容する距離 [px]
/// @note 線の太さと、テッセレーションによる折れ線近似の誤差を含む
constexpr int kCurveTolerancePx = 2;

/// @brief 曲面の輪郭のずれとして許容する距離 [px]
/// @note テッセレーションによる多面体近似の誤差を含む
constexpr int kSurfaceTolerancePx = 3;

/// @brief 曲面の描画結果と参照形状の、重なりの割合の下限
constexpr double kMinSurfaceOverlap = 0.95;

/// @brief 円弧を2次の有理Bezierで表す際の、中間の制御点の重み (cos 45°)
constexpr double kQuarterArcWeight = 0.7071067811865476;

/// @brief 検証する曲線
struct CurveCase {
    /// @brief テスト名に用いる名前
    std::string name;
    /// @brief 曲線を作成する関数
    std::shared_ptr<i_ent::RationalBSplineCurve> (*make)();
};

/// @brief 検証する曲面
struct SurfaceCase {
    /// @brief テスト名に用いる名前
    std::string name;
    /// @brief 曲面を作成する関数
    std::shared_ptr<i_ent::RationalBSplineSurface> (*make)();
};



/**
 * 曲線の作成
 */

/// @brief 3次の非有理B-Spline曲線を作成する
/// @return 制御点6個、クランプ一様ノットの、S字状の空間曲線
std::shared_ptr<i_ent::RationalBSplineCurve> MakeCubicCurve() {
    igesio::Matrix3Xd control_points(3, 6);
    control_points << 0.0, 1.0, 2.5, 4.0, 5.5, 6.0,
                      0.0, 2.0, -1.0, 2.5, 0.0, 2.0,
                      0.0, 0.5, 1.0, 1.5, 0.5, 0.0;
    return i_ent::MakeClampedBSplineCurve(3, control_points);
}

/// @brief 2次の有理B-Spline曲線を作成する
/// @return 制御点5個、重みが互いに異なる曲線. 重みを無視すると形状が変わる
std::shared_ptr<i_ent::RationalBSplineCurve> MakeRationalQuadraticCurve() {
    igesio::Matrix3Xd control_points(3, 5);
    control_points << 0.0, 1.0, 3.0, 5.0, 6.0,
                      0.0, 2.0, 2.5, 0.5, 2.0,
                      0.0, 0.0, 1.0, 0.0, 1.0;
    return i_ent::MakeClampedBSplineCurve(
            2, control_points, {1.0, 2.0, 0.5, 1.5, 3.0});
}

/// @brief 1次のB-Spline曲線 (折れ線) を作成する
/// @return 制御点5個を結ぶ折れ線. 折れ角は緩やか (約30°) とする
/// @note 次数の下限. 折れ角が緩やかなため、テッセレーションの分割点が
///       頂点と一致しなくても、ずれは1画素に満たない
std::shared_ptr<i_ent::RationalBSplineCurve> MakeLinearCurve() {
    igesio::Matrix3Xd control_points(3, 5);
    control_points << 0.0, 2.0, 4.0, 6.0, 8.0,
                      0.0, 0.5, 0.0, 0.8, 0.2,
                      0.0, 0.0, 0.3, 0.0, 0.2;
    return i_ent::MakeClampedBSplineCurve(1, control_points);
}

/// @brief 5次のBezier曲線を作成する
/// @return 制御点6個の曲線. シェーダーが対応する次数の上限
std::shared_ptr<i_ent::RationalBSplineCurve> MakeQuinticCurve() {
    igesio::Matrix3Xd control_points(3, 6);
    control_points << 0.0, 1.0, 2.0, 3.0, 4.0, 5.0,
                      0.0, 3.0, -2.0, 3.0, -1.0, 1.0,
                      0.0, 0.0, 1.0, 1.0, 0.0, 0.5;
    return i_ent::MakeBezierCurve(control_points);
}

/// @brief 制御点が200個の、3次の有理B-Spline曲線を作成する
/// @return 半径3、中心角270°のらせん状の弧に沿って制御点を並べた曲線.
///         重みは始点の1.0から終点の1.5まで一様に増える
/// @note バッファテクスチャの後方の要素まで正しく参照できることを確認する
std::shared_ptr<i_ent::RationalBSplineCurve> MakeManyControlPointCurve() {
    constexpr int kNumPoints = 200;
    igesio::Matrix3Xd control_points(3, kNumPoints);
    std::vector<double> weights(kNumPoints);
    for (int i = 0; i < kNumPoints; ++i) {
        const double ratio = static_cast<double>(i) / (kNumPoints - 1);
        const double angle = 1.5 * igesio::kPi * ratio;
        control_points.col(i) = Vector3d(
                3.0 * std::cos(angle), 3.0 * std::sin(angle), 2.0 * ratio);
        weights[i] = 1.0 + 0.5 * ratio;
    }
    return i_ent::MakeClampedBSplineCurve(3, control_points, weights);
}

/// @brief 閉じた円を表す、2次の有理B-Spline曲線を作成する
/// @return xy平面上の半径2の円 (制御点9個). 始点と終点が一致する
std::shared_ptr<i_ent::RationalBSplineCurve> MakeCircleCurve() {
    igesio::Matrix3Xd control_points(3, 9);
    control_points << 2.0, 2.0, 0.0, -2.0, -2.0, -2.0, 0.0, 2.0, 2.0,
                      0.0, 2.0, 2.0, 2.0, 0.0, -2.0, -2.0, -2.0, 0.0,
                      0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0;
    const std::vector<double> knots{
        0.0, 0.0, 0.0, 0.25, 0.25, 0.5, 0.5, 0.75, 0.75, 1.0, 1.0, 1.0};
    const double w = kQuarterArcWeight;
    const std::vector<double> weights{1.0, w, 1.0, w, 1.0, w, 1.0, w, 1.0};
    return i_ent::MakeRationalBSplineCurve(2, control_points, knots, weights);
}

/// @brief パラメータ範囲をノットの定義域の一部に制限した、3次のB-Spline曲線を作成する
/// @return 制御点7個、ノットの定義域0.0〜1.0のうち、0.2〜0.7だけを使う曲線
/// @note 描画されるのは制限された範囲だけである
std::shared_ptr<i_ent::RationalBSplineCurve> MakeSubRangeCurve() {
    igesio::Matrix3Xd control_points(3, 7);
    control_points << 0.0, 1.0, 2.0, 3.5, 5.0, 6.0, 7.0,
                      0.0, 2.5, -1.0, 3.0, -0.5, 2.5, 0.0,
                      0.0, 0.5, 1.0, 0.5, 1.5, 1.0, 0.0;
    const std::vector<double> knots{
        0.0, 0.0, 0.0, 0.0, 0.25, 0.5, 0.75, 1.0, 1.0, 1.0, 1.0};
    return i_ent::MakeRationalBSplineCurve(
            3, control_points, knots, {}, std::array<double, 2>{0.2, 0.7});
}



/**
 * 曲面の作成
 */

/// @brief 双3次のBezier曲面を作成する
/// @return 制御点4×4. 中央が盛り上がり、u方向に傾いた曲面
std::shared_ptr<i_ent::RationalBSplineSurface> MakeBicubicSurface() {
    std::vector<std::vector<Vector3d>> grid(4, std::vector<Vector3d>(4));
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            const bool is_inner = (i == 1 || i == 2) && (j == 1 || j == 2);
            grid[i][j] = Vector3d(i, j, (is_inner ? 1.5 : 0.0) + 0.2 * i);
        }
    }
    return i_ent::MakeBezierSurface(grid);
}

/// @brief 4分の1の円柱面を表す、有理Bezier曲面を作成する
/// @return 次数 (2, 1)、制御点3×2. u方向は半径2の4分の1円弧、v方向は高さ3
/// @note 重みを無視すると円弧が放物線になり、輪郭が変わる
std::shared_ptr<i_ent::RationalBSplineSurface> MakeQuarterCylinderSurface() {
    const std::vector<std::vector<Vector3d>> grid{
        {{2.0, 0.0, 0.0}, {2.0, 0.0, 3.0}},
        {{2.0, 2.0, 0.0}, {2.0, 2.0, 3.0}},
        {{0.0, 2.0, 0.0}, {0.0, 2.0, 3.0}}};
    const double w = kQuarterArcWeight;
    const std::vector<std::vector<double>> weights{
        {1.0, 1.0}, {w, w}, {1.0, 1.0}};
    return i_ent::MakeBezierSurface(grid, weights);
}

/// @brief 双1次の曲面を作成する
/// @return 制御点2×2の、わずかにねじれた四辺形. 次数の下限
std::shared_ptr<i_ent::RationalBSplineSurface> MakeBilinearSurface() {
    const std::vector<std::vector<Vector3d>> grid{
        {{0.0, 0.0, 0.0}, {0.0, 3.0, 0.5}},
        {{4.0, 0.0, 0.8}, {4.0, 3.0, 0.0}}};
    return i_ent::MakeBezierSurface(grid);
}

/// @brief 双5次のBezier曲面を作成する
/// @return 制御点6×6の、なだらかにうねる曲面. シェーダーが対応する次数の上限
std::shared_ptr<i_ent::RationalBSplineSurface> MakeBiquinticSurface() {
    std::vector<std::vector<Vector3d>> grid(6, std::vector<Vector3d>(6));
    for (int i = 0; i < 6; ++i) {
        for (int j = 0; j < 6; ++j) {
            grid[i][j] = Vector3d(
                    i, j, 1.2 * std::sin(0.9 * i) * std::cos(0.7 * j));
        }
    }
    return i_ent::MakeBezierSurface(grid);
}

/// @brief 制御点が40×40の、双3次の有理B-Spline曲面を作成する
/// @return 6×4の矩形の上に、中央が盛り上がった山形の曲面.
///         重みは格子の対角方向に1.0から1.5まで一様に増える
/// @note バッファテクスチャの後方の要素まで正しく参照できることを確認する
std::shared_ptr<i_ent::RationalBSplineSurface> MakeManyControlPointSurface() {
    constexpr int kNumPoints = 40;
    std::vector<std::vector<Vector3d>> grid(
            kNumPoints, std::vector<Vector3d>(kNumPoints));
    std::vector<std::vector<double>> weights(
            kNumPoints, std::vector<double>(kNumPoints));
    for (int i = 0; i < kNumPoints; ++i) {
        for (int j = 0; j < kNumPoints; ++j) {
            const double x = 6.0 * i / (kNumPoints - 1);
            const double y = 4.0 * j / (kNumPoints - 1);
            const double distance_squared =
                    (x - 3.0) * (x - 3.0) + (y - 2.0) * (y - 2.0);
            grid[i][j] = Vector3d(x, y, 1.5 * std::exp(-distance_squared / 4.0));
            weights[i][j] =
                    1.0 + 0.5 * (i + j) / (2.0 * (kNumPoints - 1));
        }
    }
    return i_ent::MakeClampedBSplineSurface({3, 3}, grid, weights);
}

/// @brief u方向に閉じた円柱面を表す、有理B-Spline曲面を作成する
/// @return 次数 (2, 1)、制御点9×2. 半径2、高さ3の円柱の側面
std::shared_ptr<i_ent::RationalBSplineSurface> MakeClosedCylinderSurface() {
    const std::vector<Vector3d> circle{
        {2.0, 0.0, 0.0}, {2.0, 2.0, 0.0}, {0.0, 2.0, 0.0},
        {-2.0, 2.0, 0.0}, {-2.0, 0.0, 0.0}, {-2.0, -2.0, 0.0},
        {0.0, -2.0, 0.0}, {2.0, -2.0, 0.0}, {2.0, 0.0, 0.0}};
    std::vector<std::vector<Vector3d>> grid;
    std::vector<std::vector<double>> weights;
    for (std::size_t i = 0; i < circle.size(); ++i) {
        grid.push_back({circle[i], circle[i] + Vector3d(0.0, 0.0, 3.0)});
        const double w = (i % 2 == 0) ? 1.0 : kQuarterArcWeight;
        weights.push_back({w, w});
    }
    const std::vector<double> u_knots{
        0.0, 0.0, 0.0, 0.25, 0.25, 0.5, 0.5, 0.75, 0.75, 1.0, 1.0, 1.0};
    const std::vector<double> v_knots{0.0, 0.0, 1.0, 1.0};
    return i_ent::MakeRationalBSplineSurface(
            {2, 1}, grid, u_knots, v_knots, weights);
}

/// @brief 制御点が6×3の、次数 (3, 2) の有理B-Spline曲面を作成する
/// @return u方向とv方向で制御点の数、次数、形状がすべて異なる曲面
/// @note uとvを取り違えると輪郭が変わるため、制御点の並びの誤りを検出できる
std::shared_ptr<i_ent::RationalBSplineSurface> MakeNonSquareSurface() {
    std::vector<std::vector<Vector3d>> grid(6, std::vector<Vector3d>(3));
    std::vector<std::vector<double>> weights(6, std::vector<double>(3));
    for (int i = 0; i < 6; ++i) {
        for (int j = 0; j < 3; ++j) {
            grid[i][j] = Vector3d(
                    i, 1.5 * j + 0.2 * i,
                    0.6 * std::sin(i) * (j - 1) + 0.3 * j * j);
            weights[i][j] = (j == 1) ? 1.0 + 0.3 * i : 1.0;
        }
    }
    return i_ent::MakeClampedBSplineSurface({3, 2}, grid, weights);
}

/// @brief パラメータ範囲をノットの定義域の一部に制限した、双3次のB-Spline曲面を作成する
/// @return 制御点6×6、ノットの定義域0.0〜1.0のうち、uは0.2〜0.8、
///         vは0.1〜0.6だけを使う曲面
/// @note 描画されるのは制限された範囲だけである
/// @note 範囲の端は、単精度では正確に表せない値とする. 単精度に丸めると
///       範囲の端を超える値でも、曲面が描画されることを確認するため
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



/**
 * 検証
 */

/// @brief 曲線を1つ描画し、CPUで評価した参照形状と比較する
/// @param renderer 曲線を含むSceneが設定されたレンダラ
/// @param curve 描画する曲線
/// @return 比較結果
/// @note 等角投影の向きで、曲線全体が収まるように視点を合わせてから描画する.
///       不一致がある場合は、調査用に画像を保存する
i_test::MaskComparison RenderAndCompareCurve(
        i_graph::EntityRenderer& renderer, const i_ent::ICurve& curve) {
    renderer.Camera().SetStandardView(i_graph::StandardView::kIso);
    renderer.FitView();

    const auto image = i_test::Capture(renderer);
    const auto rendered =
            i_test::MakeForegroundMask(image, i_test::kBackgroundRgb);
    const auto reference = i_test::MakeCurveReferenceMask(
            curve, renderer.Camera(), i_test::kImageWidth,
            i_test::kImageHeight);
    const auto comparison =
            i_test::CompareMasks(rendered, reference, kCurveTolerancePx);
    if (comparison.stray_count != 0 || comparison.missing_count != 0) {
        const std::string stem = i_test::CurrentTestFileStem();
        i_test::SaveImageForDiagnosis(stem + ".rendered", image);
        i_test::SaveImageForDiagnosis(
                stem + ".reference", i_test::ToImage(reference));
    }
    return comparison;
}

/// @brief 曲面を1つ描画し、CPUで評価した参照形状と比較する
/// @param renderer 曲面を含むSceneが設定されたレンダラ
/// @param surface 描画する曲面
/// @return 比較結果
/// @note 等角投影の向きで、曲面全体が収まるように視点を合わせ、エッジを
///       描かない表示モードで描画する (輪郭を太らせないため).
///       不一致がある場合は、調査用に画像を保存する
i_test::MaskComparison RenderAndCompareSurface(
        i_graph::EntityRenderer& renderer, const i_ent::ISurface& surface) {
    renderer.SetDisplayMode(i_graph::DisplayMode::kNoEdge);
    renderer.Camera().SetStandardView(i_graph::StandardView::kIso);
    renderer.FitView();

    const auto image = i_test::Capture(renderer);
    const auto rendered =
            i_test::MakeForegroundMask(image, i_test::kBackgroundRgb);
    const auto reference = i_test::MakeSurfaceReferenceMask(
            surface, renderer.Camera(), i_test::kImageWidth,
            i_test::kImageHeight);
    const auto comparison =
            i_test::CompareMasks(rendered, reference, kSurfaceTolerancePx);
    if (comparison.stray_count != 0 || comparison.missing_count != 0 ||
        comparison.intersection_over_union < kMinSurfaceOverlap) {
        const std::string stem = i_test::CurrentTestFileStem();
        i_test::SaveImageForDiagnosis(stem + ".rendered", image);
        i_test::SaveImageForDiagnosis(
                stem + ".reference", i_test::ToImage(reference));
    }
    return comparison;
}

/// @brief 曲線の比較結果が、描画と参照形状の一致を示すことを検証する
/// @param comparison 比較結果
void ExpectCurveMatches(const i_test::MaskComparison& comparison) {
    EXPECT_GT(comparison.rendered_count, 0u);
    EXPECT_GT(comparison.reference_count, 0u);
    EXPECT_EQ(comparison.stray_count, 0u);
    EXPECT_EQ(comparison.missing_count, 0u);
}

/// @brief 曲面の比較結果が、描画と参照形状の一致を示すことを検証する
/// @param comparison 比較結果
void ExpectSurfaceMatches(const i_test::MaskComparison& comparison) {
    EXPECT_GT(comparison.rendered_count, 0u);
    EXPECT_GT(comparison.reference_count, 0u);
    EXPECT_EQ(comparison.stray_count, 0u);
    EXPECT_EQ(comparison.missing_count, 0u);
    EXPECT_GE(comparison.intersection_over_union, kMinSurfaceOverlap);
}

/// @brief コンテキストの種類と形状の組をパラメータとするテストの、名前を作成する
/// @tparam Case `CurveCase`または`SurfaceCase`
/// @param info テストのパラメータ
/// @return 「コンテキストの種類_形状の名前」
template <typename Case>
std::string MakeCaseName(
        const ::testing::TestParamInfo<std::tuple<ContextKind, Case>>& info) {
    return i_test::ToString(std::get<0>(info.param)) + "_" +
           std::get<1>(info.param).name;
}

/// @brief コンテキストの種類と曲線の組ごとに、描画を検証するフィクスチャ
class NurbsCurveRenderTest
        : public i_test::GLContextTest,
          public ::testing::WithParamInterface<
                  std::tuple<ContextKind, CurveCase>> {
 protected:
    /// @brief パラメータの種類のコンテキストを作成する
    void SetUp() override { Acquire(std::get<0>(GetParam())); }
};

/// @brief コンテキストの種類と曲面の組ごとに、描画を検証するフィクスチャ
class NurbsSurfaceRenderTest
        : public i_test::GLContextTest,
          public ::testing::WithParamInterface<
                  std::tuple<ContextKind, SurfaceCase>> {
 protected:
    /// @brief パラメータの種類のコンテキストを作成する
    void SetUp() override { Acquire(std::get<0>(GetParam())); }
};

/// @brief コンテキストの種類ごとに、編集後の再描画を検証するフィクスチャ
class NurbsEditRenderTest : public i_test::GLContextKindTest {};

}  // namespace



/**
 * 曲線
 */

// 描画された曲線が、CPUで評価した曲線の位置と一致する
TEST_P(NurbsCurveRenderTest, Draw_MatchesCpuEvaluation) {
    const auto curve = std::get<1>(GetParam()).make();
    auto setup = i_test::MakeRenderSetup(gl_);
    setup.root->AddEntity(curve);

    const auto comparison = RenderAndCompareCurve(*setup.renderer, *curve);

    EXPECT_EQ(gl_->GetError(), gl::kNoError);
    ExpectCurveMatches(comparison);
}

INSTANTIATE_TEST_SUITE_P(
        NurbsCurve, NurbsCurveRenderTest,
        ::testing::Combine(
                ::testing::Values(ContextKind::kMinimum, ContextKind::kLatest),
                ::testing::Values(
                        // 代表値: 3次の非有理曲線
                        CurveCase{"Cubic", &MakeCubicCurve},
                        // 代表値: 重みが互いに異なる有理曲線
                        CurveCase{"RationalQuadratic",
                                  &MakeRationalQuadraticCurve},
                        // 境界値: 次数の下限 (折れ線)
                        CurveCase{"Linear", &MakeLinearCurve},
                        // 境界値: シェーダーが対応する次数の上限
                        CurveCase{"Quintic", &MakeQuinticCurve},
                        // 境界値: 制御点が多い (バッファテクスチャの後方)
                        CurveCase{"ManyControlPoints",
                                  &MakeManyControlPointCurve},
                        // 退化: 始点と終点が一致する閉曲線
                        CurveCase{"Circle", &MakeCircleCurve},
                        // 退化: ノットの定義域の一部だけを使う
                        CurveCase{"SubRange", &MakeSubRangeCurve})),
        &MakeCaseName<CurveCase>);



/**
 * 曲面
 */

// 描画された曲面の輪郭が、CPUで評価した曲面の輪郭と一致する
TEST_P(NurbsSurfaceRenderTest, Draw_MatchesCpuEvaluation) {
    const auto surface = std::get<1>(GetParam()).make();
    auto setup = i_test::MakeRenderSetup(gl_);
    setup.root->AddEntity(surface);

    const auto comparison =
            RenderAndCompareSurface(*setup.renderer, *surface);

    EXPECT_EQ(gl_->GetError(), gl::kNoError);
    ExpectSurfaceMatches(comparison);
}

INSTANTIATE_TEST_SUITE_P(
        NurbsSurface, NurbsSurfaceRenderTest,
        ::testing::Combine(
                ::testing::Values(ContextKind::kMinimum, ContextKind::kLatest),
                ::testing::Values(
                        // 代表値: 双3次の非有理曲面
                        SurfaceCase{"Bicubic", &MakeBicubicSurface},
                        // 代表値: 重みで円弧を表す有理曲面
                        SurfaceCase{"QuarterCylinder",
                                    &MakeQuarterCylinderSurface},
                        // 境界値: 次数の下限
                        SurfaceCase{"Bilinear", &MakeBilinearSurface},
                        // 境界値: シェーダーが対応する次数の上限
                        SurfaceCase{"Biquintic", &MakeBiquinticSurface},
                        // 境界値: 制御点が多い (バッファテクスチャの後方)
                        SurfaceCase{"ManyControlPoints",
                                    &MakeManyControlPointSurface},
                        // 退化: u方向に閉じた曲面
                        SurfaceCase{"ClosedCylinder",
                                    &MakeClosedCylinderSurface},
                        // 代表値: uとvで制御点の数と次数が異なる
                        SurfaceCase{"NonSquare", &MakeNonSquareSurface},
                        // 退化: ノットの定義域の一部だけを使う
                        SurfaceCase{"SubRange", &MakeSubRangeSurface})),
        &MakeCaseName<SurfaceCase>);



/**
 * 編集後の再描画
 */

// 曲線の制御点を動かすと、再転送されて新しい形状で描画される
TEST_P(NurbsEditRenderTest, Draw_CurveFollowsControlPointEdit) {
    const auto curve = MakeCubicCurve();
    auto setup = i_test::MakeRenderSetup(gl_);
    setup.root->AddEntity(curve);
    const auto before = RenderAndCompareCurve(*setup.renderer, *curve);

    curve->SetControlPointAt(2, Vector3d(2.5, 4.0, 3.0));
    const auto after = RenderAndCompareCurve(*setup.renderer, *curve);

    EXPECT_EQ(gl_->GetError(), gl::kNoError);
    ExpectCurveMatches(before);
    ExpectCurveMatches(after);
}

// 曲面の制御点を動かすと、再転送されて新しい形状で描画される
TEST_P(NurbsEditRenderTest, Draw_SurfaceFollowsControlPointEdit) {
    const auto surface = MakeBicubicSurface();
    auto setup = i_test::MakeRenderSetup(gl_);
    setup.root->AddEntity(surface);
    const auto before = RenderAndCompareSurface(*setup.renderer, *surface);

    surface->SetControlPointAt(0, 0, Vector3d(-2.0, -2.0, 1.0));
    const auto after = RenderAndCompareSurface(*setup.renderer, *surface);

    EXPECT_EQ(gl_->GetError(), gl::kNoError);
    ExpectSurfaceMatches(before);
    ExpectSurfaceMatches(after);
}

INSTANTIATE_TEST_SUITE_P(
        NurbsEdit, NurbsEditRenderTest,
        ::testing::Values(ContextKind::kMinimum, ContextKind::kLatest),
        i_test::ContextKindName());
