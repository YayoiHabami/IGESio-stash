/**
 * @file graphics/core/type_conversion_utils.h
 * @brief 型変換ユーティリティ
 * @author Yayoi Habami
 * @date 2025-09-26
 * @copyright 2025 Yayoi Habami
 */
#ifndef IGESIO_GRAPHICS_CORE_TYPE_CONVERSION_UTILS_H_
#define IGESIO_GRAPHICS_CORE_TYPE_CONVERSION_UTILS_H_

#include <algorithm>
#include <vector>

namespace igesio::graphics {

/// @brief std::vector<T> -> std::vector<float> の変換
template <typename T>
std::vector<float> ConvertToFloatVector(
        const std::vector<T>& vec) {
    std::vector<float> result(vec.size());
    std::transform(vec.begin(), vec.end(), result.begin(),
                   [](T val) { return static_cast<float>(val); });
    return result;
}

/// @brief float行列の全要素をstd::vector<float>に変換する
/// @tparam Matrix 要素型がfloatで、`data()`と`size()`を持つ行列型
/// @param matrix 変換する行列
/// @return 行列の格納順 (列優先) に並べた全要素
template <typename Matrix>
std::vector<float> ConvertMatrixToFloatVector(const Matrix& matrix) {
    return std::vector<float>(matrix.data(), matrix.data() + matrix.size());
}

}  // namespace igesio::graphics

#endif  // IGESIO_GRAPHICS_CORE_TYPE_CONVERSION_UTILS_H_
