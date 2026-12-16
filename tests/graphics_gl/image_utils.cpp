/**
 * @file tests/graphics_gl/image_utils.cpp
 * @brief 描画結果の画像を比較するための、画像と2値マスクの操作
 * @author Yayoi Habami
 * @date 2026-12-15
 * @copyright 2026 Yayoi Habami
 */
#include "image_utils.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace igesio::graphics::test {

namespace {

/// @brief 線分を描く際の、標本点の間隔 [px]
/// @note 1画素より十分に小さくし、通過する画素を取りこぼさないようにする
constexpr double kSegmentSampleStep = 0.25;

/// @brief 三角形の辺上の画素を内部とみなすための許容値
constexpr double kEdgeTolerance = 1e-9;

/// @brief 退化した三角形とみなす、符号付き面積の2倍の上限 [px^2]
constexpr double kDegenerateArea = 1e-12;

/// @brief 2つのマスクの大きさが等しいことを検証する
/// @param a 1つ目のマスク
/// @param b 2つ目のマスク
/// @throw std::invalid_argument 大きさが異なる場合
void ValidateSameSize(const Mask& a, const Mask& b) {
    if (a.width != b.width || a.height != b.height) {
        throw std::invalid_argument("masks must have the same size");
    }
}

/// @brief マスクの画素を前景にする
/// @param mask 対象のマスク
/// @param x 画素のx座標
/// @param y 画素のy座標
/// @note マスクの範囲外の場合は何もしない
void SetOn(Mask& mask, const int x, const int y) {
    if (x < 0 || y < 0 || x >= mask.width || y >= mask.height) return;
    mask.on[static_cast<std::size_t>(y) * mask.width + x] = 1;
}

/// @brief 有向線分に対する点の位置を表す値を計算する
/// @param a 線分の始点
/// @param b 線分の終点
/// @param p 判定する点
/// @return 外積 (b-a)×(p-a) のz成分. 符号が線分のどちら側にあるかを表す
double EdgeFunction(const Vector2d& a, const Vector2d& b, const Vector2d& p) {
    return (b.x() - a.x()) * (p.y() - a.y()) -
           (b.y() - a.y()) * (p.x() - a.x());
}

/// @brief マスクの前景を1方向に膨張させる
/// @param mask 元のマスク
/// @param radius 膨張させる量 [px]
/// @param horizontal trueの場合は水平方向、falseの場合は垂直方向に膨張させる
/// @return 膨張させたマスク
Mask DilateAlongAxis(const Mask& mask, const int radius,
                     const bool horizontal) {
    Mask result = Mask::Zeros(mask.width, mask.height);
    for (int y = 0; y < mask.height; ++y) {
        for (int x = 0; x < mask.width; ++x) {
            if (!mask.IsOn(x, y)) continue;
            for (int d = -radius; d <= radius; ++d) {
                SetOn(result, horizontal ? x + d : x, horizontal ? y : y + d);
            }
        }
    }
    return result;
}

}  // namespace



/**
 * Image / Mask
 */

Rgb Image::At(const int x, const int y) const {
    if (x < 0 || y < 0 || x >= width || y >= height) {
        throw std::out_of_range("pixel coordinates are out of range");
    }
    const std::size_t index = (static_cast<std::size_t>(y) * width + x) * 3;
    return {rgb[index], rgb[index + 1], rgb[index + 2]};
}

Mask Mask::Zeros(const int width, const int height) {
    Mask mask;
    mask.width = width;
    mask.height = height;
    mask.on.assign(static_cast<std::size_t>(width) * height, 0);
    return mask;
}

bool Mask::IsOn(const int x, const int y) const {
    if (x < 0 || y < 0 || x >= width || y >= height) return false;
    return on[static_cast<std::size_t>(y) * width + x] != 0;
}

std::size_t Mask::Count() const {
    return static_cast<std::size_t>(std::count(on.begin(), on.end(), 1));
}



/**
 * 変換
 */

Image ToImage(const Texture& screenshot) {
    Image image;
    if (!screenshot.IsValid()) return image;

    image.width = static_cast<int>(screenshot.GetWidth());
    image.height = static_cast<int>(screenshot.GetHeight());
    image.rgb.reserve(static_cast<std::size_t>(image.width) * image.height * 3);
    // Texture::GetPixelRGBは左下を原点とするため、上の行から順に取り出す
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            const auto pixel = screenshot.GetPixelRGB(
                    static_cast<unsigned int>(x),
                    static_cast<unsigned int>(image.height - 1 - y));
            image.rgb.insert(image.rgb.end(), pixel.begin(), pixel.end());
        }
    }
    return image;
}

Image ToImage(const Mask& mask) {
    Image image;
    image.width = mask.width;
    image.height = mask.height;
    image.rgb.reserve(mask.on.size() * 3);
    for (const auto value : mask.on) {
        const unsigned char level = (value != 0) ? 255 : 0;
        image.rgb.insert(image.rgb.end(), 3, level);
    }
    return image;
}

Mask MakeForegroundMask(const Image& image, const Rgb& background) {
    Mask mask = Mask::Zeros(image.width, image.height);
    for (std::size_t i = 0; i < mask.on.size(); ++i) {
        const bool is_background = image.rgb[i * 3] == background[0] &&
                                   image.rgb[i * 3 + 1] == background[1] &&
                                   image.rgb[i * 3 + 2] == background[2];
        mask.on[i] = is_background ? 0 : 1;
    }
    return mask;
}



/**
 * マスクの演算
 */

Mask Dilate(const Mask& mask, const int radius) {
    if (radius <= 0) return mask;
    // 正方形の近傍による膨張は、水平方向と垂直方向の膨張に分解できる
    return DilateAlongAxis(DilateAlongAxis(mask, radius, true), radius, false);
}

std::size_t CountOutside(const Mask& inner, const Mask& outer) {
    ValidateSameSize(inner, outer);
    std::size_t count = 0;
    for (std::size_t i = 0; i < inner.on.size(); ++i) {
        if (inner.on[i] != 0 && outer.on[i] == 0) ++count;
    }
    return count;
}

double ComputeIntersectionOverUnion(const Mask& a, const Mask& b) {
    ValidateSameSize(a, b);
    std::size_t intersection = 0;
    std::size_t union_count = 0;
    for (std::size_t i = 0; i < a.on.size(); ++i) {
        if (a.on[i] != 0 && b.on[i] != 0) ++intersection;
        if (a.on[i] != 0 || b.on[i] != 0) ++union_count;
    }
    if (union_count == 0) return 1.0;
    return static_cast<double>(intersection) /
           static_cast<double>(union_count);
}

Mask Union(const Mask& a, const Mask& b) {
    ValidateSameSize(a, b);
    Mask result = Mask::Zeros(a.width, a.height);
    for (std::size_t i = 0; i < a.on.size(); ++i) {
        result.on[i] = (a.on[i] != 0 || b.on[i] != 0) ? 1 : 0;
    }
    return result;
}

Mask MakeDifferenceMask(const Image& a, const Image& b,
                        const int channel_tolerance) {
    if (a.width != b.width || a.height != b.height) {
        throw std::invalid_argument("images must have the same size");
    }
    Mask mask = Mask::Zeros(a.width, a.height);
    for (std::size_t i = 0; i < mask.on.size(); ++i) {
        for (std::size_t c = 0; c < 3; ++c) {
            const int difference = static_cast<int>(a.rgb[i * 3 + c]) -
                                   static_cast<int>(b.rgb[i * 3 + c]);
            if (std::abs(difference) > channel_tolerance) mask.on[i] = 1;
        }
    }
    return mask;
}

std::size_t CountDifferentPixels(const Image& a, const Image& b,
                                 const int channel_tolerance) {
    return MakeDifferenceMask(a, b, channel_tolerance).Count();
}



/**
 * 参照形状の描画
 */

void FillTriangle(Mask& mask, const Vector2d& a, const Vector2d& b,
                  const Vector2d& c) {
    const double area = EdgeFunction(a, b, c);
    // 面積がほぼ0の三角形は、向きを判定できないため塗らない
    if (std::abs(area) < kDegenerateArea) return;

    // 三角形を囲む画素の範囲を、マスクの範囲に制限する
    const int x_min = std::max(0, static_cast<int>(
            std::floor(std::min({a.x(), b.x(), c.x()}))));
    const int x_max = std::min(mask.width - 1, static_cast<int>(
            std::ceil(std::max({a.x(), b.x(), c.x()}))));
    const int y_min = std::max(0, static_cast<int>(
            std::floor(std::min({a.y(), b.y(), c.y()}))));
    const int y_max = std::min(mask.height - 1, static_cast<int>(
            std::ceil(std::max({a.y(), b.y(), c.y()}))));

    // 頂点の並びの向きに依らず判定できるよう、面積の符号を掛ける
    const double sign = (area > 0.0) ? 1.0 : -1.0;
    for (int y = y_min; y <= y_max; ++y) {
        for (int x = x_min; x <= x_max; ++x) {
            const Vector2d center(x + 0.5, y + 0.5);
            const bool inside =
                    sign * EdgeFunction(a, b, center) >= -kEdgeTolerance &&
                    sign * EdgeFunction(b, c, center) >= -kEdgeTolerance &&
                    sign * EdgeFunction(c, a, center) >= -kEdgeTolerance;
            if (inside) SetOn(mask, x, y);
        }
    }
}

void DrawSegment(Mask& mask, const Vector2d& a, const Vector2d& b) {
    const double length = (b - a).norm();
    const int num_steps = std::max(
            1, static_cast<int>(std::ceil(length / kSegmentSampleStep)));
    for (int i = 0; i <= num_steps; ++i) {
        const double ratio = static_cast<double>(i) / num_steps;
        const Vector2d point = a + (b - a) * ratio;
        SetOn(mask, static_cast<int>(std::floor(point.x())),
              static_cast<int>(std::floor(point.y())));
    }
}



/**
 * ファイル出力
 */

bool WritePpm(const std::string& path, const Image& image) {
    std::ofstream stream(path, std::ios::binary);
    if (!stream) return false;

    stream << "P6\n" << image.width << " " << image.height << "\n255\n";
    stream.write(reinterpret_cast<const char*>(image.rgb.data()),
                 static_cast<std::streamsize>(image.rgb.size()));
    return static_cast<bool>(stream);
}

}  // namespace igesio::graphics::test
