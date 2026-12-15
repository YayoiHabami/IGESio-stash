/**
 * @file graphics/curves/rational_b_spline_curve_graphics.cpp
 * @brief RationalBSplineCurveの描画用クラス
 * @author Yayoi Habami
 * @date 2025-08-15
 * @copyright 2025 Yayoi Habami
 */
#include "igesio/graphics/curves/rational_b_spline_curve_graphics.h"

#include <memory>
#include <utility>
#include <vector>

#include "./../core/type_conversion_utils.h"

namespace {

using RationalBSplineCurveGraphics = igesio::graphics::RationalBSplineCurveGraphics;

/// @brief MAX_DEGREEの値 (kRationalBSplineCurveShader)
constexpr size_t kMaxDegree = 5;

/// @brief ノットベクトルのバッファテクスチャを割り当てるテクスチャユニット番号
constexpr igesio::graphics::gl::Int kKnotsUnit =
        igesio::graphics::kFirstBufferTextureUnit;
/// @brief 制御点と重みのバッファテクスチャを割り当てるテクスチャユニット番号
constexpr igesio::graphics::gl::Int kControlPointsUnit = kKnotsUnit + 1;
/// @brief 参照点のバッファテクスチャを割り当てるテクスチャユニット番号
constexpr igesio::graphics::gl::Int kReferencePointsUnit = kKnotsUnit + 2;

}  // namespace



RationalBSplineCurveGraphics::RationalBSplineCurveGraphics(
        const std::shared_ptr<const entities::RationalBSplineCurve>& entity,
        const std::shared_ptr<IOpenGL>& gl)
        : EntityGraphics(entity, gl, ShaderId::kRationalBSplineCurve, true),
          knots_texture_(gl),
          control_with_weights_texture_(gl),
          reference_points_texture_(gl) {
    // 同期 (CPU構築+GL転送) はレンダラのreconcile経路が駆動する (ctorでは行わない)
}

RationalBSplineCurveGraphics::~RationalBSplineCurveGraphics() {
    Cleanup();
}



/**
 * protected
 */

void RationalBSplineCurveGraphics::DrawImpl(
        gl::Uint shader, const std::pair<float, float>& viewport) const {
    // シェーダーのuniform変数を設定
    gl_->Uniform1i(gl_->GetUniformLocation(shader, "numRefPoints"),
                   reference_points_.cols());

    gl_->Uniform1i(gl_->GetUniformLocation(shader, "degreeT"), entity_->Degree());
    gl_->Uniform1i(gl_->GetUniformLocation(shader, "numCtrlPointsT"),
                   entity_->ControlPoints().cols());

    // バッファテクスチャをバインドし、シェーダーのサンプラーに関連付ける
    knots_texture_.BindToSampler(shader, "knotsT", kKnotsUnit);
    control_with_weights_texture_.BindToSampler(
            shader, "controlPointsWithWeightsT", kControlPointsUnit);
    reference_points_texture_.BindToSampler(
            shader, "refPoints", kReferencePointsUnit);
    // 以降のテクスチャ操作がユニット0を対象とするよう、アクティブなユニットを戻す
    gl_->ActiveTexture(gl::kTexture0);

    gl_->Uniform2f(gl_->GetUniformLocation(shader, "paramRangeT"),
                   entity_->GetParameterRange()[0], entity_->GetParameterRange()[1]);

    gl_->Uniform2f(gl_->GetUniformLocation(shader, "viewportSize"),
                   viewport.first, viewport.second);

    // 描画
    gl_->BindVertexArray(vao_);
    // 1つの頂点からなるパッチを1つ描画する
    gl_->DrawArrays(gl::kPatches, 0, 1);
    gl_->BindVertexArray(0);
}

void RationalBSplineCurveGraphics::DoSynchronize() {
    // 既存のリソースを開放
    Cleanup();

    // 参照点の作成
    // TODO: 曲線の種類によって参照点の数を変更する
    int num_ref_points = 4;
    auto [start, end] = entity_->GetParameterRange();
    reference_points_.resize(4, num_ref_points);
    for (int i = 0; i < num_ref_points; ++i) {
        auto t = start + (end - start) * i / (num_ref_points - 1);
        auto point = entity_->TryGetDefinedPointAt(t);
        if (!point) {
            // 曲線上の点が取得できない場合はエラー
            reference_points_.resize(NoChange, 0);
            break;
        }
        reference_points_.block<3, 1>(0, i) = (*point).cast<float>();
    }
    // 参照点が0の場合は描画しない
    if (reference_points_.cols() == 0) return;

    // 制御点と重みを、1テクセルが (x, y, z, 重み) の配列にまとめる
    MatrixXf control_with_weights(4, entity_->ControlPoints().cols());
    control_with_weights.block(0, 0, 3, entity_->ControlPoints().cols()) =
            entity_->ControlPoints().cast<float>();
    for (int i = 0; i < entity_->Weights().size(); ++i) {
        control_with_weights(3, i) = static_cast<float>(entity_->Weights()[i]);
    }

    // 参照点、ノット、制御点と重みをバッファテクスチャとして転送する.
    // テクセル数が上限を超えて転送できないものがある場合は描画しない
    const bool uploaded =
            reference_points_texture_.Upload(
                    ConvertMatrixToFloatVector(reference_points_),
                    BufferTextureFormat::kRgba32F) &&
            knots_texture_.Upload(
                    ConvertToFloatVector(entity_->Knots()),
                    BufferTextureFormat::kR32F) &&
            control_with_weights_texture_.Upload(
                    ConvertMatrixToFloatVector(control_with_weights),
                    BufferTextureFormat::kRgba32F);
    if (!uploaded) {
        Cleanup();
        return;
    }

    // テッセレーションシェーダーを使用するため、空のVAOを生成する
    gl_->GenVertexArrays(1, &vao_);

    // パッチの頂点数を1に設定
    // この設定はVAOに保存されるため、描画のたびに呼び出す必要はない
    gl_->PatchParameteri(gl::kPatchVertices, 1);

    if (entity_->IsClosed()) {
        draw_mode_ = gl::kLineLoop;
    } else {
        draw_mode_ = gl::kLineStrip;
    }
}

void RationalBSplineCurveGraphics::Cleanup() {
    EntityGraphics::Cleanup();

    // バッファテクスチャを解放
    knots_texture_.Cleanup();
    control_with_weights_texture_.Cleanup();
    reference_points_texture_.Cleanup();

    if (reference_points_.cols() > 0) {
        reference_points_.resize(NoChange, 0);
    }
}
