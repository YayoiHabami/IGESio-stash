/**
 * @file tests/graphics/test_buffer_texture.cpp
 * @brief BufferTexture (float配列をシェーダーに渡すバッファテクスチャ) の検証
 * @author Yayoi Habami
 * @date 2026-12-15
 * @copyright 2026 Yayoi Habami
 * @note テスト対象:
 *       - `BufferTexture::Upload` (転送先、形式、テクセル数の上限、再転送、
 *         要素数の検査)
 *       - `BufferTexture::BindToSampler` (テクスチャユニットとサンプラーの
 *         関連付け)
 *       - `BufferTexture::Cleanup`、デストラクタ、`BufferTexture::IsEmpty`
 * @note MockOpenGLで呼び出しを記録して検証する. シェーダーから実際に
 *       読み出せることは、実コンテキストのテスト (tests/graphics_gl) で確認する.
 * @note TODO: `BindToSampler`、`Cleanup`、`IsEmpty`は例外を投げないため、
 *       エラーケースは`Upload`のみ.
 */
#include <gtest/gtest.h>

#include <cstddef>
#include <memory>
#include <stdexcept>
#include <vector>

#include "mock_open_gl.h"

#include "igesio/graphics/core/buffer_texture.h"
#include "igesio/graphics/core/gl_types.h"

namespace {

namespace i_graph = igesio::graphics;
namespace gl = igesio::graphics::gl;
using i_graph::BufferTexture;
using i_graph::BufferTextureFormat;
using i_graph::test::MockOpenGL;

/// @brief 0.0から始まる連番のfloat配列を作成する
/// @param count 要素数
/// @return {0.0, 1.0, ..., count-1}
std::vector<float> MakeValues(const std::size_t count) {
    std::vector<float> values(count);
    for (std::size_t i = 0; i < count; ++i) {
        values[i] = static_cast<float>(i);
    }
    return values;
}

/// @brief テクセル数の上限に対する転送の入力と期待値
struct TexelLimitCase {
    /// @brief 1テクセルの形式
    BufferTextureFormat format;
    /// @brief 転送するfloatの数
    std::size_t float_count;
    /// @brief テクセル数の上限 (`IOpenGL::MaxTextureBufferSize`)
    gl::Int limit;
    /// @brief 転送に成功するか
    bool expected;
};

/// @brief テクセル数の上限の検証用のフィクスチャ
class BufferTextureTexelLimitTest
        : public ::testing::TestWithParam<TexelLimitCase> {};

/// @brief テクスチャユニット番号の検証用のフィクスチャ
class BufferTextureUnitTest : public ::testing::TestWithParam<gl::Int> {};

}  // namespace



/**
 * 正常系: 転送
 */

// R32Fでは、float 1つを1テクセルとして転送する
TEST(BufferTextureTest, Upload_R32F_TransfersOneFloatPerTexel) {
    auto mock = std::make_shared<MockOpenGL>();
    BufferTexture texture(mock);
    const auto values = MakeValues(3);

    EXPECT_TRUE(texture.Upload(values, BufferTextureFormat::kR32F));

    EXPECT_FALSE(texture.IsEmpty());
    ASSERT_EQ(mock->texture_buffer_uploads.size(), 1u);
    EXPECT_EQ(mock->texture_buffer_uploads[0].values, values);
    ASSERT_EQ(mock->tex_buffer_calls.size(), 1u);
    EXPECT_EQ(mock->tex_buffer_calls[0].target, gl::kTextureBuffer);
    EXPECT_EQ(mock->tex_buffer_calls[0].internal_format, gl::kR32F);
    // テクスチャが参照するのは、float配列を転送したバッファ
    EXPECT_EQ(mock->tex_buffer_calls[0].buffer,
              mock->texture_buffer_uploads[0].buffer);
    EXPECT_NE(mock->tex_buffer_calls[0].texture, 0u);
}

// RGBA32Fでは、float 4つを1テクセルとして転送する
TEST(BufferTextureTest, Upload_Rgba32F_TransfersFourFloatsPerTexel) {
    auto mock = std::make_shared<MockOpenGL>();
    BufferTexture texture(mock);
    const auto values = MakeValues(8);

    EXPECT_TRUE(texture.Upload(values, BufferTextureFormat::kRgba32F));

    EXPECT_FALSE(texture.IsEmpty());
    ASSERT_EQ(mock->texture_buffer_uploads.size(), 1u);
    EXPECT_EQ(mock->texture_buffer_uploads[0].values, values);
    ASSERT_EQ(mock->tex_buffer_calls.size(), 1u);
    EXPECT_EQ(mock->tex_buffer_calls[0].internal_format, gl::kRgba32F);
}

// テクセル数が上限以下の場合のみ転送し、超える場合はリソースを保持しない
TEST_P(BufferTextureTexelLimitTest, Upload_TexelCountAtLimit) {
    const auto& param = GetParam();
    auto mock = std::make_shared<MockOpenGL>();
    mock->max_texture_buffer_size = param.limit;
    BufferTexture texture(mock);

    EXPECT_EQ(texture.Upload(MakeValues(param.float_count), param.format),
              param.expected);

    EXPECT_EQ(texture.IsEmpty(), !param.expected);
    EXPECT_EQ(mock->texture_buffer_uploads.size(), param.expected ? 1u : 0u);
    EXPECT_EQ(mock->generated_textures - mock->deleted_textures,
              param.expected ? 1 : 0);
    EXPECT_EQ(mock->generated_buffers - mock->deleted_buffers,
              param.expected ? 1 : 0);
}

INSTANTIATE_TEST_SUITE_P(
        BufferTexture, BufferTextureTexelLimitTest,
        ::testing::Values(
                // 境界値: R32Fでテクセル数が上限と等しい
                TexelLimitCase{BufferTextureFormat::kR32F, 3, 3, true},
                // 境界値: R32Fでテクセル数が上限を1つ超える
                TexelLimitCase{BufferTextureFormat::kR32F, 4, 3, false},
                // 境界値: RGBA32Fでテクセル数が上限と等しい
                // (float数の12は上限を超えるが、テクセル数の3で判定する)
                TexelLimitCase{BufferTextureFormat::kRgba32F, 12, 3, true},
                // 境界値: RGBA32Fでテクセル数が上限を1つ超える
                TexelLimitCase{BufferTextureFormat::kRgba32F, 16, 3, false},
                // 境界値: 上限が0の場合は1テクセルも転送できない
                TexelLimitCase{BufferTextureFormat::kR32F, 1, 0, false},
                // 境界値: 上限が1の場合は1テクセルだけ転送できる
                TexelLimitCase{BufferTextureFormat::kR32F, 1, 1, true}));



/**
 * 正常系 (退化): 転送
 */

// 空の配列は転送せず、OpenGLのリソースも作成しない
TEST(BufferTextureTest, Upload_EmptyValues) {
    auto mock = std::make_shared<MockOpenGL>();
    BufferTexture texture(mock);

    EXPECT_FALSE(texture.Upload({}, BufferTextureFormat::kR32F));

    EXPECT_TRUE(texture.IsEmpty());
    EXPECT_EQ(mock->generated_buffers, 0);
    EXPECT_EQ(mock->generated_textures, 0);
    EXPECT_TRUE(mock->tex_buffer_calls.empty());
}

// OpenGLラッパーが無い場合は、どの操作も何もせずに戻る
TEST(BufferTextureTest, Upload_NullBackend) {
    BufferTexture texture(nullptr);

    EXPECT_FALSE(texture.Upload(MakeValues(4), BufferTextureFormat::kR32F));
    EXPECT_TRUE(texture.IsEmpty());
    EXPECT_NO_THROW(texture.BindToSampler(1u, "knots", 1));
    EXPECT_NO_THROW(texture.Cleanup());
}

// 2回目の転送では、1回目のテクスチャとバッファを解放してから作り直す
TEST(BufferTextureTest, Upload_Twice_ReleasesPreviousResources) {
    auto mock = std::make_shared<MockOpenGL>();
    BufferTexture texture(mock);
    ASSERT_TRUE(texture.Upload(MakeValues(3), BufferTextureFormat::kR32F));

    const auto second = MakeValues(5);
    EXPECT_TRUE(texture.Upload(second, BufferTextureFormat::kR32F));

    EXPECT_FALSE(texture.IsEmpty());
    EXPECT_EQ(mock->deleted_textures, 1);
    EXPECT_EQ(mock->deleted_buffers, 1);
    EXPECT_EQ(mock->generated_textures, 2);
    EXPECT_EQ(mock->generated_buffers, 2);
    ASSERT_EQ(mock->texture_buffer_uploads.size(), 2u);
    EXPECT_EQ(mock->texture_buffer_uploads[1].values, second);
}

// 成功した後の転送が上限超過で失敗した場合、以前のリソースも保持しない
TEST(BufferTextureTest, Upload_FailureAfterSuccess_LeavesEmpty) {
    auto mock = std::make_shared<MockOpenGL>();
    BufferTexture texture(mock);
    ASSERT_TRUE(texture.Upload(MakeValues(3), BufferTextureFormat::kR32F));

    mock->max_texture_buffer_size = 2;
    EXPECT_FALSE(texture.Upload(MakeValues(3), BufferTextureFormat::kR32F));

    EXPECT_TRUE(texture.IsEmpty());
    EXPECT_EQ(mock->generated_textures, mock->deleted_textures);
    EXPECT_EQ(mock->generated_buffers, mock->deleted_buffers);
}

// 要素数の誤りで例外を投げる場合は、以前のリソースを保持する
TEST(BufferTextureTest, Upload_Throwing_KeepsExistingResources) {
    auto mock = std::make_shared<MockOpenGL>();
    BufferTexture texture(mock);
    ASSERT_TRUE(texture.Upload(MakeValues(4), BufferTextureFormat::kRgba32F));

    EXPECT_THROW(texture.Upload(MakeValues(5), BufferTextureFormat::kRgba32F),
                 std::invalid_argument);

    EXPECT_FALSE(texture.IsEmpty());
    EXPECT_EQ(mock->deleted_textures, 0);
    EXPECT_EQ(mock->deleted_buffers, 0);
}



/**
 * 異常系: 転送
 */

// RGBA32Fでは、要素数が4の倍数でない場合に例外を投げる
TEST(BufferTextureTest,
     Upload_ThrowsInvalidArgumentWhenSizeIsNotMultipleOfTexelSize) {
    auto mock = std::make_shared<MockOpenGL>();
    BufferTexture texture(mock);

    // 4の倍数の前後 (3と5) は例外、4の倍数 (4と8) は例外なし
    EXPECT_THROW(texture.Upload(MakeValues(3), BufferTextureFormat::kRgba32F),
                 std::invalid_argument);
    EXPECT_THROW(texture.Upload(MakeValues(5), BufferTextureFormat::kRgba32F),
                 std::invalid_argument);
    EXPECT_NO_THROW(
            texture.Upload(MakeValues(4), BufferTextureFormat::kRgba32F));
    EXPECT_NO_THROW(
            texture.Upload(MakeValues(8), BufferTextureFormat::kRgba32F));
    // R32Fは1テクセルがfloat 1つのため、どの要素数でも例外にならない
    EXPECT_NO_THROW(texture.Upload(MakeValues(5), BufferTextureFormat::kR32F));
}



/**
 * 正常系: サンプラーへの関連付け
 */

// 指定のユニットを有効にしてテクスチャをバインドし、サンプラーのuniformに
// ユニット番号を設定する
TEST_P(BufferTextureUnitTest,
       BindToSampler_BindsTextureToUnitAndSetsSamplerUniform) {
    const gl::Int unit = GetParam();
    auto mock = std::make_shared<MockOpenGL>();
    BufferTexture texture(mock);
    ASSERT_TRUE(texture.Upload(MakeValues(3), BufferTextureFormat::kR32F));
    const gl::Uint texture_id = mock->tex_buffer_calls[0].texture;
    mock->active_texture_calls.clear();
    mock->bind_texture_calls.clear();

    texture.BindToSampler(1u, "knots", unit);

    const gl::Enum expected_unit = gl::kTexture0 + static_cast<gl::Enum>(unit);
    ASSERT_EQ(mock->active_texture_calls.size(), 1u);
    EXPECT_EQ(mock->active_texture_calls[0], expected_unit);
    ASSERT_EQ(mock->bind_texture_calls.size(), 1u);
    EXPECT_EQ(mock->bind_texture_calls[0].unit, expected_unit);
    EXPECT_EQ(mock->bind_texture_calls[0].target, gl::kTextureBuffer);
    EXPECT_EQ(mock->bind_texture_calls[0].texture, texture_id);
    ASSERT_EQ(mock->last_int_by_name.count("knots"), 1u);
    EXPECT_EQ(mock->last_int_by_name.at("knots"), unit);
}

INSTANTIATE_TEST_SUITE_P(
        BufferTexture, BufferTextureUnitTest,
        ::testing::Values(
                // 境界値: バッファテクスチャに割り当てる最初のユニット
                i_graph::kFirstBufferTextureUnit,
                // 代表値: それより後ろのユニット
                i_graph::kFirstBufferTextureUnit + 3));

// リソースを保持していない場合は、テクスチャユニットにもuniformにも触れない
TEST(BufferTextureTest, BindToSampler_Empty_DoesNothing) {
    auto mock = std::make_shared<MockOpenGL>();
    const BufferTexture texture(mock);

    texture.BindToSampler(1u, "knots", i_graph::kFirstBufferTextureUnit);

    EXPECT_TRUE(mock->active_texture_calls.empty());
    EXPECT_TRUE(mock->bind_texture_calls.empty());
    EXPECT_TRUE(mock->last_int_by_name.empty());
}



/**
 * 正常系: 解放
 */

// Cleanupでテクスチャとバッファを1つずつ解放する
TEST(BufferTextureTest, Cleanup_ReleasesTextureAndBuffer) {
    auto mock = std::make_shared<MockOpenGL>();
    BufferTexture texture(mock);
    ASSERT_TRUE(texture.Upload(MakeValues(3), BufferTextureFormat::kR32F));

    texture.Cleanup();

    EXPECT_TRUE(texture.IsEmpty());
    EXPECT_EQ(mock->deleted_textures, 1);
    EXPECT_EQ(mock->deleted_buffers, 1);
}

// Cleanupを2回呼んでも、解放は1回だけ行う
TEST(BufferTextureTest, Cleanup_Twice_ReleasesOnce) {
    auto mock = std::make_shared<MockOpenGL>();
    BufferTexture texture(mock);
    ASSERT_TRUE(texture.Upload(MakeValues(3), BufferTextureFormat::kR32F));

    texture.Cleanup();
    texture.Cleanup();

    EXPECT_EQ(mock->deleted_textures, 1);
    EXPECT_EQ(mock->deleted_buffers, 1);
}

// 転送していない場合のCleanupは何も解放しない
TEST(BufferTextureTest, Cleanup_Empty_ReleasesNothing) {
    auto mock = std::make_shared<MockOpenGL>();
    BufferTexture texture(mock);

    texture.Cleanup();

    EXPECT_EQ(mock->deleted_textures, 0);
    EXPECT_EQ(mock->deleted_buffers, 0);
}

// デストラクタで保持中のリソースを解放する
TEST(BufferTextureTest, Destructor_ReleasesResources) {
    auto mock = std::make_shared<MockOpenGL>();
    {
        BufferTexture texture(mock);
        ASSERT_TRUE(texture.Upload(MakeValues(3), BufferTextureFormat::kR32F));
    }

    EXPECT_EQ(mock->deleted_textures, 1);
    EXPECT_EQ(mock->deleted_buffers, 1);
}
