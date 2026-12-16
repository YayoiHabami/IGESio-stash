/**
 * @file tests/graphics_gl/test_screenshot_context.cpp
 * @brief IGESファイルを読み込んで描画した、スクリーンショットの一貫性の検証
 * @author Yayoi Habami
 * @date 2026-12-15
 * @copyright 2026 Yayoi Habami
 * @note テスト対象:
 *       - `EntityRenderer::CaptureScreenshot`: 同じ状態で取得した画像が一致する
 *         こと、視点や表示モードの変更履歴に依存しないこと、読み込み直しても
 *         一致すること、視点や表示モードを変えると画像が変わること
 *       - 画像の大きさが表示サイズに従うこと (幅が4の倍数でない場合を含む) と、
 *         大きさが0の場合の扱い
 *       - 呼び出し前にバインドされていたフレームバッファと、画素を読み出す
 *         際の行のそろえの復元
 *       - 最低バージョン (OpenGL 4.1) のコンテキストと、最新バージョンの
 *         コンテキストで、描画結果がほぼ一致すること
 * @note 期待する画像をファイルとして保持せず、同じ実行の中で取得した画像
 *       同士を比較する. ドライバごとのラスタライズの差に影響されないため.
 *       形状そのものの正しさは、test_nurbs_render_context.cppと
 *       test_entity_render_context.cppで検証する.
 * @note コンテキストを作成できない環境ではスキップする
 *       (gl_test_context.hを参照).
 * @note TODO: `CaptureScreenshot`は例外を投げないため、エラーケースは無い.
 */
#include <gtest/gtest.h>

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <tuple>

#include "igesio/models/iges_data.h"
#include "igesio/reader.h"
#include "igesio/graphics/core/camera.h"
#include "igesio/graphics/core/draw_context.h"
#include "igesio/graphics/core/gl_types.h"
#include "igesio/graphics/renderer.h"

#include "gl_test_context.h"
#include "image_utils.h"
#include "render_test_utils.h"

namespace {

namespace fs = std::filesystem;
namespace i_graph = igesio::graphics;
namespace i_test = igesio::graphics::test;
namespace gl = igesio::graphics::gl;
using i_graph::DisplayMode;
using i_graph::StandardView;
using i_test::ContextKind;

/// @brief コンテキストの種類が異なる場合に、同じ色とみなす色成分の差の上限
constexpr int kCrossContextChannelTolerance = 2;

/// @brief コンテキストの種類が異なる場合に許容する、色が異なる画素の割合
constexpr double kCrossContextMaxDifferentRatio = 0.001;

/// @brief 取得の前に呼び出し側が設定しておく、画素を読み出す際の行のそろえ
/// @note OpenGLの既定値 (4) とも、取得の間に使われる値 (1) とも異なる値とする
constexpr gl::Int kCallerPackAlignment = 2;

/// @brief 描画するIGESファイル
struct SceneFile {
    /// @brief テスト名に用いる名前
    std::string name;
    /// @brief リポジトリのルートからの相対パス
    std::string relative_path;
};

/// @brief 丸みのある立方体のIGESファイル
/// @return トリム面 (144)、NURBS曲面 (128)、回転面 (120)、NURBS曲線 (126)、
///         円弧 (100)、線分 (110)、複合曲線 (102) を含むファイル
SceneFile RoundedCubeFile() {
    return {"RoundedCube", "tests/test_data/single_rounded_cube.iges"};
}

/// @brief 曲線だけを含むIGESファイル
/// @return 円弧 (100)、楕円 (104)、点列 (106)、線分 (110)、NURBS曲線 (126)、
///         複合曲線 (102) を含むファイル
SceneFile SampleCurvesFile() {
    return {"SampleCurves", "examples/data/sample_curves.igs"};
}

/// @brief IGESファイルの絶対パスを取得する
/// @param file 描画するIGESファイル
/// @return このソースファイルの位置を基準に求めたパス
std::string ResolvePath(const SceneFile& file) {
    const fs::path repository_root =
            fs::path(__FILE__).parent_path().parent_path().parent_path();
    return (repository_root / file.relative_path).string();
}

/// @brief IGESファイルを読み込んだSceneと、それを描画するレンダラの構成
struct LoadedScene {
    /// @brief 読み込んだIGESデータ
    igesio::models::IgesData data;
    /// @brief Sceneとレンダラ. `data`より先に破棄される
    i_test::RenderSetup setup;
};

/// @brief IGESファイルを読み込み、描画できる状態にする
/// @param gl 実コンテキストに対するバックエンド
/// @param file 描画するIGESファイル
/// @param width 描画する画像の幅 [px]
/// @param height 描画する画像の高さ [px]
/// @return 読み込んだSceneとレンダラ
/// @throw igesio::FileOpenError ファイルを開けなかった場合
std::unique_ptr<LoadedScene> LoadScene(
        const std::shared_ptr<i_graph::IOpenGL>& gl, const SceneFile& file,
        const int width = i_test::kImageWidth,
        const int height = i_test::kImageHeight) {
    auto scene = std::make_unique<LoadedScene>();
    scene->data = igesio::ReadIges(ResolvePath(file));
    scene->setup = i_test::MakeRenderSetup(gl, width, height);
    scene->setup.root->AddChildAssembly(scene->data.RootPtr());
    return scene;
}

/// @brief 視点と表示モードを設定して描画し、画像を取得する
/// @param renderer レンダラ
/// @param view 視点の向き
/// @param mode 表示モード
/// @return Scene全体が収まるように視点を合わせて描画した画像
i_test::Image CaptureView(i_graph::EntityRenderer& renderer,
                          const StandardView view, const DisplayMode mode) {
    renderer.SetDisplayMode(mode);
    renderer.Camera().SetStandardView(view);
    renderer.FitView();
    return i_test::Capture(renderer);
}

/// @brief 画像のうち、描画された画素の数を計算する
/// @param image 画像
/// @return 背景色と異なる画素の数
std::size_t CountForeground(const i_test::Image& image) {
    return i_test::MakeForegroundMask(image, i_test::kBackgroundRgb).Count();
}

/// @brief コンテキストの種類とファイルの組をパラメータとするテストの、名前を作成する
/// @param info テストのパラメータ
/// @return 「コンテキストの種類_ファイルの名前」
std::string MakeFileCaseName(
        const ::testing::TestParamInfo<std::tuple<ContextKind, SceneFile>>&
                info) {
    return i_test::ToString(std::get<0>(info.param)) + "_" +
           std::get<1>(info.param).name;
}

/// @brief 整数を、テストの名前に使える文字列に変換する
/// @param value 整数
/// @return 負の値は先頭に「Minus」を付けた文字列 (符号はテストの名前に使えないため)
std::string ToNameToken(const int value) {
    if (value < 0) return "Minus" + std::to_string(-value);
    return std::to_string(value);
}

/// @brief 表示サイズのパラメータからテストの名前を作成する
/// @param info テストのパラメータ (幅と高さ)
/// @return 「幅x高さ」
std::string MakeSizeName(
        const ::testing::TestParamInfo<std::tuple<int, int>>& info) {
    return ToNameToken(std::get<0>(info.param)) + "x" +
           ToNameToken(std::get<1>(info.param));
}

/// @brief コンテキストの種類とファイルの組ごとに、一貫性を検証するフィクスチャ
class ScreenshotFileTest
        : public i_test::GLContextTest,
          public ::testing::WithParamInterface<
                  std::tuple<ContextKind, SceneFile>> {
 protected:
    /// @brief パラメータの種類のコンテキストを作成する
    void SetUp() override { Acquire(std::get<0>(GetParam())); }

    /// @brief パラメータのファイルを読み込む
    /// @return 読み込んだSceneとレンダラ
    std::unique_ptr<LoadedScene> Load() const {
        return LoadScene(gl_, std::get<1>(GetParam()));
    }
};

/// @brief コンテキストの種類ごとに、スクリーンショットを検証するフィクスチャ
class ScreenshotKindTest : public i_test::GLContextKindTest {};

/// @brief 表示サイズごとに、画像の大きさを検証するフィクスチャ
class ScreenshotSizeTest
        : public i_test::GLContextTest,
          public ::testing::WithParamInterface<std::tuple<int, int>> {};

/// @brief 大きさが0の表示サイズごとに、空の画像になることを検証するフィクスチャ
class ScreenshotEmptySizeTest
        : public i_test::GLContextTest,
          public ::testing::WithParamInterface<std::tuple<int, int>> {};

/// @brief 複数のコンテキストにまたがる一貫性を検証するフィクスチャ
class ScreenshotCrossContextTest
        : public i_test::GLContextTest,
          public ::testing::WithParamInterface<SceneFile> {
 protected:
    /// @brief 指定の種類のコンテキストを新しく作成し、パラメータのファイルを描画する
    /// @param kind コンテキストの種類
    /// @return 描画した画像. コンテキストを作成できない場合はstd::nullopt
    ///         (テストはスキップまたは失敗として記録済み)
    /// @note 描画に用いたレンダラは、コンテキストを保持している間に破棄する
    std::optional<i_test::Image> RenderOn(const ContextKind kind) {
        if (!Acquire(kind)) return std::nullopt;

        const auto scene = LoadScene(gl_, GetParam());
        return CaptureView(*scene->setup.renderer, StandardView::kIso,
                           DisplayMode::kShaded);
    }
};

}  // namespace



/**
 * 同じコンテキストでの一貫性
 */

// 状態を変えずに2回取得した画像は一致する
TEST_P(ScreenshotFileTest, CaptureScreenshot_Repeated_IdenticalImages) {
    const auto scene = Load();
    auto& renderer = *scene->setup.renderer;

    const auto first =
            CaptureView(renderer, StandardView::kIso, DisplayMode::kShaded);
    const auto second = i_test::Capture(renderer);

    EXPECT_GT(CountForeground(first), 0u);
    EXPECT_EQ(i_test::CountDifferentPixels(first, second), 0u);
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
}

// 視点と表示モードを変えてから元に戻すと、元の画像と一致する
TEST_P(ScreenshotFileTest, CaptureScreenshot_AfterViewChanges_IdenticalImages) {
    const auto scene = Load();
    auto& renderer = *scene->setup.renderer;
    const auto original =
            CaptureView(renderer, StandardView::kIso, DisplayMode::kShaded);

    CaptureView(renderer, StandardView::kFront, DisplayMode::kWireFrame);
    CaptureView(renderer, StandardView::kTop, DisplayMode::kNoEdge);
    const auto restored =
            CaptureView(renderer, StandardView::kIso, DisplayMode::kShaded);

    EXPECT_EQ(i_test::CountDifferentPixels(original, restored), 0u);
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
}

// 同じファイルを読み込み直して別のレンダラで描画しても、画像は一致する
TEST_P(ScreenshotFileTest, CaptureScreenshot_Reloaded_IdenticalImages) {
    const auto first_scene = Load();
    const auto first = CaptureView(*first_scene->setup.renderer,
                                   StandardView::kIso, DisplayMode::kShaded);

    const auto second_scene = Load();
    const auto second = CaptureView(*second_scene->setup.renderer,
                                    StandardView::kIso, DisplayMode::kShaded);

    EXPECT_EQ(i_test::CountDifferentPixels(first, second), 0u);
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
}

// 視点の向きを変えると、画像が変わる
TEST_P(ScreenshotFileTest, CaptureScreenshot_DifferentViews_DifferentImages) {
    const auto scene = Load();
    auto& renderer = *scene->setup.renderer;

    const auto iso =
            CaptureView(renderer, StandardView::kIso, DisplayMode::kShaded);
    const auto front =
            CaptureView(renderer, StandardView::kFront, DisplayMode::kShaded);

    EXPECT_GT(CountForeground(front), 0u);
    EXPECT_GT(i_test::CountDifferentPixels(iso, front), 0u);
}

INSTANTIATE_TEST_SUITE_P(
        Screenshot, ScreenshotFileTest,
        ::testing::Combine(
                ::testing::Values(ContextKind::kMinimum, ContextKind::kLatest),
                ::testing::Values(
                        // 曲面と曲線の両方を含むモデル
                        RoundedCubeFile(),
                        // 曲線だけを含むモデル
                        SampleCurvesFile())),
        &MakeFileCaseName);

// 表示モードを変えると、画像が変わる. ワイヤーフレームでは面を塗らないため、
// 描画される画素は面を塗る表示モードより少ない
TEST_P(ScreenshotKindTest,
       CaptureScreenshot_DifferentDisplayModes_DifferentImages) {
    const auto scene = LoadScene(gl_, RoundedCubeFile());
    auto& renderer = *scene->setup.renderer;

    const auto shaded =
            CaptureView(renderer, StandardView::kIso, DisplayMode::kShaded);
    const auto wire_frame =
            CaptureView(renderer, StandardView::kIso, DisplayMode::kWireFrame);
    const auto no_edge =
            CaptureView(renderer, StandardView::kIso, DisplayMode::kNoEdge);

    EXPECT_GT(i_test::CountDifferentPixels(shaded, wire_frame), 0u);
    EXPECT_GT(i_test::CountDifferentPixels(shaded, no_edge), 0u);
    EXPECT_GT(i_test::CountDifferentPixels(wire_frame, no_edge), 0u);
    EXPECT_GT(CountForeground(wire_frame), 0u);
    EXPECT_LT(CountForeground(wire_frame), CountForeground(shaded));
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
}

// 取得の前にバインドされていたフレームバッファは、取得の後も同じである
TEST_P(ScreenshotKindTest, CaptureScreenshot_RestoresFramebufferBinding) {
    const auto scene = LoadScene(gl_, RoundedCubeFile());
    auto& renderer = *scene->setup.renderer;
    gl::Uint framebuffer = 0;
    gl_->GenFramebuffers(1, &framebuffer);
    gl_->BindFramebuffer(gl::kFramebuffer, framebuffer);

    CaptureView(renderer, StandardView::kIso, DisplayMode::kShaded);

    gl::Int bound = 0;
    gl_->GetIntegerv(gl::kFramebufferBinding, &bound);
    gl_->BindFramebuffer(gl::kFramebuffer, 0);
    gl_->DeleteFramebuffers(1, &framebuffer);
    EXPECT_NE(framebuffer, 0u);
    EXPECT_EQ(static_cast<gl::Uint>(bound), framebuffer);
}

// 取得の前に設定されていた行のそろえは、取得の後も同じである
TEST_P(ScreenshotKindTest, CaptureScreenshot_RestoresPackAlignment) {
    const auto scene = LoadScene(gl_, RoundedCubeFile());
    auto& renderer = *scene->setup.renderer;
    gl_->PixelStorei(gl::kPackAlignment, kCallerPackAlignment);

    CaptureView(renderer, StandardView::kIso, DisplayMode::kShaded);

    gl::Int alignment = 0;
    gl_->GetIntegerv(gl::kPackAlignment, &alignment);
    EXPECT_EQ(alignment, kCallerPackAlignment);
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
}

INSTANTIATE_TEST_SUITE_P(
        Screenshot, ScreenshotKindTest,
        ::testing::Values(ContextKind::kMinimum, ContextKind::kLatest),
        i_test::ContextKindName());



/**
 * 画像の大きさ
 */

// 画像の大きさは、表示サイズと一致する
TEST_P(ScreenshotSizeTest, CaptureScreenshot_SizeFollowsDisplaySize) {
    if (!Acquire(ContextKind::kMinimum)) return;
    const auto [width, height] = GetParam();
    const auto scene = LoadScene(gl_, RoundedCubeFile(), width, height);
    auto& renderer = *scene->setup.renderer;

    const auto image =
            CaptureView(renderer, StandardView::kIso, DisplayMode::kShaded);

    EXPECT_EQ(image.width, width);
    EXPECT_EQ(image.height, height);
    EXPECT_EQ(image.rgb.size(), static_cast<std::size_t>(width) * height * 3);
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
}

// 何も描画しない場合は、どの大きさでも全画素が背景色になる
TEST_P(ScreenshotSizeTest, CaptureScreenshot_EmptyScene_AllBackground) {
    if (!Acquire(ContextKind::kMinimum)) return;
    const auto [width, height] = GetParam();
    auto setup = i_test::MakeRenderSetup(gl_, width, height);

    const auto image = i_test::Capture(*setup.renderer);

    ASSERT_EQ(image.width, width);
    ASSERT_EQ(image.height, height);
    EXPECT_EQ(CountForeground(image), 0u);
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
}

INSTANTIATE_TEST_SUITE_P(
        Screenshot, ScreenshotSizeTest,
        ::testing::Values(
                // 代表値: 他のテストと同じ大きさ
                std::make_tuple(i_test::kImageWidth, i_test::kImageHeight),
                // 代表値: 縦長
                std::make_tuple(120, 400),
                // 代表値: 幅が4の倍数でない (1行のバイト数が4の倍数にならない)
                std::make_tuple(322, 241),
                // 境界値: 4の倍数の幅の最小
                std::make_tuple(4, 3),
                // 境界値: 1行のバイト数を4で割った余りが3、2、1になる幅
                std::make_tuple(5, 4),
                std::make_tuple(6, 4),
                std::make_tuple(7, 4),
                // 境界値: 1画素
                std::make_tuple(1, 1)),
        &MakeSizeName);

// 表示サイズの幅または高さが0以下の場合は、空の画像を返す
TEST_P(ScreenshotEmptySizeTest, CaptureScreenshot_EmptySize_ReturnsNoImage) {
    if (!Acquire(ContextKind::kMinimum)) return;
    const auto [width, height] = GetParam();
    const auto scene = LoadScene(gl_, RoundedCubeFile());
    auto& renderer = *scene->setup.renderer;
    renderer.SetDisplaySize(width, height);

    const auto screenshot = renderer.CaptureScreenshot();

    EXPECT_FALSE(screenshot.IsValid());
    EXPECT_EQ(gl_->GetError(), gl::kNoError);
}

INSTANTIATE_TEST_SUITE_P(
        Screenshot, ScreenshotEmptySizeTest,
        ::testing::Values(
                // 幅と高さがともに0
                std::make_tuple(0, 0),
                // 幅だけが0
                std::make_tuple(0, 100),
                // 高さだけが0
                std::make_tuple(100, 0),
                // 幅が負
                std::make_tuple(-1, 100)),
        &MakeSizeName);



/**
 * コンテキストをまたぐ一貫性
 */

// 同じ種類のコンテキストを作り直して描画しても、画像は一致する
TEST_P(ScreenshotCrossContextTest,
       CaptureScreenshot_RecreatedContext_IdenticalImages) {
    const auto first = RenderOn(ContextKind::kMinimum);
    if (!first.has_value()) return;
    const auto second = RenderOn(ContextKind::kMinimum);
    if (!second.has_value()) return;

    EXPECT_GT(CountForeground(*first), 0u);
    EXPECT_EQ(i_test::CountDifferentPixels(*first, *second), 0u);
}

// 最低バージョンのコンテキストと最新バージョンのコンテキストで、
// 描画結果がほぼ一致する
TEST_P(ScreenshotCrossContextTest,
       CaptureScreenshot_MinimumAndLatestContexts_NearlyIdenticalImages) {
    const auto minimum = RenderOn(ContextKind::kMinimum);
    if (!minimum.has_value()) return;
    const auto latest = RenderOn(ContextKind::kLatest);
    if (!latest.has_value()) return;

    const std::size_t different = i_test::CountDifferentPixels(
            *minimum, *latest, kCrossContextChannelTolerance);
    const double ratio = static_cast<double>(different) /
                         (static_cast<double>(minimum->width) * minimum->height);
    EXPECT_GT(CountForeground(*minimum), 0u);
    EXPECT_LE(ratio, kCrossContextMaxDifferentRatio)
            << different << " pixels differ";
}

INSTANTIATE_TEST_SUITE_P(
        Screenshot, ScreenshotCrossContextTest,
        ::testing::Values(
                // 曲面と曲線の両方を含むモデル
                RoundedCubeFile(),
                // 曲線だけを含むモデル
                SampleCurvesFile()),
        [](const ::testing::TestParamInfo<SceneFile>& info) {
            return info.param.name;
        });
