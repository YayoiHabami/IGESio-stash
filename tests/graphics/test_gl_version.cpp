/**
 * @file tests/graphics/test_gl_version.cpp
 * @brief GLVersion (OpenGLコンテキストのバージョン) の検証
 * @author Yayoi Habami
 * @date 2026-12-15
 * @copyright 2026 Yayoi Habami
 * @note テスト対象:
 *       - `GLVersion`の比較演算子 (`==`、`!=`、`<`、`>`、`<=`、`>=`)
 *       - `kMinGLVersion`の値
 * @note TODO: 比較演算子は前提条件を持たず例外を投げないため、エラーケースは無い.
 */
#include <gtest/gtest.h>

#include "igesio/graphics/core/gl_types.h"

namespace {

using igesio::graphics::GLVersion;

/// @brief 比較の入力と期待する順序
struct ComparisonCase {
    /// @brief 左辺のバージョン
    GLVersion lhs;
    /// @brief 右辺のバージョン
    GLVersion rhs;
    /// @brief 期待する順序 (lhsが古い場合は-1、等しい場合は0、新しい場合は1)
    int order;
};

/// @brief 比較演算子の検証用のフィクスチャ
class GLVersionComparisonTest
        : public ::testing::TestWithParam<ComparisonCase> {};

}  // namespace



/**
 * 正常系: 比較演算子
 */

// 6つの比較演算子が、メジャーバージョン、マイナーバージョンの順に比較した
// 結果と一致する
TEST_P(GLVersionComparisonTest, Comparison_OrdersByMajorThenMinor) {
    const auto& [lhs, rhs, order] = GetParam();

    EXPECT_EQ(lhs == rhs, order == 0);
    EXPECT_EQ(lhs != rhs, order != 0);
    EXPECT_EQ(lhs < rhs, order < 0);
    EXPECT_EQ(lhs > rhs, order > 0);
    EXPECT_EQ(lhs <= rhs, order <= 0);
    EXPECT_EQ(lhs >= rhs, order >= 0);
}

INSTANTIATE_TEST_SUITE_P(
        GLVersion, GLVersionComparisonTest,
        ::testing::Values(
                // 代表値: メジャーが同じで、マイナーが小さい方が古い
                ComparisonCase{{4, 1}, {4, 3}, -1},
                // 代表値: メジャーが同じで、マイナーが大きい方が新しい
                ComparisonCase{{4, 6}, {4, 3}, 1},
                // 境界値: メジャーもマイナーも等しい
                ComparisonCase{{4, 3}, {4, 3}, 0},
                // 境界値: マイナーが大きくても、メジャーが小さければ古い
                ComparisonCase{{3, 9}, {4, 0}, -1},
                // 境界値: 上の組の左右を入れ替えたもの
                ComparisonCase{{4, 0}, {3, 9}, 1},
                // 退化: 既定値 (0.0) はどのバージョンよりも古い
                ComparisonCase{{}, {4, 1}, -1},
                // 退化: 既定値どうしは等しい
                ComparisonCase{{}, {}, 0}));

// graphicsモジュールが要求する最低バージョンはOpenGL 4.1
TEST(GLVersionTest, MinGLVersion_Is41) {
    EXPECT_EQ(igesio::graphics::kMinGLVersion, (GLVersion{4, 1}));
}
