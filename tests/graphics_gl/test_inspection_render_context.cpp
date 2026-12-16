/**
 * @file tests/graphics_gl/test_inspection_render_context.cpp
 * @brief inspection拡張の座標系群の、実OpenGLコンテキストでの描画の検証
 * @author Yayoi Habami
 * @date 2026-12-15
 * @copyright 2026 Yayoi Habami
 * @note テスト対象:
 *       - `CoordinateFrameGroupGraphics`: 拡張が登録する独自のシェーダー
 *         (点と軸) が、最低バージョン (OpenGL 4.1) と最新バージョンの両方の
 *         コンテキストでコンパイルされ、軸が指定の位置と色で描画されること
 * @note inspection拡張が有効な場合にのみビルドされる.
 * @note コンテキストを作成できない環境ではスキップする
 *       (gl_test_context.hを参照).
 * @note TODO: 点の表示径と軸の線幅を変えた場合の太さは検証しない.
 *       `InstancedEntityGraphics`は独自のシェーダーを持たず、複製元の
 *       エンティティの描画を使うため、ここでは検証しない.
 */
#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "igesio/numerics/core/matrix.h"
#include "igesio/extensions/inspection/coordinate_frame_group.h"
#include "igesio/extensions/inspection/coordinate_frame_group_graphics.h"
#include "igesio/graphics/core/camera.h"
#include "igesio/graphics/core/gl_types.h"
#include "igesio/graphics/core/ray.h"
#include "igesio/graphics/renderer.h"
#include "igesio/graphics/shader_registry.h"

#include "gl_test_context.h"
#include "image_utils.h"
#include "render_test_utils.h"

namespace {

namespace i_graph = igesio::graphics;
namespace i_test = igesio::graphics::test;
namespace inspection = igesio::extensions::inspection;
namespace gl = igesio::graphics::gl;
using igesio::Vector2d;
using igesio::Vector3d;
using i_test::ContextKind;

/// @brief 軸の位置のずれとして許容する距離 [px]
/// @note 軸の線幅と、原点に描く点の半径を含む
constexpr int kAxisTolerancePx = 3;

/// @brief ある色成分が他の成分より強いとみなす、成分の差の下限
constexpr int kDominanceMargin = 60;

/// @brief 軸の色を探す範囲 [px]
/// @note 射影した位置を中心とする、1辺が2 * kColorSearchRadius + 1画素の正方形
constexpr int kColorSearchRadius = 1;

/// @brief 検証に用いる軸の表示長 [モデル長]
constexpr double kAxisSize = 4.0;

/// @brief 2つの座標系を作成する
/// @return 原点にある既定の向きの座標系と、(10, 5, 0) にあってz軸のまわりに
///         90°回転した座標系
std::vector<inspection::CoordinateFrame> MakeFrames() {
    inspection::CoordinateFrame rotated;
    rotated.origin = Vector3d(10.0, 5.0, 0.0);
    rotated.x_axis = Vector3d(0.0, 1.0, 0.0);
    rotated.y_axis = Vector3d(-1.0, 0.0, 0.0);
    rotated.z_axis = Vector3d(0.0, 0.0, 1.0);
    return {inspection::CoordinateFrame{}, rotated};
}

/// @brief 検証に用いる表示属性を作成する
/// @return 軸の表示長を`kAxisSize`とし、色は既定 (X=赤、Y=緑、Z=青) のままの属性
inspection::CoordinateFrameStyle MakeStyle() {
    inspection::CoordinateFrameStyle style;
    style.axis_size = kAxisSize;
    return style;
}

/// @brief ワールド座標の点を画面に射影する
/// @param renderer レンダラ
/// @param point ワールド座標の点
/// @return 画面上の点 [px]. 射影できない場合はstd::nullopt
std::optional<Vector2d> Project(const i_graph::EntityRenderer& renderer,
                                const Vector3d& point) {
    const auto [width, height] = renderer.GetDisplaySize();
    const auto screen =
            i_graph::WorldToScreen(renderer.Camera(), width, height, point);
    if (!screen.has_value()) return std::nullopt;
    return Vector2d(screen->x(), screen->y());
}

/// @brief 座標系群の軸を画面に射影した、参照形状を作成する
/// @param renderer レンダラ
/// @param frames 座標系の列
/// @return 各座標系の、原点から各軸の先端までの線分を前景とするマスク
i_test::Mask MakeAxesReferenceMask(
        const i_graph::EntityRenderer& renderer,
        const std::vector<inspection::CoordinateFrame>& frames) {
    const auto [width, height] = renderer.GetDisplaySize();
    auto mask = i_test::Mask::Zeros(width, height);
    for (const auto& frame : frames) {
        const auto origin = Project(renderer, frame.origin);
        for (const auto& axis : {frame.x_axis, frame.y_axis, frame.z_axis}) {
            const auto tip = Project(renderer, frame.origin + axis * kAxisSize);
            if (origin.has_value() && tip.has_value()) {
                i_test::DrawSegment(mask, *origin, *tip);
            }
        }
    }
    return mask;
}

/// @brief 画面上の点の近くに、指定の色成分が他より強い画素があるか判定する
/// @param image 描画結果の画像
/// @param position 画面上の点 [px]
/// @param channel 強いことを期待する色成分 (0: 赤、1: 緑、2: 青)
/// @return `kColorSearchRadius`の範囲に、channelが他の2成分より
///         `kDominanceMargin`以上強い画素がある場合はtrue
bool HasDominantChannelNear(const i_test::Image& image,
                            const Vector2d& position,
                            const std::size_t channel) {
    const int center_x = static_cast<int>(position.x());
    const int center_y = static_cast<int>(position.y());
    for (int dy = -kColorSearchRadius; dy <= kColorSearchRadius; ++dy) {
        for (int dx = -kColorSearchRadius; dx <= kColorSearchRadius; ++dx) {
            const int x = center_x + dx;
            const int y = center_y + dy;
            if (x < 0 || y < 0 || x >= image.width || y >= image.height) {
                continue;
            }
            const auto color = image.At(x, y);
            bool dominant = true;
            for (std::size_t other = 0; other < 3; ++other) {
                if (other == channel) continue;
                if (color[channel] < color[other] + kDominanceMargin) {
                    dominant = false;
                }
            }
            if (dominant) return true;
        }
    }
    return false;
}

/// @brief コンテキストの種類ごとに、座標系群の描画を検証するフィクスチャ
class CoordinateFrameGroupRenderTest : public i_test::GLContextKindTest {};

}  // namespace



// 拡張が登録する独自のシェーダーは、どちらのコンテキストでもコンパイルされる
TEST_P(CoordinateFrameGroupRenderTest, Initialize_CompilesExtensionShaders) {
    inspection::RegisterCoordinateFrameGroupGraphics();
    i_graph::EntityRenderer renderer(gl_);

    ASSERT_NO_THROW(renderer.Initialize());

    for (const std::string name : {"CamFramePoint", "CamFrameLine"}) {
        const auto shader = i_graph::ShaderRegistry::Find(name);
        ASSERT_TRUE(shader.has_value()) << name;
        EXPECT_TRUE(renderer.IsShaderAvailable(*shader)) << name;
    }
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
}

// 座標系群の軸は、射影した線分の位置に描画される
TEST_P(CoordinateFrameGroupRenderTest, Draw_AxesAppearAtProjectedPositions) {
    inspection::RegisterCoordinateFrameGroupGraphics();
    const auto frames = MakeFrames();
    auto setup = i_test::MakeRenderSetup(gl_);
    setup.root->AddEntity(
            inspection::MakeCoordinateFrameGroup(frames, MakeStyle()));
    auto& renderer = *setup.renderer;
    renderer.Camera().SetStandardView(i_graph::StandardView::kIso);
    renderer.FitView();

    const auto image = i_test::Capture(renderer);

    const auto reference = MakeAxesReferenceMask(renderer, frames);
    const auto comparison = i_test::CompareMasks(
            i_test::MakeForegroundMask(image, i_test::kBackgroundRgb),
            reference, kAxisTolerancePx);
    if (comparison.stray_count != 0 || comparison.missing_count != 0) {
        const std::string stem = i_test::CurrentTestFileStem();
        i_test::SaveImageForDiagnosis(stem + ".rendered", image);
        i_test::SaveImageForDiagnosis(
                stem + ".reference", i_test::ToImage(reference));
    }
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
    EXPECT_GT(comparison.rendered_count, 0u);
    EXPECT_GT(comparison.reference_count, 0u);
    EXPECT_EQ(comparison.stray_count, 0u);
    EXPECT_EQ(comparison.missing_count, 0u);
}

// 各軸は、表示属性で指定した色 (X=赤、Y=緑、Z=青) で描画される
TEST_P(CoordinateFrameGroupRenderTest, Draw_AxesUseStyleColors) {
    inspection::RegisterCoordinateFrameGroupGraphics();
    const auto frames = MakeFrames();
    auto setup = i_test::MakeRenderSetup(gl_);
    setup.root->AddEntity(
            inspection::MakeCoordinateFrameGroup(frames, MakeStyle()));
    auto& renderer = *setup.renderer;
    renderer.Camera().SetStandardView(i_graph::StandardView::kIso);
    renderer.FitView();

    const auto image = i_test::Capture(renderer);

    // 1つ目の座標系の、各軸の中点の色を確認する
    const auto& frame = frames.front();
    const std::array<Vector3d, 3> axes = {
        frame.x_axis, frame.y_axis, frame.z_axis};
    for (std::size_t channel = 0; channel < axes.size(); ++channel) {
        const auto midpoint = Project(
                renderer, frame.origin + axes[channel] * (kAxisSize / 2.0));
        ASSERT_TRUE(midpoint.has_value());
        EXPECT_TRUE(HasDominantChannelNear(image, *midpoint, channel))
                << "axis " << channel;
    }
}

INSTANTIATE_TEST_SUITE_P(
        Inspection, CoordinateFrameGroupRenderTest,
        ::testing::Values(
                // 最低バージョン (OpenGL 4.1) を要求したコンテキスト
                ContextKind::kMinimum,
                // 環境で作成できる最新バージョンのコンテキスト
                ContextKind::kLatest),
        i_test::ContextKindName());
