/**
 * @file tests/graphics_gl/render_test_utils.cpp
 * @brief 実OpenGLコンテキストでの描画を検証するための、描画の構成と参照形状の作成
 * @author Yayoi Habami
 * @date 2026-12-15
 * @copyright 2026 Yayoi Habami
 */
#include "render_test_utils.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "igesio/common/color.h"
#include "igesio/numerics/core/matrix.h"
#include "igesio/graphics/core/ray.h"

#include "gl_test_context.h"

namespace igesio::graphics::test {

namespace {

namespace fs = std::filesystem;

/// @brief 曲線の参照形状を作成する際の、パラメータ範囲の分割数
constexpr int kCurveSamples = 1024;

/// @brief 曲面の参照形状を作成する際の、パラメータ範囲の各方向の分割数
constexpr int kSurfaceSamples = 96;

/// @brief ワールド座標の点を、画面上の点に射影する
/// @param camera 射影に用いるカメラ
/// @param width 画像の幅 [px]
/// @param height 画像の高さ [px]
/// @param point ワールド座標の点. 評価できなかった点はstd::nullopt
/// @return 画面上の点 [px]. 点が無い場合、または射影できない場合はstd::nullopt
std::optional<Vector2d> ProjectToScreen(
        const Camera& camera, const int width, const int height,
        const std::optional<Vector3d>& point) {
    if (!point.has_value()) return std::nullopt;

    const auto screen = WorldToScreen(camera, width, height, *point);
    if (!screen.has_value()) return std::nullopt;
    return Vector2d(screen->x(), screen->y());
}

}  // namespace



RenderSetup MakeRenderSetup(const std::shared_ptr<IOpenGL>& gl,
                            const int width, const int height) {
    RenderSetup setup;
    setup.root = models::MakeAssembly();
    setup.scene = std::make_unique<models::Scene>(setup.root);
    setup.renderer = std::make_unique<EntityRenderer>(gl, width, height);
    setup.renderer->Initialize();
    setup.renderer->SetScene(setup.scene.get());
    setup.renderer->SetBackgroundColor(Color::FromRGB255(
            kBackgroundRgb[0], kBackgroundRgb[1], kBackgroundRgb[2]));
    return setup;
}

Image Capture(EntityRenderer& renderer) {
    return ToImage(renderer.CaptureScreenshot());
}

Mask CaptureForegroundMask(EntityRenderer& renderer) {
    return MakeForegroundMask(Capture(renderer), kBackgroundRgb);
}

Mask MakeCurveReferenceMask(const entities::ICurve& curve,
                            const Camera& camera,
                            const int width, const int height) {
    Mask mask = Mask::Zeros(width, height);
    const auto range = curve.GetParameterRange();

    std::optional<Vector2d> previous;
    for (int i = 0; i <= kCurveSamples; ++i) {
        const double t = range[0] + (range[1] - range[0]) * i / kCurveSamples;
        const auto current = ProjectToScreen(
                camera, width, height, curve.TryGetPointAt(t));
        if (previous.has_value() && current.has_value()) {
            DrawSegment(mask, *previous, *current);
        }
        previous = current;
    }
    return mask;
}

Mask MakeSurfaceReferenceMask(const entities::ISurface& surface,
                              const Camera& camera,
                              const int width, const int height) {
    const auto range = surface.GetParameterRange();
    return MakeSurfaceRegionReferenceMask(
            surface, camera, width, height,
            [&range](const double s, const double t) {
                return Vector2d(range[0] + (range[1] - range[0]) * s,
                                range[2] + (range[3] - range[2]) * t);
            });
}

Mask MakeSurfaceRegionReferenceMask(
        const entities::ISurface& surface, const Camera& camera,
        const int width, const int height,
        const ParameterMapping& to_parameter) {
    const int n = kSurfaceSamples;

    // 格子点を画面に射影する. 格子点(i, j)の添字はi * (n + 1) + jとする
    std::vector<std::optional<Vector2d>> grid;
    grid.reserve(static_cast<std::size_t>(n + 1) * (n + 1));
    for (int i = 0; i <= n; ++i) {
        for (int j = 0; j <= n; ++j) {
            const Vector2d uv = to_parameter(
                    static_cast<double>(i) / n, static_cast<double>(j) / n);
            grid.push_back(ProjectToScreen(
                    camera, width, height,
                    surface.TryGetPointAt(uv.x(), uv.y())));
        }
    }

    // 格子の各セルを2つの三角形に分けて塗る
    Mask mask = Mask::Zeros(width, height);
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) {
            const auto& p00 = grid[static_cast<std::size_t>(i) * (n + 1) + j];
            const auto& p01 = grid[static_cast<std::size_t>(i) * (n + 1) + j + 1];
            const auto& p10 = grid[static_cast<std::size_t>(i + 1) * (n + 1) + j];
            const auto& p11 =
                    grid[static_cast<std::size_t>(i + 1) * (n + 1) + j + 1];
            if (!p00 || !p01 || !p10 || !p11) continue;

            FillTriangle(mask, *p00, *p10, *p11);
            FillTriangle(mask, *p00, *p11, *p01);
        }
    }
    return mask;
}

MaskComparison CompareMasks(const Mask& rendered, const Mask& reference,
                            const int tolerance_px) {
    MaskComparison comparison;
    comparison.rendered_count = rendered.Count();
    comparison.reference_count = reference.Count();
    comparison.stray_count =
            CountOutside(rendered, Dilate(reference, tolerance_px));
    comparison.missing_count =
            CountOutside(reference, Dilate(rendered, tolerance_px));
    comparison.intersection_over_union =
            ComputeIntersectionOverUnion(rendered, reference);
    return comparison;
}

std::string CurrentTestFileStem() {
    const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
    if (info == nullptr) return "unknown_test";

    std::string stem =
            std::string(info->test_suite_name()) + "." + info->name();
    // パラメータ化テストの名前に含まれる区切り文字を置き換える
    for (auto& c : stem) {
        if (c == '/' || c == '\\' || c == ':') c = '_';
    }
    return stem;
}

void SaveImageForDiagnosis(const std::string& name, const Image& image) {
    const std::string directory =
            ReadEnvironmentVariable("IGESIO_GL_TEST_OUTPUT_DIR");
    if (directory.empty()) return;
    if (image.width <= 0 || image.height <= 0) return;

    const fs::path path = fs::path(directory) / (name + ".ppm");
    WritePpm(path.string(), image);
}

}  // namespace igesio::graphics::test
