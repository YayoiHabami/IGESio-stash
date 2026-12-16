/**
 * @file tests/graphics_gl/test_entity_render_context.cpp
 * @brief エンティティの種類ごとの描画結果を、CPUでの評価と突き合わせる検証
 * @author Yayoi Habami
 * @date 2026-12-15
 * @copyright 2026 Yayoi Habami
 * @note テスト対象: NURBS以外のエンティティの、実OpenGLコンテキストでの描画.
 *       - 曲線: 円弧 (100)、円錐曲線 (104)、線分 (110)、折れ線 (106)、
 *         パラメトリックスプライン曲線 (112)、複合曲線 (102)
 *       - 曲面: 線織面 (118)、回転面 (120)、平行曲面 (122)、トリム面 (144)
 *       - 点 (116)
 *       - 面エッジ: 上記の曲面と、トリム面の元になるNURBS曲面 (128) の境界
 * @note 面エッジは、表示モードをkWireFrameにして描画し、曲面のパラメータ矩形の
 *       4辺 (トリム面では境界曲線) をCPUで評価した参照形状と比較する.
 *       参照形状は、描画に用いるエッジの抽出 (surface_boundary_edges.h) とは
 *       独立に、曲面を直接評価して作成する.
 * @note 円弧や楕円は専用のシェーダーで形状を計算するため、シェーダーの誤りは
 *       形状のずれとして現れる. NURBS (126/128) は
 *       test_nurbs_render_context.cppで検証する.
 * @note 描画された画素の集合を、エンティティをCPUで評価して画面に射影した
 *       参照形状と比較する (render_test_utils.hを参照).
 * @note コンテキストを作成できない環境ではスキップする
 *       (gl_test_context.hを参照).
 * @note TODO: 半直線と無限直線 (110のフォーム1、2)、点列 (106のフォーム1〜3) は、
 *       参照形状を有限の範囲で定義できないため検証しない. 点列を含むファイルの
 *       描画は、test_screenshot_context.cppで一貫性のみ確認する.
 */
#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

#include "igesio/numerics/core/matrix.h"
#include "igesio/numerics/geometric/bounding_box.h"
#include "igesio/entities/curves/circular_arc.h"
#include "igesio/entities/curves/composite_curve.h"
#include "igesio/entities/curves/conic_arc.h"
#include "igesio/entities/curves/curve_on_a_parametric_surface.h"
#include "igesio/entities/curves/line.h"
#include "igesio/entities/curves/linear_path.h"
#include "igesio/entities/curves/parametric_spline_curve.h"
#include "igesio/entities/curves/point.h"
#include "igesio/entities/entity_base.h"
#include "igesio/entities/interfaces/i_curve.h"
#include "igesio/entities/interfaces/i_surface.h"
#include "igesio/entities/surfaces/rational_b_spline_surface.h"
#include "igesio/entities/surfaces/ruled_surface.h"
#include "igesio/entities/surfaces/surface_of_revolution.h"
#include "igesio/entities/surfaces/tabulated_cylinder.h"
#include "igesio/entities/surfaces/trimmed_surface.h"
#include "igesio/graphics/core/camera.h"
#include "igesio/graphics/core/draw_context.h"
#include "igesio/graphics/core/gl_types.h"
#include "igesio/graphics/core/ray.h"
#include "igesio/graphics/renderer.h"

#include "gl_test_context.h"
#include "image_utils.h"
#include "render_test_utils.h"

namespace {

namespace i_graph = igesio::graphics;
namespace i_ent = igesio::entities;
namespace i_test = igesio::graphics::test;
namespace gl = igesio::graphics::gl;
using igesio::kPi;
using igesio::Vector2d;
using igesio::Vector3d;
using i_test::ContextKind;

/// @brief 曲線の位置のずれとして許容する距離 [px]
/// @note 線の太さと、折れ線近似の誤差を含む
constexpr int kCurveTolerancePx = 2;

/// @brief 曲面の輪郭のずれとして許容する距離 [px]
/// @note 多面体近似の誤差を含む
constexpr int kSurfaceTolerancePx = 3;

/// @brief 曲面の描画結果と参照形状の、重なりの割合の下限
constexpr double kMinSurfaceOverlap = 0.9;

/// @brief 点の位置のずれとして許容する距離 [px]
/// @note 点は数画素の大きさで描画されるため、その半径を含む
constexpr int kPointTolerancePx = 6;

/// @brief 視点を合わせる範囲を求める際の、パラメータ範囲の各方向の分割数
constexpr int kViewSamples = 32;

/// @brief 面エッジの参照形状を作成する際の、境界1本あたりの分割数
constexpr int kEdgeSamples = 256;

/// @brief 4の倍数でない画像の幅 [px]
/// @note 画素を読み出す際の行のそろえが4バイトのままでは、行末に余白が入る幅
constexpr int kUnalignedImageWidth = 322;

/// @brief トリム面の外側の境界とする、パラメータ空間の円の半径
constexpr double kTrimRadius = 0.3;

/// @brief 検証する曲線
struct CurveCase {
    /// @brief テスト名に用いる名前
    std::string name;
    /// @brief 曲線を作成する関数
    std::shared_ptr<i_ent::ICurve> (*make)();
};

/// @brief 検証する曲面
struct SurfaceCase {
    /// @brief テスト名に用いる名前
    std::string name;
    /// @brief 曲面を作成する関数
    std::shared_ptr<i_ent::ISurface> (*make)();
};



/**
 * 曲線の作成
 */

/// @brief 円弧を作成する
/// @return 原点中心、半径2、中心角30°〜240°の円弧 (専用のシェーダーで描画される)
std::shared_ptr<i_ent::ICurve> MakeArc() {
    return i_ent::MakeCircularArc(
            Vector2d(0.0, 0.0), 2.0, kPi / 6.0, 4.0 * kPi / 3.0);
}

/// @brief 閉じた円を作成する
/// @return 中心 (1, 1)、半径2の円
std::shared_ptr<i_ent::ICurve> MakeFullCircle() {
    return i_ent::MakeCircle(Vector2d(1.0, 1.0), 2.0);
}

/// @brief 閉じた楕円を作成する
/// @return 原点中心、x方向の半径3、y方向の半径1.5の楕円
///         (専用のシェーダーで描画される)
std::shared_ptr<i_ent::ICurve> MakeFullEllipse() {
    return i_ent::MakeEllipse(3.0, 1.5);
}

/// @brief 楕円弧を作成する
/// @return x方向の半径3、y方向の半径1.5の楕円の、0.3〜2.5 radの部分
std::shared_ptr<i_ent::ICurve> MakeEllipseArc() {
    return i_ent::MakeEllipticArc(3.0, 1.5, 0.3, 2.5);
}

/// @brief 放物線弧を作成する
/// @return y^2 = 2x (焦点距離0.5) の、y座標が-2.0〜2.0の部分. 頂点を含む
std::shared_ptr<i_ent::ICurve> MakeParabola() {
    return i_ent::MakeParabolicArc(0.5, -2.0, 2.0);
}

/// @brief 双曲線弧を作成する
/// @return x^2/4 - y^2 = 1 の+X側の枝の、パラメータが-1.0〜1.0 radの部分.
///         頂点 (2, 0) を含む
std::shared_ptr<i_ent::ICurve> MakeHyperbola() {
    return i_ent::MakeHyperbolicArc(2.0, 1.0, -1.0, 1.0);
}

/// @brief 線分を作成する
/// @return (0, 0, 0) から (4, 2, 1) までの線分
std::shared_ptr<i_ent::ICurve> MakeSegment() {
    return i_ent::MakeLine(Vector3d(0.0, 0.0, 0.0), Vector3d(4.0, 2.0, 1.0));
}

/// @brief 3次元の折れ線を作成する
/// @return 5つの頂点を結ぶ折れ線
std::shared_ptr<i_ent::ICurve> MakePolyline() {
    return i_ent::MakeLinearPath(std::vector<Vector3d>{
        {0.0, 0.0, 0.0}, {2.0, 1.0, 0.0}, {3.0, 3.0, 1.0},
        {5.0, 2.0, 0.0}, {6.0, 4.0, 2.0}});
}

/// @brief 3次のパラメトリックスプライン曲線を作成する
/// @return 4つの通過点と、各点での接線を指定した曲線
std::shared_ptr<i_ent::ICurve> MakeCubicSpline() {
    const std::vector<Vector3d> points{
        {0.0, 0.0, 0.0}, {2.0, 2.0, 0.5}, {4.0, 0.0, 1.0}, {6.0, 2.0, 0.0}};
    const std::vector<Vector3d> tangents{
        {2.0, 2.0, 0.0}, {2.0, 0.0, 0.5}, {2.0, 0.0, 0.0}, {2.0, 2.0, -1.0}};
    return i_ent::MakeCubicSplineCurve(points, tangents, {0.0, 1.0, 2.0, 3.0});
}

/// @brief 線分、半円、線分をつないだ複合曲線を作成する
/// @return (0, 0) から右に進み、半径1の半円で折り返して (0, 2) に戻る曲線.
///         構成要素ごとに異なるシェーダーで描画される
std::shared_ptr<i_ent::ICurve> MakeComposite() {
    return i_ent::MakeCompositeCurve({
        i_ent::MakeLine(Vector3d(0.0, 0.0, 0.0), Vector3d(2.0, 0.0, 0.0)),
        i_ent::MakeCircularArc(Vector2d(2.0, 1.0), 1.0, -kPi / 2.0, kPi / 2.0),
        i_ent::MakeLine(Vector3d(2.0, 2.0, 0.0), Vector3d(0.0, 2.0, 0.0))});
}



/**
 * 曲面の作成
 */

/// @brief 半径と高さの異なる2つの円弧を結ぶ線織面を作成する
/// @return z=0の半径2の4分の1円弧と、z=2の半径3の4分の1円弧を結ぶ面
std::shared_ptr<i_ent::ISurface> MakeRuled() {
    const auto arc1 =
            i_ent::MakeCircularArc(Vector2d(0.0, 0.0), 2.0, 0.0, kPi / 2.0, 0.0);
    const auto arc2 =
            i_ent::MakeCircularArc(Vector2d(0.0, 0.0), 3.0, 0.0, kPi / 2.0, 2.0);
    return i_ent::MakeRuledSurface(arc1, arc2);
}

/// @brief 線分をz軸のまわりに回転させた回転面を作成する
/// @return (2, 0, 0) と (1, 0, 3) を結ぶ線分を、0°〜270°回転させた円錐台の一部
std::shared_ptr<i_ent::ISurface> MakeRevolution() {
    const auto generatrix =
            i_ent::MakeLine(Vector3d(2.0, 0.0, 0.0), Vector3d(1.0, 0.0, 3.0));
    return i_ent::MakeSurfaceOfRevolution(
            Vector3d(0.0, 0.0, 0.0), Vector3d(0.0, 0.0, 1.0),
            generatrix, 0.0, 1.5 * kPi).first;
}

/// @brief 円弧を斜めに押し出した平行曲面を作成する
/// @return 半径2の半円を (0.5, 0, 3) だけ押し出した面
std::shared_ptr<i_ent::ISurface> MakeExtrusion() {
    const auto arc = i_ent::MakeCircularArc(Vector2d(0.0, 0.0), 2.0, 0.0, kPi);
    return i_ent::MakeExtrudedSurface(arc, Vector3d(0.5, 0.0, 3.0));
}

/// @brief トリム面の元になる、なだらかなNURBS曲面を作成する
/// @return x方向に4、y方向に3の広がりを持つ、制御点4×4の双3次Bezier曲面.
///         パラメータ範囲は0.0〜1.0
std::shared_ptr<i_ent::RationalBSplineSurface> MakeTrimBaseSurface() {
    std::vector<std::vector<Vector3d>> grid(4, std::vector<Vector3d>(4));
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            const bool is_inner = (i == 1 || i == 2) && (j == 1 || j == 2);
            grid[i][j] = Vector3d(4.0 * i / 3.0, j, is_inner ? 0.6 : 0.0);
        }
    }
    return i_ent::MakeBezierSurface(grid);
}

/// @brief トリム面の元になるNURBS曲面を、曲面のインタフェースとして作成する
/// @return `MakeTrimBaseSurface`と同じ曲面
/// @note `SurfaceCase`の作成関数の型に合わせるために用いる
std::shared_ptr<i_ent::ISurface> MakeTrimBase() {
    return MakeTrimBaseSurface();
}

/// @brief 単位正方形の点を、トリム面の領域 (パラメータ空間の円板) に対応付ける
/// @param s 半径方向の位置 (0.0〜1.0)
/// @param t 周方向の位置 (0.0〜1.0)
/// @return 中心 (0.5, 0.5)、半径`kTrimRadius`の円板の中の点
Vector2d MapToTrimDisk(const double s, const double t) {
    const double angle = 2.0 * kPi * t;
    return Vector2d(0.5 + kTrimRadius * s * std::cos(angle),
                    0.5 + kTrimRadius * s * std::sin(angle));
}

/// @brief トリム面と、その元になる曲面の組
struct TrimmedCase {
    /// @brief 描画するトリム面
    std::shared_ptr<i_ent::TrimmedSurface> trimmed;
    /// @brief トリム面の元になる曲面 (参照形状の評価に用いる)
    std::shared_ptr<i_ent::RationalBSplineSurface> base;
};

/// @brief NURBS曲面を、パラメータ空間の円で切り抜いたトリム面を作成する
/// @return 中心 (0.5, 0.5)、半径`kTrimRadius`の円の内側だけを残したトリム面
TrimmedCase MakeTrimmedDisk() {
    TrimmedCase result;
    result.base = MakeTrimBaseSurface();
    const auto boundary_in_parameter_space =
            i_ent::MakeCircle(Vector2d(0.5, 0.5), kTrimRadius);
    const auto boundary = i_ent::MakeCurveOnAParametricSurface(
            result.base, boundary_in_parameter_space).first;
    result.trimmed = i_ent::MakeTrimmedSurface(result.base, boundary);
    return result;
}



/**
 * 視点と検証
 */

/// @brief 指定の範囲が収まるように、等角投影の向きで視点を合わせる
/// @param renderer レンダラ
/// @param points 範囲に含める点
/// @throw std::invalid_argument pointsが空の場合
/// @note 線分のように広がりが2次元に満たないエンティティは、
///       `EntityRenderer::FitView`の対象にならないため、範囲を直接指定する
void FitViewToPoints(i_graph::EntityRenderer& renderer,
                     const std::vector<Vector3d>& points) {
    if (points.empty()) {
        throw std::invalid_argument("points must not be empty");
    }

    Vector3d lower = points.front();
    Vector3d upper = points.front();
    for (const auto& point : points) {
        lower = lower.cwiseMin(point);
        upper = upper.cwiseMax(point);
    }
    const auto [width, height] = renderer.GetDisplaySize();
    renderer.Camera().SetStandardView(i_graph::StandardView::kIso);
    renderer.Camera().FitToBoundingBox(
            igesio::numerics::BoundingBox(lower, upper),
            static_cast<float>(width) / static_cast<float>(height));
}

/// @brief 曲線全体が収まるように視点を合わせる
/// @param renderer レンダラ
/// @param curve 曲線
void FitViewToCurve(i_graph::EntityRenderer& renderer,
                    const i_ent::ICurve& curve) {
    const auto range = curve.GetParameterRange();
    std::vector<Vector3d> points;
    for (int i = 0; i <= kViewSamples; ++i) {
        const double t = range[0] + (range[1] - range[0]) * i / kViewSamples;
        if (const auto point = curve.TryGetPointAt(t)) points.push_back(*point);
    }
    FitViewToPoints(renderer, points);
}

/// @brief 曲面全体が収まるように視点を合わせる
/// @param renderer レンダラ
/// @param surface 曲面
void FitViewToSurface(i_graph::EntityRenderer& renderer,
                      const i_ent::ISurface& surface) {
    const auto range = surface.GetParameterRange();
    std::vector<Vector3d> points;
    for (int i = 0; i <= kViewSamples; ++i) {
        const double u = range[0] + (range[1] - range[0]) * i / kViewSamples;
        for (int j = 0; j <= kViewSamples; ++j) {
            const double v =
                    range[2] + (range[3] - range[2]) * j / kViewSamples;
            if (const auto point = surface.TryGetPointAt(u, v)) {
                points.push_back(*point);
            }
        }
    }
    FitViewToPoints(renderer, points);
}

/// @brief 経路上の位置 (0.0〜1.0) を、曲面のパラメータ (u, v) に対応付ける関数
using SurfacePath = std::function<Vector2d(double)>;

/// @brief 曲面上の経路をCPUで評価し、画面に射影してマスクに描く
/// @param[out] mask 描く対象のマスク
/// @param surface 曲面
/// @param camera 射影に用いるカメラ
/// @param path 経路上の位置から、曲面のパラメータへの対応
/// @note 評価または射影できない点の前後の区間は描かない
void DrawSurfacePath(i_test::Mask& mask, const i_ent::ISurface& surface,
                     const i_graph::Camera& camera, const SurfacePath& path) {
    std::optional<Vector2d> previous;
    for (int i = 0; i <= kEdgeSamples; ++i) {
        const Vector2d uv = path(static_cast<double>(i) / kEdgeSamples);
        std::optional<Vector2d> current;
        if (const auto point = surface.TryGetPointAt(uv.x(), uv.y())) {
            const auto screen = i_graph::WorldToScreen(
                    camera, mask.width, mask.height, *point);
            if (screen.has_value()) {
                current = Vector2d(screen->x(), screen->y());
            }
        }

        if (previous.has_value() && current.has_value()) {
            i_test::DrawSegment(mask, *previous, *current);
        }
        previous = current;
    }
}

/// @brief 曲面のパラメータ矩形の4辺をCPUで評価し、画面上の参照形状を作成する
/// @param surface 曲面
/// @param camera 射影に用いるカメラ
/// @param width 画像の幅 [px]
/// @param height 画像の高さ [px]
/// @return 4辺のアイソ曲線が通過する画素を前景とするマスク (幅は1画素)
i_test::Mask MakeParameterBoundaryReferenceMask(
        const i_ent::ISurface& surface, const i_graph::Camera& camera,
        const int width, const int height) {
    const auto range = surface.GetParameterRange();
    const double u_start = range[0], u_end = range[1];
    const double v_start = range[2], v_end = range[3];
    auto mask = i_test::Mask::Zeros(width, height);

    // vが一定の2辺は、uの向きに評価する
    for (const double v : {v_start, v_end}) {
        DrawSurfacePath(mask, surface, camera, [=](const double s) {
            return Vector2d(u_start + (u_end - u_start) * s, v);
        });
    }
    // uが一定の2辺は、vの向きに評価する
    for (const double u : {u_start, u_end}) {
        DrawSurfacePath(mask, surface, camera, [=](const double s) {
            return Vector2d(u, v_start + (v_end - v_start) * s);
        });
    }
    return mask;
}

/// @brief 描画結果と参照形状を比較し、不一致がある場合は調査用に画像を保存する
/// @param image 描画結果の画像
/// @param reference 参照形状のマスク
/// @param tolerance_px 位置のずれとして許容する距離 [px]
/// @return 比較結果
i_test::MaskComparison CompareWithReference(
        const i_test::Image& image, const i_test::Mask& reference,
        const int tolerance_px) {
    const auto comparison = i_test::CompareMasks(
            i_test::MakeForegroundMask(image, i_test::kBackgroundRgb),
            reference, tolerance_px);
    if (comparison.stray_count != 0 || comparison.missing_count != 0) {
        const std::string stem = i_test::CurrentTestFileStem();
        i_test::SaveImageForDiagnosis(stem + ".rendered", image);
        i_test::SaveImageForDiagnosis(
                stem + ".reference", i_test::ToImage(reference));
    }
    return comparison;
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
class CurveEntityRenderTest
        : public i_test::GLContextTest,
          public ::testing::WithParamInterface<
                  std::tuple<ContextKind, CurveCase>> {
 protected:
    /// @brief パラメータの種類のコンテキストを作成する
    void SetUp() override { Acquire(std::get<0>(GetParam())); }
};

/// @brief コンテキストの種類と曲面の組ごとに、描画を検証するフィクスチャ
class SurfaceEntityRenderTest
        : public i_test::GLContextTest,
          public ::testing::WithParamInterface<
                  std::tuple<ContextKind, SurfaceCase>> {
 protected:
    /// @brief パラメータの種類のコンテキストを作成する
    void SetUp() override { Acquire(std::get<0>(GetParam())); }
};

/// @brief コンテキストの種類と曲面の組ごとに、面エッジの描画を検証するフィクスチャ
class SurfaceEdgeRenderTest : public SurfaceEntityRenderTest {};

/// @brief コンテキストの種類ごとに、個別のエンティティの描画を検証するフィクスチャ
class EntityRenderKindTest : public i_test::GLContextKindTest {};

}  // namespace



/**
 * 曲線
 */

// 描画された曲線が、CPUで評価した曲線の位置と一致する
TEST_P(CurveEntityRenderTest, Draw_MatchesCpuEvaluation) {
    const auto curve = std::get<1>(GetParam()).make();
    auto setup = i_test::MakeRenderSetup(gl_);
    setup.root->AddEntity(std::dynamic_pointer_cast<i_ent::EntityBase>(curve));
    auto& renderer = *setup.renderer;
    FitViewToCurve(renderer, *curve);

    const auto image = i_test::Capture(renderer);

    const auto comparison = CompareWithReference(
            image,
            i_test::MakeCurveReferenceMask(
                    *curve, renderer.Camera(), image.width, image.height),
            kCurveTolerancePx);
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
    EXPECT_GT(comparison.rendered_count, 0u);
    EXPECT_EQ(comparison.stray_count, 0u);
    EXPECT_EQ(comparison.missing_count, 0u);
}

INSTANTIATE_TEST_SUITE_P(
        CurveEntity, CurveEntityRenderTest,
        ::testing::Combine(
                ::testing::Values(ContextKind::kMinimum, ContextKind::kLatest),
                ::testing::Values(
                        // 円弧 (100): 専用のテッセレーションシェーダー
                        CurveCase{"CircularArc", &MakeArc},
                        // 閉じた円 (100): 始点と終点が一致する
                        CurveCase{"Circle", &MakeFullCircle},
                        // 閉じた楕円 (104): 専用のシェーダー
                        CurveCase{"Ellipse", &MakeFullEllipse},
                        // 楕円弧 (104)
                        CurveCase{"EllipticArc", &MakeEllipseArc},
                        // 放物線弧 (104)
                        CurveCase{"ParabolicArc", &MakeParabola},
                        // 双曲線弧 (104)
                        CurveCase{"HyperbolicArc", &MakeHyperbola},
                        // 線分 (110): 広がりが1次元
                        CurveCase{"Segment", &MakeSegment},
                        // 折れ線 (106)
                        CurveCase{"LinearPath", &MakePolyline},
                        // パラメトリックスプライン曲線 (112)
                        CurveCase{"CubicSpline", &MakeCubicSpline},
                        // 複合曲線 (102): 構成要素ごとに別のシェーダー
                        CurveCase{"CompositeCurve", &MakeComposite})),
        &MakeCaseName<CurveCase>);



/**
 * 曲面
 */

// 描画された曲面の輪郭が、CPUで評価した曲面の輪郭と一致する
TEST_P(SurfaceEntityRenderTest, Draw_MatchesCpuEvaluation) {
    const auto surface = std::get<1>(GetParam()).make();
    auto setup = i_test::MakeRenderSetup(gl_);
    setup.root->AddEntity(
            std::dynamic_pointer_cast<i_ent::EntityBase>(surface));
    auto& renderer = *setup.renderer;
    renderer.SetDisplayMode(i_graph::DisplayMode::kNoEdge);
    FitViewToSurface(renderer, *surface);

    const auto image = i_test::Capture(renderer);

    const auto comparison = CompareWithReference(
            image,
            i_test::MakeSurfaceReferenceMask(
                    *surface, renderer.Camera(), image.width, image.height),
            kSurfaceTolerancePx);
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
    EXPECT_GT(comparison.rendered_count, 0u);
    EXPECT_EQ(comparison.stray_count, 0u);
    EXPECT_EQ(comparison.missing_count, 0u);
    EXPECT_GE(comparison.intersection_over_union, kMinSurfaceOverlap);
}

INSTANTIATE_TEST_SUITE_P(
        SurfaceEntity, SurfaceEntityRenderTest,
        ::testing::Combine(
                ::testing::Values(ContextKind::kMinimum, ContextKind::kLatest),
                ::testing::Values(
                        // 線織面 (118)
                        SurfaceCase{"RuledSurface", &MakeRuled},
                        // 回転面 (120)
                        SurfaceCase{"SurfaceOfRevolution", &MakeRevolution},
                        // 平行曲面 (122)
                        SurfaceCase{"TabulatedCylinder", &MakeExtrusion})),
        &MakeCaseName<SurfaceCase>);

// 幅が4の倍数でない画像でも、描画された曲面の輪郭がCPUで評価した輪郭と一致する
TEST_P(EntityRenderKindTest, Draw_UnalignedImageWidth_MatchesCpuEvaluation) {
    const auto surface = MakeRuled();
    auto setup = i_test::MakeRenderSetup(
            gl_, kUnalignedImageWidth, i_test::kImageHeight);
    setup.root->AddEntity(
            std::dynamic_pointer_cast<i_ent::EntityBase>(surface));
    auto& renderer = *setup.renderer;
    renderer.SetDisplayMode(i_graph::DisplayMode::kNoEdge);
    FitViewToSurface(renderer, *surface);

    const auto image = i_test::Capture(renderer);

    ASSERT_EQ(image.width, kUnalignedImageWidth);
    const auto comparison = CompareWithReference(
            image,
            i_test::MakeSurfaceReferenceMask(
                    *surface, renderer.Camera(), image.width, image.height),
            kSurfaceTolerancePx);
    EXPECT_GT(comparison.rendered_count, 0u);
    EXPECT_EQ(comparison.stray_count, 0u);
    EXPECT_EQ(comparison.missing_count, 0u);
    EXPECT_GE(comparison.intersection_over_union, kMinSurfaceOverlap);
}

// トリム面 (144) は、境界の内側だけが描画される
TEST_P(EntityRenderKindTest, Draw_TrimmedSurface_MatchesTrimmedRegion) {
    const auto trimmed_case = MakeTrimmedDisk();
    auto setup = i_test::MakeRenderSetup(gl_);
    setup.root->AddEntity(trimmed_case.trimmed);
    auto& renderer = *setup.renderer;
    renderer.SetDisplayMode(i_graph::DisplayMode::kNoEdge);
    FitViewToSurface(renderer, *trimmed_case.base);

    const auto image = i_test::Capture(renderer);

    // 参照形状は、元の曲面のうち境界の円の内側だけを評価して作成する
    const auto comparison = CompareWithReference(
            image,
            i_test::MakeSurfaceRegionReferenceMask(
                    *trimmed_case.base, renderer.Camera(), image.width,
                    image.height, &MapToTrimDisk),
            kSurfaceTolerancePx);
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
    EXPECT_GT(comparison.rendered_count, 0u);
    EXPECT_EQ(comparison.stray_count, 0u);
    EXPECT_EQ(comparison.missing_count, 0u);
    EXPECT_GE(comparison.intersection_over_union, kMinSurfaceOverlap);
}



/**
 * 面エッジ
 */

// kWireFrameでは、面を塗らずに、パラメータ矩形の4辺に沿って面エッジが描かれる
TEST_P(SurfaceEdgeRenderTest, Draw_WireFrame_EdgesMatchParameterBoundary) {
    const auto surface = std::get<1>(GetParam()).make();
    auto setup = i_test::MakeRenderSetup(gl_);
    setup.root->AddEntity(
            std::dynamic_pointer_cast<i_ent::EntityBase>(surface));
    auto& renderer = *setup.renderer;
    renderer.SetDisplayMode(i_graph::DisplayMode::kWireFrame);
    FitViewToSurface(renderer, *surface);

    const auto image = i_test::Capture(renderer);

    const auto comparison = CompareWithReference(
            image,
            MakeParameterBoundaryReferenceMask(
                    *surface, renderer.Camera(), image.width, image.height),
            kCurveTolerancePx);
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
    EXPECT_GT(comparison.rendered_count, 0u);
    EXPECT_EQ(comparison.stray_count, 0u);
    EXPECT_EQ(comparison.missing_count, 0u);
}

INSTANTIATE_TEST_SUITE_P(
        SurfaceEdge, SurfaceEdgeRenderTest,
        ::testing::Combine(
                ::testing::Values(ContextKind::kMinimum, ContextKind::kLatest),
                ::testing::Values(
                        // 線織面 (118)
                        SurfaceCase{"RuledSurface", &MakeRuled},
                        // 回転面 (120): 回転角が360°未満のため継ぎ目は無い
                        SurfaceCase{"SurfaceOfRevolution", &MakeRevolution},
                        // 平行曲面 (122)
                        SurfaceCase{"TabulatedCylinder", &MakeExtrusion},
                        // NURBS曲面 (128): 専用の描画クラスでエッジを描く
                        SurfaceCase{"RationalBSplineSurface", &MakeTrimBase})),
        &MakeCaseName<SurfaceCase>);

// kWireFrameのトリム面 (144) では、境界曲線に沿って面エッジが描かれる
TEST_P(EntityRenderKindTest,
       Draw_TrimmedSurfaceWireFrame_EdgesMatchTrimBoundary) {
    const auto trimmed_case = MakeTrimmedDisk();
    auto setup = i_test::MakeRenderSetup(gl_);
    setup.root->AddEntity(trimmed_case.trimmed);
    auto& renderer = *setup.renderer;
    renderer.SetDisplayMode(i_graph::DisplayMode::kWireFrame);
    FitViewToSurface(renderer, *trimmed_case.base);

    const auto image = i_test::Capture(renderer);

    // 参照形状は、元の曲面上で境界の円 (半径方向の位置1.0) を評価して作成する
    auto reference = i_test::Mask::Zeros(image.width, image.height);
    DrawSurfacePath(reference, *trimmed_case.base, renderer.Camera(),
                    [](const double t) { return MapToTrimDisk(1.0, t); });
    const auto comparison =
            CompareWithReference(image, reference, kCurveTolerancePx);
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
    EXPECT_GT(comparison.rendered_count, 0u);
    EXPECT_EQ(comparison.stray_count, 0u);
    EXPECT_EQ(comparison.missing_count, 0u);
}



/**
 * 点
 */

// 点 (116) は、射影した位置の近くにだけ描画される
TEST_P(EntityRenderKindTest, Draw_Point_AppearsAtProjectedPosition) {
    const Vector3d position(1.0, 2.0, 3.0);
    auto setup = i_test::MakeRenderSetup(gl_);
    setup.root->AddEntity(i_ent::MakePoint(position));
    auto& renderer = *setup.renderer;
    FitViewToPoints(renderer, {position - Vector3d(2.0, 2.0, 2.0),
                               position + Vector3d(2.0, 2.0, 2.0)});

    const auto image = i_test::Capture(renderer);

    const auto screen = i_graph::WorldToScreen(
            renderer.Camera(), image.width, image.height, position);
    ASSERT_TRUE(screen.has_value());
    auto reference = i_test::Mask::Zeros(image.width, image.height);
    i_test::DrawSegment(reference, Vector2d(screen->x(), screen->y()),
                        Vector2d(screen->x(), screen->y()));
    const auto comparison =
            CompareWithReference(image, reference, kPointTolerancePx);
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
    EXPECT_GT(comparison.rendered_count, 0u);
    EXPECT_EQ(comparison.stray_count, 0u);
    EXPECT_EQ(comparison.missing_count, 0u);
}

INSTANTIATE_TEST_SUITE_P(
        EntityRender, EntityRenderKindTest,
        ::testing::Values(ContextKind::kMinimum, ContextKind::kLatest),
        i_test::ContextKindName());
