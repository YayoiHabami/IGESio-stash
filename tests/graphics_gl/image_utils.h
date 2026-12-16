/**
 * @file tests/graphics_gl/image_utils.h
 * @brief 描画結果の画像を比較するための、画像と2値マスクの操作
 * @author Yayoi Habami
 * @date 2026-12-15
 * @copyright 2026 Yayoi Habami
 * @note 画像とマスクの座標は、左上を原点、右方向をx、下方向をyとする
 *       (`WorldToScreen`の戻り値と同じ向き). 画素(x, y)は、スクリーン座標の
 *       x〜x+1、y〜y+1の範囲を占め、中心は(x+0.5, y+0.5)である.
 * @note 2値マスクは、描画された画素 (前景) の集合を表す. CPUで計算した
 *       参照形状のマスクと、描画結果のマスクを突き合わせるために用いる.
 */
#ifndef TESTS_GRAPHICS_GL_IMAGE_UTILS_H_
#define TESTS_GRAPHICS_GL_IMAGE_UTILS_H_

#include <array>
#include <cstddef>
#include <string>
#include <vector>

#include "igesio/numerics/core/matrix.h"
#include "igesio/graphics/core/texture.h"



namespace igesio::graphics::test {

/// @brief RGB各8ビットの色
using Rgb = std::array<unsigned char, 3>;

/// @brief RGB画像
struct Image {
    /// @brief 幅 [px]
    int width = 0;
    /// @brief 高さ [px]
    int height = 0;
    /// @brief 画素の列. 上の行から順に、各行は左から右にR、G、Bの順で並ぶ
    std::vector<unsigned char> rgb;

    /// @brief 画素の色を取得する
    /// @param x 画素のx座標 (0〜width-1)
    /// @param y 画素のy座標 (0〜height-1)
    /// @return 画素の色
    /// @throw std::out_of_range 座標が画像の範囲外の場合
    Rgb At(int x, int y) const;
};

/// @brief 2値マスク
struct Mask {
    /// @brief 幅 [px]
    int width = 0;
    /// @brief 高さ [px]
    int height = 0;
    /// @brief 画素ごとの値. 上の行から順に並び、前景は1、それ以外は0
    std::vector<unsigned char> on;

    /// @brief すべての画素が0のマスクを作成する
    /// @param width 幅 [px]
    /// @param height 高さ [px]
    /// @return 作成したマスク
    static Mask Zeros(int width, int height);

    /// @brief 画素が前景か判定する
    /// @param x 画素のx座標
    /// @param y 画素のy座標
    /// @return 前景の場合はtrue. マスクの範囲外の場合はfalse
    bool IsOn(int x, int y) const;

    /// @brief 前景の画素数を計算する
    /// @return 値が1の画素の数
    std::size_t Count() const;
};

/// @brief スクリーンショットのテクスチャを画像に変換する
/// @param screenshot `EntityRenderer::CaptureScreenshot`の戻り値
/// @return 左上を原点とする画像. テクスチャが空の場合は幅と高さが0の画像
Image ToImage(const Texture& screenshot);

/// @brief 画像のうち、背景色と異なる画素のマスクを作成する
/// @param image 画像
/// @param background 背景色
/// @return いずれかの色成分が背景色と異なる画素を前景とするマスク
Mask MakeForegroundMask(const Image& image, const Rgb& background);

/// @brief マスクの前景を膨張させる
/// @param mask 元のマスク
/// @param radius 膨張させる量 [px]
/// @return 元の前景からのチェビシェフ距離がradius以下の画素を前景とするマスク
Mask Dilate(const Mask& mask, int radius);

/// @brief 一方のマスクの前景のうち、他方のマスクの前景に含まれない画素数を計算する
/// @param inner 含まれる側のマスク
/// @param outer 含む側のマスク
/// @return innerで前景、かつouterで前景でない画素の数
/// @throw std::invalid_argument 2つのマスクの大きさが異なる場合
std::size_t CountOutside(const Mask& inner, const Mask& outer);

/// @brief 2つのマスクの前景の重なりの割合を計算する
/// @param a 1つ目のマスク
/// @param b 2つ目のマスク
/// @return 共通部分の画素数を和集合の画素数で割った値 (0.0〜1.0).
///         どちらにも前景が無い場合は1.0
/// @throw std::invalid_argument 2つのマスクの大きさが異なる場合
double ComputeIntersectionOverUnion(const Mask& a, const Mask& b);

/// @brief 2つのマスクの和集合を作成する
/// @param a 1つ目のマスク
/// @param b 2つ目のマスク
/// @return どちらかで前景の画素を前景とするマスク
/// @throw std::invalid_argument 2つのマスクの大きさが異なる場合
Mask Union(const Mask& a, const Mask& b);

/// @brief 2つの画像で色が異なる画素のマスクを作成する
/// @param a 1つ目の画像
/// @param b 2つ目の画像
/// @param channel_tolerance 同じ色とみなす、色成分ごとの差の上限
/// @return いずれかの色成分の差がchannel_toleranceを超える画素を前景とするマスク
/// @throw std::invalid_argument 2つの画像の大きさが異なる場合
Mask MakeDifferenceMask(const Image& a, const Image& b,
                        int channel_tolerance = 0);

/// @brief 2つの画像で色が異なる画素数を計算する
/// @param a 1つ目の画像
/// @param b 2つ目の画像
/// @param channel_tolerance 同じ色とみなす、色成分ごとの差の上限
/// @return いずれかの色成分の差がchannel_toleranceを超える画素の数
/// @throw std::invalid_argument 2つの画像の大きさが異なる場合
std::size_t CountDifferentPixels(const Image& a, const Image& b,
                                 int channel_tolerance = 0);

/// @brief マスクに三角形を塗る
/// @param mask 塗る対象のマスク
/// @param a 三角形の頂点 (スクリーン座標 [px])
/// @param b 三角形の頂点 (スクリーン座標 [px])
/// @param c 三角形の頂点 (スクリーン座標 [px])
/// @note 画素の中心が三角形の内部または辺上にある画素を前景にする.
///       マスクの範囲外の部分は無視する
void FillTriangle(Mask& mask, const Vector2d& a, const Vector2d& b,
                  const Vector2d& c);

/// @brief マスクに線分を描く
/// @param mask 描く対象のマスク
/// @param a 線分の始点 (スクリーン座標 [px])
/// @param b 線分の終点 (スクリーン座標 [px])
/// @note 線分が通過する画素を前景にする (幅は1画素).
///       マスクの範囲外の部分は無視する
void DrawSegment(Mask& mask, const Vector2d& a, const Vector2d& b);

/// @brief 画像をPPM形式 (バイナリ) で保存する
/// @param path 保存先のファイルパス
/// @param image 保存する画像
/// @return 保存に成功した場合はtrue
bool WritePpm(const std::string& path, const Image& image);

/// @brief マスクを白黒の画像に変換する
/// @param mask 変換するマスク
/// @return 前景を白、それ以外を黒とする画像
Image ToImage(const Mask& mask);

}  // namespace igesio::graphics::test

#endif  // TESTS_GRAPHICS_GL_IMAGE_UTILS_H_
