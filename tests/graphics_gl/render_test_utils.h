/**
 * @file tests/graphics_gl/render_test_utils.h
 * @brief 実OpenGLコンテキストでの描画を検証するための、描画の構成と参照形状の作成
 * @author Yayoi Habami
 * @date 2026-12-15
 * @copyright 2026 Yayoi Habami
 * @note 描画結果は`EntityRenderer::CaptureScreenshot`で取得する. 背景色を
 *       `kBackgroundRgb`に固定し、背景色と異なる画素を「描画された画素」とみなす.
 * @note 参照形状は、エンティティをCPUで評価した点を`WorldToScreen`で画面に
 *       射影して作成する. シェーダーでの評価 (テッセレーション) とは独立した
 *       経路のため、描画結果と突き合わせることでシェーダー側の誤りを検出できる.
 */
#ifndef TESTS_GRAPHICS_GL_RENDER_TEST_UTILS_H_
#define TESTS_GRAPHICS_GL_RENDER_TEST_UTILS_H_

#include <cstddef>
#include <functional>
#include <memory>
#include <string>

#include "igesio/numerics/core/matrix.h"
#include "igesio/entities/interfaces/i_curve.h"
#include "igesio/entities/interfaces/i_surface.h"
#include "igesio/models/assembly.h"
#include "igesio/models/scene.h"
#include "igesio/graphics/core/camera.h"
#include "igesio/graphics/core/i_open_gl.h"
#include "igesio/graphics/renderer.h"

#include "image_utils.h"



namespace igesio::graphics::test {

/// @brief 描画の検証に用いる画像の幅 [px]
constexpr int kImageWidth = 320;
/// @brief 描画の検証に用いる画像の高さ [px]
constexpr int kImageHeight = 240;

/// @brief 描画の検証に用いる背景色
/// @note 陰影付きの面や線の色と重ならないよう、彩度の高い色とする
constexpr Rgb kBackgroundRgb = {255, 0, 255};

/// @brief 1つのSceneと、それを描画するレンダラの構成
/// @note メンバは宣言の逆順に破棄されるため、レンダラがSceneより先に破棄される
struct RenderSetup {
    /// @brief Sceneのルートアセンブリ
    std::shared_ptr<models::Assembly> root;
    /// @brief 描画対象のScene
    std::unique_ptr<models::Scene> scene;
    /// @brief 初期化済みのレンダラ
    std::unique_ptr<EntityRenderer> renderer;
};

/// @brief 空のSceneと、初期化済みのレンダラを作成する
/// @param gl 実コンテキストに対するバックエンド
/// @param width 描画する画像の幅 [px]
/// @param height 描画する画像の高さ [px]
/// @return 背景色を`kBackgroundRgb`に設定した構成
/// @throw igesio::ImplementationError シェーダーのコンパイルまたはリンクに
///        失敗した場合
RenderSetup MakeRenderSetup(const std::shared_ptr<IOpenGL>& gl,
                            int width = kImageWidth,
                            int height = kImageHeight);

/// @brief 現在のカメラと表示モードで描画し、画像を取得する
/// @param renderer レンダラ
/// @return 左上を原点とする画像
Image Capture(EntityRenderer& renderer);

/// @brief 現在のカメラと表示モードで描画し、描画された画素のマスクを取得する
/// @param renderer レンダラ
/// @return 背景色と異なる画素を前景とするマスク
Mask CaptureForegroundMask(EntityRenderer& renderer);

/// @brief 曲線をCPUで評価し、画面上の参照形状を作成する
/// @param curve 曲線
/// @param camera 射影に用いるカメラ
/// @param width 画像の幅 [px]
/// @param height 画像の高さ [px]
/// @return 曲線が通過する画素を前景とするマスク (幅は1画素)
Mask MakeCurveReferenceMask(const entities::ICurve& curve,
                            const Camera& camera, int width, int height);

/// @brief 曲面をCPUで評価し、画面上の参照形状を作成する
/// @param surface 曲面
/// @param camera 射影に用いるカメラ
/// @param width 画像の幅 [px]
/// @param height 画像の高さ [px]
/// @return 曲面が覆う画素を前景とするマスク
/// @note 曲面をパラメータ空間の細かい格子で三角形に分割して塗る.
///       奥行きは考慮しないため、マスクは曲面の画面上の輪郭を表す
Mask MakeSurfaceReferenceMask(const entities::ISurface& surface,
                              const Camera& camera, int width, int height);

/// @brief 単位正方形の点 (s, t) を、曲面のパラメータ (u, v) に対応付ける関数
/// @note sとtはともに0.0〜1.0の値を取る
using ParameterMapping = std::function<Vector2d(double s, double t)>;

/// @brief 曲面のパラメータ空間の一部をCPUで評価し、画面上の参照形状を作成する
/// @param surface 曲面
/// @param camera 射影に用いるカメラ
/// @param width 画像の幅 [px]
/// @param height 画像の高さ [px]
/// @param to_parameter 単位正方形から、評価する領域への対応
/// @return 領域が覆う画素を前景とするマスク
/// @note トリム面のように、パラメータ空間の矩形全体を使わない面の参照形状に
///       用いる. 単位正方形を細かい格子で三角形に分割し、対応する曲面上の
///       三角形を塗る
Mask MakeSurfaceRegionReferenceMask(
        const entities::ISurface& surface, const Camera& camera,
        int width, int height, const ParameterMapping& to_parameter);

/// @brief 描画結果と参照形状の比較結果
struct MaskComparison {
    /// @brief 描画された画素の数
    std::size_t rendered_count = 0;
    /// @brief 参照形状の画素の数
    std::size_t reference_count = 0;
    /// @brief 描画された画素のうち、参照形状から許容距離より離れているものの数
    /// @note 0でない場合は、あるべきでない位置に描画されている
    std::size_t stray_count = 0;
    /// @brief 参照形状の画素のうち、描画された画素から許容距離より離れているものの数
    /// @note 0でない場合は、描画されるべき部分が欠けている
    std::size_t missing_count = 0;
    /// @brief 描画された画素と参照形状の重なりの割合 (0.0〜1.0)
    double intersection_over_union = 0.0;
};

/// @brief 描画結果のマスクを参照形状のマスクと比較する
/// @param rendered 描画された画素のマスク
/// @param reference 参照形状のマスク
/// @param tolerance_px 位置のずれとして許容する距離 [px]
/// @return 比較結果
/// @throw std::invalid_argument 2つのマスクの大きさが異なる場合
MaskComparison CompareMasks(const Mask& rendered, const Mask& reference,
                            int tolerance_px);

/// @brief 実行中のテストの名前から、ファイル名に使える文字列を作成する
/// @return 「スイート名.テスト名」の、ファイル名に使えない文字を置き換えた文字列
std::string CurrentTestFileStem();

/// @brief 失敗の調査用に画像を保存する
/// @param name 拡張子を除いたファイル名
/// @param image 保存する画像
/// @note 環境変数`IGESIO_GL_TEST_OUTPUT_DIR`にディレクトリが設定されている
///       場合にのみ、PPM形式で保存する. 設定されていない場合は何もしない
void SaveImageForDiagnosis(const std::string& name, const Image& image);

}  // namespace igesio::graphics::test

#endif  // TESTS_GRAPHICS_GL_RENDER_TEST_UTILS_H_
