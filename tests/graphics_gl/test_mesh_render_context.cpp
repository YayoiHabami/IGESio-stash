/**
 * @file tests/graphics_gl/test_mesh_render_context.cpp
 * @brief 三角形メッシュの面とエッジの描画結果を、CPUで射影した形状と突き合わせる検証
 * @author Yayoi Habami
 * @date 2026-12-16
 * @copyright 2026 Yayoi Habami
 * @note テスト対象: `TriangleMeshGraphics`の、実OpenGLコンテキストでの描画.
 *       - kNoEdge: 面のみを描く
 *       - kWireFrame: 全エッジのみを描く (面を塗らない)
 *       - kShaded: 面と、特徴エッジ (境界、折り目) のみを描く
 * @note 検証には、2枚の正方形を90°で突き合わせた「箱の外側の角」のメッシュを
 *       用いる (`MakeConvexCornerMesh`を参照). 特徴エッジは外周の6辺と
 *       折り目の1辺、特徴エッジでないものは各正方形の対角線の2辺である.
 * @note 参照形状は、メッシュの頂点をCPUで画面に射影して作成する
 *       (render_test_utils.hを参照).
 * @note コンテキストを作成できない環境ではスキップする
 *       (gl_test_context.hを参照).
 * @note TODO: 頂点法線を持つメッシュは検証しない. 法線の有無で異なるのは
 *       CPU側の前処理 (法線の補完) のみで、GPUへの転送と描画の経路は同じため.
 * @note TODO: 異常系は検証しない. 描画は例外を送出しないため.
 */
#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "igesio/numerics/core/matrix.h"
#include "igesio/numerics/geometric/bounding_box.h"
#include "igesio/numerics/meshes/triangle_mesh.h"
#include "igesio/entities/meshes/mesh_entity.h"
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
namespace i_num = igesio::numerics;
namespace i_test = igesio::graphics::test;
namespace gl = igesio::graphics::gl;
using igesio::Vector2d;
using igesio::Vector3d;
using i_graph::DisplayMode;

/// @brief エッジの位置のずれとして許容する距離 [px]
/// @note 線の太さを含む
constexpr int kEdgeTolerancePx = 2;

/// @brief 面の輪郭のずれとして許容する距離 [px]
/// @note 平面の三角形のため近似の誤差は無く、画素の丸めのみを含む
constexpr int kFillTolerancePx = 2;

/// @brief 面の描画結果と参照形状の、重なりの割合の下限
constexpr double kMinFillOverlap = 0.9;

/// @brief メッシュの辺 (頂点番号の組)
using MeshEdge = std::array<std::size_t, 2>;

/// @brief 「箱の外側の角」のメッシュを作成する
/// @return 次の2枚の正方形 (一辺2) を、z軸上の辺 (折り目) で突き合わせたメッシュ.
///         (1) 面A: y=0平面上の、x=-2〜0、z=0〜2の正方形
///         (2) 面B: x=0平面上の、y=-2〜0、z=0〜2の正方形
///         各正方形は対角線で2つの三角形に分け、法線は+y (面A) と+x (面B)
///         の向きとする. 頂点法線は持たない
/// @note 等角投影 (視線は(1, 1, 1)の向きから原点に向かう) では、折り目が
///       視点の側に突き出る. 面エッジは深度をずらさずに描くため、折り目が
///       へこむ向きでは、折り目のエッジが面に隠れて検証が不安定になる
/// @note 頂点番号: 0=(0, 0, 0)、1=(0, 0, 2)、2=(-2, 0, 0)、3=(-2, 0, 2)、
///       4=(0, -2, 0)、5=(0, -2, 2). 折り目は辺0-1である
i_num::TriangleMeshd MakeConvexCornerMesh() {
    i_num::TriangleMeshd mesh;
    mesh.positions.resize(3, 6);
    mesh.positions << 0.0, 0.0, -2.0, -2.0,  0.0,  0.0,
                      0.0, 0.0,  0.0,  0.0, -2.0, -2.0,
                      0.0, 2.0,  0.0,  2.0,  0.0,  2.0;
    mesh.indices = {0, 2, 3, 0, 3, 1,   // 面A (対角線は辺0-3)
                    0, 1, 5, 0, 5, 4};  // 面B (対角線は辺0-5)
    return mesh;
}

/// @brief 「箱の外側の角」のメッシュの特徴エッジを取得する
/// @return 外周の6辺と、折り目 (二面角90°) の辺0-1
std::vector<MeshEdge> FeatureEdgesOfCorner() {
    return {{0, 2}, {2, 3}, {3, 1}, {1, 5}, {5, 4}, {4, 0}, {0, 1}};
}

/// @brief 「箱の外側の角」のメッシュの、特徴エッジでない辺を取得する
/// @return 各正方形の対角線 (同一平面上の三角形の境) の辺0-3と辺0-5
std::vector<MeshEdge> DiagonalEdgesOfCorner() {
    return {{0, 3}, {0, 5}};
}

/// @brief メッシュ全体が収まるように、等角投影の向きで視点を合わせる
/// @param renderer レンダラ
/// @param mesh メッシュ
void FitIsoViewToMesh(i_graph::EntityRenderer& renderer,
                      const i_num::TriangleMeshd& mesh) {
    const Vector3d lower = mesh.positions.rowwise().minCoeff();
    const Vector3d upper = mesh.positions.rowwise().maxCoeff();
    const auto [width, height] = renderer.GetDisplaySize();
    renderer.Camera().SetStandardView(i_graph::StandardView::kIso);
    renderer.Camera().FitToBoundingBox(
            i_num::BoundingBox(lower, upper),
            static_cast<float>(width) / static_cast<float>(height));
}

/// @brief メッシュの頂点を画面に射影する
/// @param renderer 視点を合わせたレンダラ
/// @param mesh メッシュ
/// @return 頂点番号の順に並べた、画面上の点 [px]
/// @throw std::runtime_error 射影できない頂点がある場合
std::vector<Vector2d> ProjectVertices(const i_graph::EntityRenderer& renderer,
                                      const i_num::TriangleMeshd& mesh) {
    const auto [width, height] = renderer.GetDisplaySize();
    std::vector<Vector2d> screen;
    screen.reserve(mesh.VertexCount());
    for (Eigen::Index i = 0; i < mesh.positions.cols(); ++i) {
        const Vector3d position = mesh.positions.col(i);
        const auto projected = i_graph::WorldToScreen(
                renderer.Camera(), width, height, position);
        if (!projected.has_value()) {
            throw std::runtime_error("cannot project a mesh vertex");
        }
        screen.emplace_back(projected->x(), projected->y());
    }
    return screen;
}

/// @brief メッシュの辺の参照形状を作成する
/// @param screen 画面上の頂点 [px]
/// @param edges 描く辺
/// @param width 画像の幅 [px]
/// @param height 画像の高さ [px]
/// @return 辺が通過する画素を前景とするマスク (幅は1画素)
i_test::Mask MakeEdgeReferenceMask(const std::vector<Vector2d>& screen,
                                   const std::vector<MeshEdge>& edges,
                                   const int width, const int height) {
    auto mask = i_test::Mask::Zeros(width, height);
    for (const auto& [start, end] : edges) {
        i_test::DrawSegment(mask, screen[start], screen[end]);
    }
    return mask;
}

/// @brief メッシュの面の参照形状を作成する
/// @param screen 画面上の頂点 [px]
/// @param indices 三角形の頂点番号 (3つで1つの三角形)
/// @param width 画像の幅 [px]
/// @param height 画像の高さ [px]
/// @return 三角形が覆う画素を前景とするマスク
i_test::Mask MakeFillReferenceMask(const std::vector<Vector2d>& screen,
                                   const std::vector<std::uint32_t>& indices,
                                   const int width, const int height) {
    auto mask = i_test::Mask::Zeros(width, height);
    for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
        i_test::FillTriangle(mask, screen[indices[i]], screen[indices[i + 1]],
                             screen[indices[i + 2]]);
    }
    return mask;
}

/// @brief 描画結果のマスクと参照形状を比較し、不一致がある場合は調査用に画像を保存する
/// @param rendered 描画された画素のマスク
/// @param reference 参照形状のマスク
/// @param tolerance_px 位置のずれとして許容する距離 [px]
/// @return 比較結果
i_test::MaskComparison CompareWithReference(
        const i_test::Mask& rendered, const i_test::Mask& reference,
        const int tolerance_px) {
    const auto comparison =
            i_test::CompareMasks(rendered, reference, tolerance_px);
    if (comparison.stray_count != 0 || comparison.missing_count != 0) {
        const std::string stem = i_test::CurrentTestFileStem();
        i_test::SaveImageForDiagnosis(
                stem + ".rendered", i_test::ToImage(rendered));
        i_test::SaveImageForDiagnosis(
                stem + ".reference", i_test::ToImage(reference));
    }
    return comparison;
}

/// @brief 「箱の外側の角」のメッシュを、視点を合わせたレンダラで描画する構成
struct CornerSetup {
    /// @brief 描画の構成
    i_test::RenderSetup render;
    /// @brief 描画するメッシュ (参照形状の作成に用いる)
    i_num::TriangleMeshd mesh;
    /// @brief 画面上の頂点 [px]
    std::vector<Vector2d> screen;
};

/// @brief 「箱の外側の角」のメッシュを追加し、視点を合わせた描画の構成を作成する
/// @param gl 実コンテキストに対するバックエンド
/// @return 描画の構成
/// @throw std::runtime_error 射影できない頂点がある場合
CornerSetup MakeCornerSetup(const std::shared_ptr<i_graph::IOpenGL>& gl) {
    CornerSetup setup{i_test::MakeRenderSetup(gl), MakeConvexCornerMesh(), {}};
    setup.render.root->AddEntity(
            std::make_shared<i_ent::MeshEntity>(setup.mesh));
    FitIsoViewToMesh(*setup.render.renderer, setup.mesh);
    setup.screen = ProjectVertices(*setup.render.renderer, setup.mesh);
    return setup;
}

/// @brief コンテキストの種類ごとに、メッシュの描画を検証するフィクスチャ
class MeshRenderTest : public i_test::GLContextKindTest {};

}  // namespace



// kNoEdgeでは、面の輪郭が三角形を射影した形状と一致する
TEST_P(MeshRenderTest, Draw_NoEdge_FillMatchesTriangles) {
    auto setup = MakeCornerSetup(gl_);
    auto& renderer = *setup.render.renderer;
    renderer.SetDisplayMode(DisplayMode::kNoEdge);

    const auto rendered = i_test::CaptureForegroundMask(renderer);

    const auto comparison = CompareWithReference(
            rendered,
            MakeFillReferenceMask(setup.screen, setup.mesh.indices,
                                  rendered.width, rendered.height),
            kFillTolerancePx);
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
    EXPECT_GT(comparison.rendered_count, 0u);
    EXPECT_EQ(comparison.stray_count, 0u);
    EXPECT_EQ(comparison.missing_count, 0u);
    EXPECT_GE(comparison.intersection_over_union, kMinFillOverlap);
}

// kWireFrameでは、対角線を含む全エッジが描かれ、面は塗られない
TEST_P(MeshRenderTest, Draw_WireFrame_AllEdgesWithoutFill) {
    auto setup = MakeCornerSetup(gl_);
    auto& renderer = *setup.render.renderer;
    renderer.SetDisplayMode(DisplayMode::kWireFrame);

    const auto rendered = i_test::CaptureForegroundMask(renderer);

    const int width = rendered.width, height = rendered.height;
    const auto reference = i_test::Union(
            MakeEdgeReferenceMask(
                    setup.screen, FeatureEdgesOfCorner(), width, height),
            MakeEdgeReferenceMask(
                    setup.screen, DiagonalEdgesOfCorner(), width, height));
    const auto comparison =
            CompareWithReference(rendered, reference, kEdgeTolerancePx);
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
    EXPECT_GT(comparison.rendered_count, 0u);
    EXPECT_EQ(comparison.stray_count, 0u);
    EXPECT_EQ(comparison.missing_count, 0u);
}

// kShadedでは、面に重ねて特徴エッジのみが描かれ、対角線は描かれない
TEST_P(MeshRenderTest, Draw_Shaded_EdgesAreFeatureEdgesOnly) {
    auto setup = MakeCornerSetup(gl_);
    auto& renderer = *setup.render.renderer;

    // kNoEdgeとの差分を、kShadedで追加されたエッジの画素とみなす
    renderer.SetDisplayMode(DisplayMode::kShaded);
    const auto shaded = i_test::Capture(renderer);
    renderer.SetDisplayMode(DisplayMode::kNoEdge);
    const auto no_edge = i_test::Capture(renderer);
    const auto edges = i_test::MakeDifferenceMask(shaded, no_edge);

    const auto comparison = CompareWithReference(
            edges,
            MakeEdgeReferenceMask(setup.screen, FeatureEdgesOfCorner(),
                                  edges.width, edges.height),
            kEdgeTolerancePx);
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
    EXPECT_GT(comparison.rendered_count, 0u);
    EXPECT_EQ(comparison.stray_count, 0u);
    EXPECT_EQ(comparison.missing_count, 0u);
}

INSTANTIATE_TEST_SUITE_P(
        MeshRender, MeshRenderTest,
        ::testing::Values(i_test::ContextKind::kMinimum,
                          i_test::ContextKind::kLatest),
        i_test::ContextKindName());
