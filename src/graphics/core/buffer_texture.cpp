/**
 * @file graphics/core/buffer_texture.cpp
 * @brief float配列をシェーダーへ渡すためのバッファテクスチャの実装
 * @author Yayoi Habami
 * @date 2026-12-15
 * @copyright 2026 Yayoi Habami
 */
#include "igesio/graphics/core/buffer_texture.h"

#include <cstddef>
#include <stdexcept>
#include <vector>



namespace igesio::graphics {

namespace {

/// @brief 形式ごとの、1テクセルあたりのfloat数を取得する
/// @param format 1テクセルの形式
/// @return 1テクセルあたりのfloat数
constexpr std::size_t ComponentsPerTexel(const BufferTextureFormat format) {
    return (format == BufferTextureFormat::kRgba32F) ? 4 : 1;
}

/// @brief 形式を、OpenGLの内部フォーマットの定数に変換する
/// @param format 1テクセルの形式
/// @return `gl::kR32F`または`gl::kRgba32F`
constexpr gl::Enum ToInternalFormat(const BufferTextureFormat format) {
    return (format == BufferTextureFormat::kRgba32F) ? gl::kRgba32F : gl::kR32F;
}

}  // namespace



bool BufferTexture::Upload(const std::vector<float>& values,
                           const BufferTextureFormat format) {
    // 引数の検査は既存のリソースを解放する前に行う
    // (例外を投げる場合に、保持中のリソースを失わないようにするため)
    const std::size_t components = ComponentsPerTexel(format);
    if (values.size() % components != 0) {
        throw std::invalid_argument(
                "BufferTexture::Upload: the number of values must be a "
                "multiple of the number of components per texel");
    }

    Cleanup();
    if (!gl_ || values.empty()) return false;

    // テクセル数がドライバの上限を超える場合は転送しない
    // (超えた分はシェーダーから読み出せないため)
    const std::size_t texel_count = values.size() / components;
    const gl::Int max_texels = gl_->MaxTextureBufferSize();
    if (max_texels <= 0 ||
        texel_count > static_cast<std::size_t>(max_texels)) {
        return false;
    }

    gl_->GenBuffers(1, &buffer_);
    gl_->BindBuffer(gl::kTextureBuffer, buffer_);
    gl_->BufferData(gl::kTextureBuffer,
                    static_cast<gl::Sizeiptr>(values.size() * sizeof(float)),
                    values.data(), gl::kStaticDraw);

    gl_->GenTextures(1, &texture_);
    gl_->BindTexture(gl::kTextureBuffer, texture_);
    gl_->TexBuffer(gl::kTextureBuffer, ToInternalFormat(format), buffer_);

    gl_->BindTexture(gl::kTextureBuffer, 0);
    gl_->BindBuffer(gl::kTextureBuffer, 0);
    return true;
}

void BufferTexture::BindToSampler(const gl::Uint shader,
                                  const gl::Char* sampler_name,
                                  const gl::Int unit) const {
    if (!gl_ || texture_ == 0) return;

    gl_->ActiveTexture(gl::kTexture0 + static_cast<gl::Enum>(unit));
    gl_->BindTexture(gl::kTextureBuffer, texture_);
    gl_->Uniform1i(gl_->GetUniformLocation(shader, sampler_name), unit);
}

void BufferTexture::Cleanup() {
    if (!gl_) return;
    if (texture_ != 0) {
        gl_->DeleteTextures(1, &texture_);
        texture_ = 0;
    }
    if (buffer_ != 0) {
        gl_->DeleteBuffers(1, &buffer_);
        buffer_ = 0;
    }
}

}  // namespace igesio::graphics
