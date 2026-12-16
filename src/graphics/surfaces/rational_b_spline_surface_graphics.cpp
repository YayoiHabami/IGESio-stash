/**
 * @file graphics/curves/rational_b_spline_surface_graphics.cpp
 * @brief RationalBSplineSurfaceの描画用クラス
 * @author Yayoi Habami
 * @date 2025-09-26
 * @copyright 2025 Yayoi Habami
 */
#include "igesio/graphics/surfaces/rational_b_spline_surface_graphics.h"

#include <memory>
#include <utility>

#include "igesio/entities/surfaces/algorithms/surface_boundary_edges.h"

#include "./../core/type_conversion_utils.h"

namespace {

using igesio::graphics::RationalBSplineSurfaceGraphics;

/// @brief u方向のノットベクトルのバッファテクスチャを割り当てる
///        テクスチャユニット番号
constexpr igesio::graphics::gl::Int kKnotsUUnit =
        igesio::graphics::kFirstBufferTextureUnit;
/// @brief v方向のノットベクトルのバッファテクスチャを割り当てる
///        テクスチャユニット番号
constexpr igesio::graphics::gl::Int kKnotsVUnit = kKnotsUUnit + 1;
/// @brief 制御点と重みのバッファテクスチャを割り当てるテクスチャユニット番号
constexpr igesio::graphics::gl::Int kControlPointsUnit = kKnotsUUnit + 2;
/// @brief 参照点のバッファテクスチャを割り当てるテクスチャユニット番号
constexpr igesio::graphics::gl::Int kReferencePointsUnit = kKnotsUUnit + 3;

}  // namespace



RationalBSplineSurfaceGraphics::RationalBSplineSurfaceGraphics(
        const std::shared_ptr<const entities::RationalBSplineSurface>& entity,
        const std::shared_ptr<IOpenGL>& gl)
        : EntityGraphics(entity, gl, ShaderId::kRationalBSplineSurface, true),
          knots_u_texture_(gl),
          knots_v_texture_(gl),
          control_with_weights_texture_(gl),
          reference_points_texture_(gl),
          edge_buffer_(gl) {
    // 同期 (CPU構築+GL転送) はレンダラのreconcile経路が駆動する (ctorでは行わない)
}

RationalBSplineSurfaceGraphics::~RationalBSplineSurfaceGraphics() {
    Cleanup();
}



/**
 * protected
 */

void RationalBSplineSurfaceGraphics::DrawImpl(
        gl::Uint shader, const std::pair<float, float>& viewport) const {
    // テッセレーションのため、参照点をシェーダーに渡す
    gl_->Uniform1i(gl_->GetUniformLocation(shader, "numRefPointsU"), 4);
    gl_->Uniform1i(gl_->GetUniformLocation(shader, "numRefPointsV"), 4);

    // NURBSのパラメータをシェーダーに渡す
    auto [degree_u, degree_v] = entity_->Degrees();
    gl_->Uniform1i(gl_->GetUniformLocation(shader, "degreeU"), degree_u);
    gl_->Uniform1i(gl_->GetUniformLocation(shader, "degreeV"), degree_v);
    auto [num_ctrl_u, num_ctrl_v] = entity_->NumControlPoints();
    gl_->Uniform1i(gl_->GetUniformLocation(shader, "numCtrlPointsU"), num_ctrl_u);
    gl_->Uniform1i(gl_->GetUniformLocation(shader, "numCtrlPointsV"), num_ctrl_v);

    // バッファテクスチャをバインドし、シェーダーのサンプラーに関連付ける.
    // ユニット0は面のテクスチャ (textureSampler) が使用するため、1番以降を使う
    knots_u_texture_.BindToSampler(shader, "knotsU", kKnotsUUnit);
    knots_v_texture_.BindToSampler(shader, "knotsV", kKnotsVUnit);
    control_with_weights_texture_.BindToSampler(
            shader, "controlPointsWithWeights", kControlPointsUnit);
    reference_points_texture_.BindToSampler(
            shader, "refPoints", kReferencePointsUnit);
    // 以降のテクスチャ操作がユニット0を対象とするよう、アクティブなユニットを戻す
    gl_->ActiveTexture(gl::kTexture0);

    gl_->Uniform2f(gl_->GetUniformLocation(shader, "paramRangeU"),
                   entity_->GetURange()[0], entity_->GetURange()[1]);
    gl_->Uniform2f(gl_->GetUniformLocation(shader, "paramRangeV"),
                   entity_->GetVRange()[0], entity_->GetVRange()[1]);

    gl_->Uniform2f(gl_->GetUniformLocation(shader, "viewportSize"),
                   viewport.first, viewport.second);

    gl_->BindVertexArray(vao_);
    gl_->DrawArrays(gl::kPatches, 0, 1);
    gl_->BindVertexArray(0);
}

void RationalBSplineSurfaceGraphics::DoSynchronize() {
    Cleanup();
    SyncTexture();

    // 境界エッジ (パラメータ矩形の4アイソ辺) を構築する.
    // テッセレーション用の参照点生成の成否に依らず構築する (ワイヤフレーム表示のため)
    const auto edges = entities::ComputeParametricSurfaceEdges(*entity_);
    edge_buffer_.Build(edges.loops);

    // TCSのため、グリッド状の参照点を用意する
    // TODO: 曲面の種類によって参照点の数を変更する
    int num_ref_points_u = 4;
    int num_ref_points_v = 4;
    reference_points_.resize(4, num_ref_points_u * num_ref_points_v);

    auto [u_start, u_end] = entity_->GetURange();
    auto [v_start, v_end] = entity_->GetVRange();

    bool success = true;
    for (int i = 0; i < num_ref_points_u; ++i) {
        // 単精度に丸めると範囲の端をわずかに超えて評価に失敗するため、倍精度で扱う
        const double u =
                u_start + (u_end - u_start) * i / (num_ref_points_u - 1);
        for (int j = 0; j < num_ref_points_v; ++j) {
            const double v =
                    v_start + (v_end - v_start) * j / (num_ref_points_v - 1);
            auto point = entity_->TryGetDefinedPointAt(u, v);
            if (!point) {
                success = false;
                break;
            }
            reference_points_.block<3, 1>(0, i * num_ref_points_v + j) = (*point).cast<float>();
        }
        if (!success) break;
    }

    // 参照点の取得/生成に失敗した場合は描画しない
    if (!success) {
        reference_points_.resize(NoChange, 0);
        return;
    } else if (reference_points_.cols() == 0) {
        return;
    }
    // 制御点と重みを、1テクセルが (x, y, z, 重み) の配列にまとめる.
    // RGBA32Fのバッファテクスチャとして転送するため、4xNの行列に変換する
    MatrixXf control_with_weights(4, entity_->ControlPoints().cols());
    control_with_weights.block(0, 0, 3, control_with_weights.cols()) =
            entity_->ControlPoints().cast<float>();
    control_with_weights.conservativeResize(4, NoChange);

    // 重みの並びと制御点の並びが異なるため、重みを正しい位置にコピーする
    for (int u = 0; u < entity_->NumControlPoints().first; ++u) {
        for (int v = 0; v < entity_->NumControlPoints().second; ++v) {
            auto ctrl_idx = u * entity_->NumControlPoints().second + v;
            control_with_weights(3, ctrl_idx) =
                    static_cast<float>(entity_->WeightAt(u, v));
        }
    }

    // 参照点、ノット、制御点と重みをバッファテクスチャとして転送する.
    // テクセル数が上限を超えて転送できないものがある場合は、参照点の生成に
    // 失敗した場合と同様に描画しない
    const bool uploaded =
            reference_points_texture_.Upload(
                    ConvertMatrixToFloatVector(reference_points_),
                    BufferTextureFormat::kRgba32F) &&
            knots_u_texture_.Upload(
                    ConvertToFloatVector(entity_->UKnots()),
                    BufferTextureFormat::kR32F) &&
            knots_v_texture_.Upload(
                    ConvertToFloatVector(entity_->VKnots()),
                    BufferTextureFormat::kR32F) &&
            control_with_weights_texture_.Upload(
                    ConvertMatrixToFloatVector(control_with_weights),
                    BufferTextureFormat::kRgba32F);
    if (!uploaded) {
        ReleaseParameterTextures();
        reference_points_.resize(NoChange, 0);
        return;
    }

    // テッセレーションシェーダーを使用するため、空のVAOを生成する
    gl_->GenVertexArrays(1, &vao_);

    // パッチの頂点数を1に設定
    // この設定はVAOに保存されるため、描画のたびに設定する必要はない
    gl_->PatchParameteri(gl::kPatchVertices, 1);
}

void RationalBSplineSurfaceGraphics::Cleanup() {
    EntityGraphics::Cleanup();

    ReleaseParameterTextures();

    if (reference_points_.cols() > 0) {
        reference_points_.resize(NoChange, 0);
    }

    // 境界エッジのバッファを解放
    edge_buffer_.Cleanup();
}

void RationalBSplineSurfaceGraphics::ReleaseParameterTextures() {
    knots_u_texture_.Cleanup();
    knots_v_texture_.Cleanup();
    control_with_weights_texture_.Cleanup();
    reference_points_texture_.Cleanup();
}
