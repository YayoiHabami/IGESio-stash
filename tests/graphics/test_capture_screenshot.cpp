/**
 * @file tests/graphics/test_capture_screenshot.cpp
 * @brief スクリーンショットの画素を読み出す際の、行のそろえの設定の検証
 * @author Yayoi Habami
 * @date 2026-12-15
 * @copyright 2026 Yayoi Habami
 * @note テスト対象: `EntityRenderer::CaptureScreenshot`が画素を読み出す際の、
 *       `gl::kPackAlignment`の設定と復元.
 * @note 行のそろえがOpenGLの既定 (4バイト) のままでは、幅が4の倍数でない
 *       画像の行末に余白が入る. 読み出した画像の内容は、実コンテキストの
 *       テスト (tests/graphics_gl/test_screenshot_context.cpp) で確認する.
 * @note レンダラの初期化 (シェーダーの読み込み) に失敗した環境ではスキップする.
 * @note TODO: `CaptureScreenshot`は例外を投げないため、エラーケースは無い.
 */
#include <gtest/gtest.h>

#include <memory>
#include <string>

#include "mock_open_gl.h"

#include "igesio/common/errors.h"
#include "igesio/models/assembly.h"
#include "igesio/models/scene.h"
#include "igesio/graphics/core/gl_types.h"
#include "igesio/graphics/renderer.h"

namespace {

namespace i_graph = igesio::graphics;
namespace i_mod = igesio::models;
namespace gl = igesio::graphics::gl;
using i_graph::test::MockOpenGL;

/// @brief 4の倍数でない幅 [px]
/// @note 行のそろえが4バイトの場合に、行末に余白が入る幅である
constexpr int kUnalignedWidth = 6;
/// @brief 画像の高さ [px]
constexpr int kHeight = 4;

/// @brief モックに描画する、初期化済みのレンダラを用意するフィクスチャ
class CaptureScreenshotTest : public ::testing::Test {
 protected:
    /// @brief 指定の表示サイズのレンダラを作成し、空のシーンを設定する
    /// @param width 表示サイズの幅 [px]
    /// @param height 表示サイズの高さ [px]
    /// @return レンダラを使える場合はtrue. falseの場合、テストはスキップとして
    ///         記録済みのため、呼び出し側はそのまま戻ること
    bool Prepare(const int width, const int height) {
        mock_ = std::make_shared<MockOpenGL>();
        renderer_ = std::make_unique<i_graph::EntityRenderer>(
                mock_, width, height);
        try {
            renderer_->Initialize();
        } catch (const igesio::ImplementationError& e) {
            RecordSkip(std::string("シェーダー初期化不可: ") + e.what());
            return false;
        }
        root_ = i_mod::MakeAssembly();
        scene_ = std::make_unique<i_mod::Scene>(root_);
        renderer_->SetScene(scene_.get());
        return true;
    }

    /// @brief 描画先のモック
    std::shared_ptr<MockOpenGL> mock_;
    /// @brief 空のシーンの最上位のアセンブリ
    std::shared_ptr<i_mod::Assembly> root_;
    /// @brief レンダラに設定するシーン
    std::unique_ptr<i_mod::Scene> scene_;
    /// @brief 検証対象のレンダラ
    std::unique_ptr<i_graph::EntityRenderer> renderer_;

 private:
    /// @brief 実行中のテストをスキップとして記録する
    /// @param reason スキップの理由
    void RecordSkip(const std::string& reason) { GTEST_SKIP() << reason; }
};

/// @brief 呼び出し前の行のそろえごとに、復元を検証するフィクスチャ
class CaptureScreenshotAlignmentTest
        : public CaptureScreenshotTest,
          public ::testing::WithParamInterface<gl::Int> {};

}  // namespace



/**
 * 行のそろえの設定
 */

// 画素は、行のそろえを1バイトにした状態で読み出す
TEST_F(CaptureScreenshotTest, CaptureScreenshot_ReadsPixelsWithByteAlignment) {
    if (!Prepare(kUnalignedWidth, kHeight)) return;

    renderer_->CaptureScreenshot();

    ASSERT_EQ(mock_->read_pixels_pack_alignments.size(), 1u);
    EXPECT_EQ(mock_->read_pixels_pack_alignments[0], 1);
}

// 読み出しの後は、行のそろえが呼び出し前の値に戻っている
TEST_P(CaptureScreenshotAlignmentTest,
       CaptureScreenshot_RestoresPackAlignment) {
    if (!Prepare(kUnalignedWidth, kHeight)) return;
    mock_->pack_alignment = GetParam();

    renderer_->CaptureScreenshot();

    ASSERT_EQ(mock_->read_pixels_pack_alignments.size(), 1u);
    EXPECT_EQ(mock_->read_pixels_pack_alignments[0], 1);
    EXPECT_EQ(mock_->pack_alignment, GetParam());
}

INSTANTIATE_TEST_SUITE_P(
        PackAlignment, CaptureScreenshotAlignmentTest,
        ::testing::Values(
                // 代表値: OpenGLの既定値
                4,
                // 代表値: 呼び出し側が変更していた値
                2,
                // 境界値: 設定できる最小の値 (読み出し時の値と同じ)
                1,
                // 境界値: 設定できる最大の値
                8));

// 退化: 表示サイズの幅が0の場合は、読み出しも行のそろえの変更も行わない
TEST_F(CaptureScreenshotTest, CaptureScreenshot_EmptySize_KeepsPackAlignment) {
    if (!Prepare(0, kHeight)) return;

    const auto screenshot = renderer_->CaptureScreenshot();

    EXPECT_FALSE(screenshot.IsValid());
    EXPECT_TRUE(mock_->read_pixels_pack_alignments.empty());
    EXPECT_TRUE(mock_->pixel_store_calls.empty());
}
