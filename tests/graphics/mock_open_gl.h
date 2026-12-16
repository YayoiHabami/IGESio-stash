/**
 * @file tests/graphics/mock_open_gl.h
 * @brief IOpenGLの記録用モック (GL文脈なしで描画ロジックを検証する)
 * @author Yayoi Habami
 * @date 2026-05-29
 * @copyright 2026 Yayoi Habami
 * @note 実際のGL呼び出しは行わず、要所 (uniform設定/draw呼び出し/プログラム使用) を記録する.
 *       CreateXx/GenXxは非ゼロのIDを返し、コンパイル/リンク状態は常に成功 (gl::kTrue) とすることで、
 *       GL文脈なしで`EntityRenderer::Initialize()`や`Draw()`を通せる.
 */
#ifndef TESTS_GRAPHICS_MOCK_OPEN_GL_H_
#define TESTS_GRAPHICS_MOCK_OPEN_GL_H_

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>
#include <unordered_map>
#include <vector>

#include "igesio/graphics/core/i_open_gl.h"



namespace igesio::graphics::test {

/// @brief 描画ロジック検証用のIOpenGLモック
/// @note GL状態は変更せず、検証に使う呼び出しのみ公開メンバへ記録する.
class MockOpenGL : public IOpenGL {
 public:
    /// @brief TexBufferの呼び出し1回の引数
    struct TexBufferCall {
        /// @brief テクスチャのターゲット
        gl::Enum target;
        /// @brief テクスチャの内部フォーマット
        gl::Enum internal_format;
        /// @brief テクスチャに関連付けるバッファオブジェクトのID
        gl::Uint buffer;
        /// @brief 呼び出し時点でtargetにバインドされていたテクスチャのID
        gl::Uint texture;
    };

    /// @brief `gl::kTextureBuffer`へのBufferData 1回分の内容
    struct TextureBufferUpload {
        /// @brief 転送先のバッファオブジェクトのID
        gl::Uint buffer;
        /// @brief 転送されたfloat配列
        std::vector<float> values;
    };

    /// @brief BindTextureの呼び出し1回の内容
    struct BindTextureCall {
        /// @brief 呼び出し時点で有効なテクスチャユニット (`gl::kTexture0`基準)
        gl::Enum unit;
        /// @brief テクスチャのターゲット
        gl::Enum target;
        /// @brief バインドしたテクスチャオブジェクトのID (0は解除)
        gl::Uint texture;
    };

    /// @brief PixelStoreiの呼び出し1回の内容
    struct PixelStoreCall {
        /// @brief 設定の種類 (`gl::kPackAlignment`等)
        gl::Enum pname;
        /// @brief 設定した値
        gl::Int param;
    };

    /// @brief uniform名 -> 直近のUniformMatrix4fv値 (16要素・列優先)
    std::unordered_map<std::string, std::array<float, 16>> last_matrix_by_name;
    /// @brief uniform名 -> 直近のUniformNfv値
    std::unordered_map<std::string, std::vector<float>> last_vec_by_name;
    /// @brief UseProgramで使用されたプログラムIDの列
    std::vector<gl::Uint> used_programs;
    /// @brief LineWidthに渡された値の列
    std::vector<gl::Float> line_widths;
    /// @brief DrawArraysの呼び出し回数
    int draw_arrays_calls = 0;
    /// @brief DrawElementsの呼び出し回数
    int draw_elements_calls = 0;
    /// @brief GenVertexArraysの呼び出し回数 (描画オブジェクト生成の観測用)
    int gen_vertex_arrays_calls = 0;
    /// @brief DeleteVertexArraysの呼び出し回数 (Sweep等のGPU資源解放の観測用)
    int delete_vertex_arrays_calls = 0;
    /// @brief BufferDataの呼び出し回数 (再テッセレーションの観測用)
    int buffer_data_calls = 0;
    /// @brief DeleteTexturesの呼び出し回数 (テクスチャの解放の観測用)
    int delete_textures_calls = 0;
    /// @brief uniform名 -> 直近のUniform1i値 (サンプラーのユニット番号の観測用)
    std::unordered_map<std::string, gl::Int> last_int_by_name;
    /// @brief CreateProgramの呼び出し回数 (シェーダーのコンパイルの観測用)
    int create_program_calls = 0;
    /// @brief GenBuffersで払い出したIDの総数
    int generated_buffers = 0;
    /// @brief DeleteBuffersで解放したIDの総数
    int deleted_buffers = 0;
    /// @brief GenTexturesで払い出したIDの総数
    int generated_textures = 0;
    /// @brief DeleteTexturesで解放したIDの総数
    int deleted_textures = 0;
    /// @brief TexBufferの呼び出しの列
    std::vector<TexBufferCall> tex_buffer_calls;
    /// @brief `gl::kTextureBuffer`へのBufferDataの列
    std::vector<TextureBufferUpload> texture_buffer_uploads;
    /// @brief ActiveTextureに渡された値の列
    std::vector<gl::Enum> active_texture_calls;
    /// @brief BindTextureの呼び出しの列
    std::vector<BindTextureCall> bind_texture_calls;
    /// @brief PixelStoreiの呼び出しの列
    std::vector<PixelStoreCall> pixel_store_calls;
    /// @brief ReadPixelsの各呼び出しの時点で有効だった、行のそろえの値の列
    std::vector<gl::Int> read_pixels_pack_alignments;
    /// @brief `gl::kPackAlignment`の現在の値 (既定はOpenGLの初期値の4)
    gl::Int pack_alignment = 4;
    /// @brief 画素データを伴うTexImage2Dの各呼び出しの時点で有効だった、
    ///        行のそろえの値の列
    /// @note 領域の確保だけを行う呼び出し (画素データがnullptr) は記録しない
    std::vector<gl::Int> tex_image_unpack_alignments;
    /// @brief `gl::kUnpackAlignment`の現在の値 (既定はOpenGLの初期値の4)
    gl::Int unpack_alignment = 4;
    /// @brief ContextVersionが返すバージョン (既定は最低バージョン)
    GLVersion context_version = kMinGLVersion;
    /// @brief MaxTextureBufferSizeが返すテクセル数の上限
    /// @note 既定値は、一般的なデスクトップGPUが報告する値 (2^27)
    gl::Int max_texture_buffer_size = 1 << 27;
    /// @brief GL43が返すインターフェース (既定はnullptr: OpenGL 4.3未満の扱い)
    IOpenGL43* gl43 = nullptr;



    /**
     * コンテキストの能力 (公開メンバの値をそのまま返す)
     */

    GLVersion ContextVersion() const override { return context_version; }
    gl::Int MaxTextureBufferSize() const override {
        return max_texture_buffer_size;
    }
    IOpenGL43* GL43() override { return gl43; }



    /**
     * glUniform (1i/fv/matrixのみ記録. 他はno-op)
     */

    void Uniform1i(gl::Int location, gl::Int v0) override {
        const auto it = loc_to_name_.find(location);
        if (it != loc_to_name_.end()) last_int_by_name[it->second] = v0;
    }
    void Uniform2i(gl::Int, gl::Int, gl::Int) override {}
    void Uniform3i(gl::Int, gl::Int, gl::Int, gl::Int) override {}
    void Uniform4i(gl::Int, gl::Int, gl::Int, gl::Int, gl::Int) override {}
    void Uniform1f(gl::Int, gl::Float) override {}
    void Uniform2f(gl::Int, gl::Float, gl::Float) override {}
    void Uniform3f(gl::Int, gl::Float, gl::Float, gl::Float) override {}
    void Uniform4f(gl::Int, gl::Float, gl::Float, gl::Float, gl::Float) override {}

    void Uniform1fv(gl::Int location, gl::Sizei count, const gl::Float* value) override {
        RecordVec(location, value, count * 1);
    }
    void Uniform2fv(gl::Int location, gl::Sizei count, const gl::Float* value) override {
        RecordVec(location, value, count * 2);
    }
    void Uniform3fv(gl::Int location, gl::Sizei count, const gl::Float* value) override {
        RecordVec(location, value, count * 3);
    }
    void Uniform4fv(gl::Int location, gl::Sizei count, const gl::Float* value) override {
        RecordVec(location, value, count * 4);
    }

    void UniformMatrix2fv(gl::Int, gl::Sizei, gl::Boolean, const gl::Float*) override {}
    void UniformMatrix3fv(gl::Int, gl::Sizei, gl::Boolean, const gl::Float*) override {}
    void UniformMatrix4fv(gl::Int location, gl::Sizei, gl::Boolean,
                          const gl::Float* value) override {
        RecordMatrix(location, value);
    }

    gl::Int GetUniformLocation(gl::Uint, const gl::Char* name) override {
        return LocationOf(name);
    }



    /**
     * Shader (コンパイルは常に成功扱い)
     */

    void AttachShader(gl::Uint, gl::Uint) override {}
    void CompileShader(gl::Uint) override {}
    gl::Uint CreateShader(gl::Enum) override { return next_id_++; }
    void DeleteShader(gl::Uint) override {}
    void GetShaderInfoLog(gl::Uint, gl::Sizei, gl::Sizei* length, gl::Char*) override {
        if (length) *length = 0;
    }
    void GetShaderiv(gl::Uint, gl::Enum, gl::Int* params) override {
        if (params) *params = gl::kTrue;
    }
    void ShaderSource(gl::Uint, gl::Sizei, const gl::Char**, const gl::Int*) override {}



    /**
     * Program (リンクは常に成功扱い)
     */

    gl::Uint CreateProgram() override {
        ++create_program_calls;
        return next_id_++;
    }
    void DeleteProgram(gl::Uint) override {}
    void GetProgramInfoLog(gl::Uint, gl::Sizei, gl::Sizei* length, gl::Char*) override {
        if (length) *length = 0;
    }
    void GetProgramiv(gl::Uint, gl::Enum, gl::Int* params) override {
        if (params) *params = gl::kTrue;
    }
    void LinkProgram(gl::Uint) override {}
    void UseProgram(gl::Uint program) override { used_programs.push_back(program); }



    /**
     * Vertex Arrays
     */

    void DrawArrays(gl::Enum, gl::Int, gl::Sizei) override { ++draw_arrays_calls; }
    void EnableVertexAttribArray(gl::Uint) override {}
    void DisableVertexAttribArray(gl::Uint) override {}
    void VertexAttribPointer(gl::Uint, gl::Int, gl::Enum, gl::Boolean, gl::Sizei,
                             const void*) override {}
    void BindVertexArray(gl::Uint) override {}
    void DeleteVertexArrays(gl::Sizei, const gl::Uint*) override {
        ++delete_vertex_arrays_calls;
    }
    void GenVertexArrays(gl::Sizei n, gl::Uint* arrays) override {
        ++gen_vertex_arrays_calls;
        FillIds(n, arrays);
    }
    void PatchParameteri(gl::Enum, gl::Int) override {}



    /**
     * Buffers
     */

    void BindBuffer(gl::Enum target, gl::Uint buffer) override {
        bound_buffer_by_target_[target] = buffer;
    }
    void BindBufferBase(gl::Enum, gl::Uint, gl::Uint) override {}
    void BufferData(gl::Enum target, gl::Sizeiptr size, const void* data,
                    gl::Enum) override {
        ++buffer_data_calls;
        // バッファテクスチャ用の転送のみ、内容をfloat配列として記録する
        if (target != gl::kTextureBuffer || data == nullptr) return;
        const auto* values = static_cast<const float*>(data);
        const auto count = static_cast<std::size_t>(size) / sizeof(float);
        texture_buffer_uploads.push_back(
                {bound_buffer_by_target_[target],
                 std::vector<float>(values, values + count)});
    }
    void DeleteBuffers(gl::Sizei n, const gl::Uint*) override {
        deleted_buffers += n;
    }
    void GenBuffers(gl::Sizei n, gl::Uint* buffers) override {
        generated_buffers += n;
        FillIds(n, buffers);
    }
    void GetBufferSubData(gl::Enum, gl::Intptr, gl::Sizeiptr, void*) override {}



    /**
     * Textures
     */

    void ActiveTexture(gl::Enum texture) override {
        active_texture_ = texture;
        active_texture_calls.push_back(texture);
    }
    void BindTexture(gl::Enum target, gl::Uint texture) override {
        bound_texture_by_target_[target] = texture;
        bind_texture_calls.push_back({active_texture_, target, texture});
    }
    void DeleteTextures(gl::Sizei n, const gl::Uint*) override {
        ++delete_textures_calls;
        deleted_textures += n;
    }
    void GenerateMipmap(gl::Enum) override {}
    void GenTextures(gl::Sizei n, gl::Uint* textures) override {
        generated_textures += n;
        FillIds(n, textures);
    }
    void TexImage2D(gl::Enum, gl::Int, gl::Int, gl::Sizei, gl::Sizei, gl::Int,
                    gl::Enum, gl::Enum, const void* pixels) override {
        if (pixels == nullptr) return;
        tex_image_unpack_alignments.push_back(unpack_alignment);
    }
    void TexParameteri(gl::Enum, gl::Enum, gl::Int) override {}
    void TexBuffer(gl::Enum target, gl::Enum internal_format,
                   gl::Uint buffer) override {
        tex_buffer_calls.push_back({target, internal_format, buffer,
                                    bound_texture_by_target_[target]});
    }



    /**
     * Offscreen Rendering
     */

    void BindFramebuffer(gl::Enum, gl::Uint) override {}
    gl::Enum CheckFramebufferStatus(gl::Enum) override {
        return gl::kFramebufferComplete;
    }
    void DeleteFramebuffers(gl::Sizei, const gl::Uint*) override {}
    void GenFramebuffers(gl::Sizei n, gl::Uint* framebuffers) override {
        FillIds(n, framebuffers);
    }
    void FramebufferTexture2D(gl::Enum, gl::Enum, gl::Enum, gl::Uint, gl::Int) override {}
    gl::Enum BindRenderbuffer(gl::Enum, gl::Uint) override { return gl::kNoError; }
    void DeleteRenderbuffers(gl::Sizei, const gl::Uint*) override {}
    void GenRenderbuffers(gl::Sizei n, gl::Uint* renderbuffers) override {
        FillIds(n, renderbuffers);
    }
    void RenderbufferStorage(gl::Enum, gl::Enum, gl::Sizei, gl::Sizei) override {}
    void FramebufferRenderbuffer(gl::Enum, gl::Enum, gl::Enum, gl::Uint) override {}



    /**
     * Others
     */

    void Enable(gl::Enum) override {}
    void Disable(gl::Enum) override {}
    void BlendFunc(gl::Enum, gl::Enum) override {}
    void Clear(gl::Bitfield) override {}
    void ClearColor(gl::Float, gl::Float, gl::Float, gl::Float) override {}
    void DrawElements(gl::Enum, gl::Sizei, gl::Enum, const void*) override {
        ++draw_elements_calls;
    }
    void Viewport(gl::Int, gl::Int, gl::Sizei, gl::Sizei) override {}
    void GetIntegerv(gl::Enum pname, gl::Int* data) override {
        if (!data) return;
        // GetCurrentViewport (gl::kViewport) は4要素を要求する
        if (pname == gl::kViewport) {
            data[0] = data[1] = data[2] = data[3] = 0;
        } else if (pname == gl::kPackAlignment) {
            data[0] = pack_alignment;
        } else if (pname == gl::kUnpackAlignment) {
            data[0] = unpack_alignment;
        } else {
            data[0] = 0;
        }
    }
    void LineWidth(gl::Float width) override { line_widths.push_back(width); }
    void PointSize(gl::Float) override {}
    void PolygonOffset(gl::Float, gl::Float) override {}
    void DepthRange(gl::Double, gl::Double) override {}
    void ReadPixels(gl::Int, gl::Int, gl::Sizei, gl::Sizei, gl::Enum, gl::Enum,
                    void*) override {
        read_pixels_pack_alignments.push_back(pack_alignment);
    }
    void PixelStorei(gl::Enum pname, gl::Int param) override {
        pixel_store_calls.push_back({pname, param});
        if (pname == gl::kPackAlignment) pack_alignment = param;
        if (pname == gl::kUnpackAlignment) unpack_alignment = param;
    }
    gl::Enum GetError() override { return gl::kNoError; }



 private:
    /// @brief 次に払い出すオブジェクトID (0は無効IDのため1から開始)
    gl::Uint next_id_ = 1;
    /// @brief 次に払い出すuniform location
    gl::Int next_loc_ = 0;
    /// @brief uniform名 -> location
    std::unordered_map<std::string, gl::Int> name_to_loc_;
    /// @brief location -> uniform名 (記録時の逆引き)
    std::unordered_map<gl::Int, std::string> loc_to_name_;
    /// @brief ターゲット -> バインド中のバッファオブジェクトのID
    std::unordered_map<gl::Enum, gl::Uint> bound_buffer_by_target_;
    /// @brief ターゲット -> バインド中のテクスチャオブジェクトのID
    /// @note テクスチャユニットは区別しない (直近のBindTextureの値)
    std::unordered_map<gl::Enum, gl::Uint> bound_texture_by_target_;
    /// @brief 有効なテクスチャユニット (OpenGLの初期値はGL_TEXTURE0)
    gl::Enum active_texture_ = gl::kTexture0;

    /// @brief uniform名にlocationを採番する (既出なら同じ値を返す)
    gl::Int LocationOf(const gl::Char* name) {
        const std::string key = (name != nullptr) ? std::string(name) : std::string();
        auto it = name_to_loc_.find(key);
        if (it != name_to_loc_.end()) return it->second;
        const gl::Int loc = next_loc_++;
        name_to_loc_[key] = loc;
        loc_to_name_[loc] = key;
        return loc;
    }

    /// @brief n個のIDを非0で充填する
    void FillIds(gl::Sizei n, gl::Uint* out) {
        if (!out) return;
        for (gl::Sizei i = 0; i < n; ++i) out[i] = next_id_++;
    }

    /// @brief location -> uniform名を引いて、ベクトル値を記録する
    void RecordVec(gl::Int location, const gl::Float* value, int count) {
        if (value == nullptr || count <= 0) return;
        auto it = loc_to_name_.find(location);
        if (it == loc_to_name_.end()) return;
        last_vec_by_name[it->second] = std::vector<float>(value, value + count);
    }

    /// @brief location -> uniform名を引いて、4x4行列値を記録する
    void RecordMatrix(gl::Int location, const gl::Float* value) {
        if (value == nullptr) return;
        auto it = loc_to_name_.find(location);
        if (it == loc_to_name_.end()) return;
        std::array<float, 16> m{};
        std::copy(value, value + 16, m.begin());
        last_matrix_by_name[it->second] = m;
    }
};

}  // namespace igesio::graphics::test

#endif  // TESTS_GRAPHICS_MOCK_OPEN_GL_H_
