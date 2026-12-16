/**
 * @file graphics/core/buffer_texture.h
 * @brief float配列をシェーダーへ渡すためのバッファテクスチャ
 * @author Yayoi Habami
 * @date 2026-12-15
 * @copyright 2026 Yayoi Habami
 * @note バッファテクスチャは、バッファオブジェクトの内容を1次元のテクセル列として
 *       シェーダーから参照できるようにするテクスチャ. シェーダー側では
 *       `uniform samplerBuffer`として宣言し、`texelFetch(sampler, index)`で
 *       index番目のテクセルを読み出す.
 * @note テクスチャユニット0は面のテクスチャ (`textureSampler`) が使用するため、
 *       バッファテクスチャは`kFirstBufferTextureUnit`以降のユニットに割り当てる.
 */
#ifndef IGESIO_GRAPHICS_CORE_BUFFER_TEXTURE_H_
#define IGESIO_GRAPHICS_CORE_BUFFER_TEXTURE_H_

#include <memory>
#include <utility>
#include <vector>

#include "igesio/graphics/core/gl_types.h"
#include "igesio/graphics/core/i_open_gl.h"



namespace igesio::graphics {

/// @brief バッファテクスチャに割り当てる最初のテクスチャユニット番号
constexpr gl::Int kFirstBufferTextureUnit = 1;

/// @brief バッファテクスチャの1テクセルの形式
enum class BufferTextureFormat {
    /// @brief 1テクセルがfloat 1つ (GL_R32F). シェーダーでは`.r`で読み出す
    kR32F,
    /// @brief 1テクセルがfloat 4つ (GL_RGBA32F). シェーダーでは`vec4`で読み出す
    kRgba32F,
};

/// @brief float配列を保持するバッファテクスチャ
/// @note バッファオブジェクトと、それを参照するテクスチャオブジェクトの組を管理する.
///       `Upload`、`BindToSampler`、`Cleanup`はOpenGLの関数を呼ぶため、
///       コンテキストがカレントの状態で呼び出すこと.
class BufferTexture {
    /// @brief OpenGLラッパー (非所有; 生成元の描画オブジェクトと共有)
    std::shared_ptr<IOpenGL> gl_;
    /// @brief float配列を保持するバッファオブジェクト
    gl::Uint buffer_ = 0;
    /// @brief バッファオブジェクトを参照するテクスチャオブジェクト
    gl::Uint texture_ = 0;

 public:
    /// @brief コンストラクタ
    /// @param gl OpenGLラッパー
    explicit BufferTexture(std::shared_ptr<IOpenGL> gl)
            : gl_(std::move(gl)) {}

    /// @brief デストラクタ
    ~BufferTexture() { Cleanup(); }

    // コピーは禁止 (GPUリソースの二重解放を避ける)
    BufferTexture(const BufferTexture&) = delete;
    BufferTexture& operator=(const BufferTexture&) = delete;

    /// @brief float配列をGPUへ転送する
    /// @param values 転送するfloat配列 (テクセル順)
    /// @param format 1テクセルの形式
    /// @return 転送した場合はtrue. valuesが空の場合、またはテクセル数が
    ///         `IOpenGL::MaxTextureBufferSize`を超える場合はfalse
    ///         (この場合はリソースを保持しない)
    /// @throw std::invalid_argument valuesの要素数が、formatの1テクセル
    ///        あたりのfloat数の倍数でない場合
    /// @note 既存のリソースを解放してから転送する. falseを返す場合も既存の
    ///       リソースは解放される. 例外を投げる場合は既存のリソースを保持する
    bool Upload(const std::vector<float>& values, BufferTextureFormat format);

    /// @brief テクスチャユニットにバインドし、シェーダーのサンプラーに関連付ける
    /// @param shader 使用中のシェーダープログラムのID
    /// @param sampler_name シェーダーの`samplerBuffer`型uniformの名前
    /// @param unit 割り当てるテクスチャユニット番号
    ///        (`kFirstBufferTextureUnit`以降)
    /// @note アクティブなテクスチャユニットをunitに変更したまま戻る.
    ///       必要なバッファテクスチャをすべてバインドした後、呼び出し側で
    ///       `ActiveTexture(gl::kTexture0)`を呼んで元に戻すこと.
    /// @note リソースを保持していない場合は何もしない
    void BindToSampler(gl::Uint shader, const gl::Char* sampler_name,
                       gl::Int unit) const;

    /// @brief GPUリソースを解放する
    void Cleanup();

    /// @brief GPUリソースを保持していないか
    /// @return `Upload`が成功していない場合、または解放済みの場合はtrue
    bool IsEmpty() const { return texture_ == 0; }
};

}  // namespace igesio::graphics

#endif  // IGESIO_GRAPHICS_CORE_BUFFER_TEXTURE_H_
