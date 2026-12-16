/**
 * @file entities/curves/test_conic_arc.cpp
 * @brief ConicArc (Type 104) のファクトリ関数と、点/導関数の評価のテスト
 * @author Yayoi Habami
 * @date 2026-06-05
 * @copyright 2026 Yayoi Habami
 * @note 対象: MakeConicArc / MakeEllipticArc / MakeEllipse /
 *       MakeParabolicArc / MakeHyperbolicArc
 * @note 対象: 放物線弧と双曲線弧の`TryGetPointAt` / `TryGetDerivatives`
 * @note TODO: ConicArcのコンストラクタと、楕円弧のICurve実装のテストは未整備
 * @note TODO: MakeConicArcのエラーケース (曲線種別の判別不能) は、現実装の
 *       CalculateConicTypeが全実数係数に対して値を返すため到達不能であり未作成
 */
#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <memory>
#include <string>
#include <utility>

#include "igesio/common/errors.h"
#include "igesio/numerics/core/tolerance.h"
#include "igesio/entities/curves/conic_arc.h"

namespace {

namespace i_num = igesio::numerics;
namespace i_ent = igesio::entities;
using Vector2d = igesio::Vector2d;
using Vector3d = igesio::Vector3d;
using ConicAxis = igesio::entities::ConicAxis;
using ConicType = igesio::entities::ConicType;
constexpr double kPi = igesio::kPi;
/// @brief 浮動小数点比較の許容誤差
constexpr double kTol = 1e-9;

/// @brief 有限差分で導関数を近似する際の、パラメータの刻み幅
constexpr double kDifferenceStep = 1e-5;
/// @brief 解析的な導関数と、中心差分による近似との差の許容値
/// @note 中心差分の打ち切り誤差 (刻み幅の2乗に比例) を見込んだ値
constexpr double kDifferenceTol = 1e-6;
/// @brief パラメータ範囲の外側とみなす、範囲の端からの距離
/// @note 範囲の判定に使われる許容誤差 (kGeometryTolerance = 1e-9) より
///       十分に大きい値
constexpr double kOutsideMargin = 1e-6;
/// @brief 点と導関数の検証に使う弧の、定義座標系におけるz座標
constexpr double kZt = 0.25;

/// @brief 点の2次曲線への代入残差を計算する
/// @param coeffs 2次方程式の係数 {A, B, C, D, E, F}
/// @param p 評価する点 (x, y, z_t); z成分は使用しない
/// @return 残差 Ax^2 + Bxy + Cy^2 + Dx + Ey + F (点が曲線上にあれば0)
double ConicResidual(const std::array<double, 6>& coeffs, const Vector3d& p) {
    const auto [A, B, C, D, E, F] = coeffs;
    return A * p.x() * p.x() + B * p.x() * p.y() + C * p.y() * p.y()
            + D * p.x() + E * p.y() + F;
}

/// @brief 点と導関数の評価を検証する弧
struct ArcCase {
    /// @brief テスト名に使う名前
    const char* name;
    /// @brief 弧を作成する関数
    std::shared_ptr<i_ent::ConicArc> (*make)();
};

/// @brief +X方向に開く放物線弧を作成する
/// @return y^2 = 2x (焦点距離0.5) の、y座標が-1.0〜2.0の部分. 頂点を含む
std::shared_ptr<i_ent::ConicArc> MakeParabolaAlongX() {
    return i_ent::MakeParabolicArc(0.5, -1.0, 2.0, ConicAxis::kX, kZt);
}

/// @brief +Y方向に開く放物線弧を作成する
/// @return x^2 = 4y (焦点距離1.0) の、x座標が-2.0〜1.0の部分. 頂点を含む
std::shared_ptr<i_ent::ConicArc> MakeParabolaAlongY() {
    return i_ent::MakeParabolicArc(1.0, -2.0, 1.0, ConicAxis::kY, kZt);
}

/// @brief -X方向に開く放物線弧を作成する
/// @return y^2 = -2x (焦点距離-0.5) の、y座標が1.0〜2.0の部分
std::shared_ptr<i_ent::ConicArc> MakeParabolaOpeningNegativeX() {
    return i_ent::MakeParabolicArc(-0.5, 1.0, 2.0, ConicAxis::kX, kZt);
}

/// @brief 始点のy座標が終点より大きい放物線弧を作成する
/// @return y^2 = 2x の、y座標が2.0の点から-1.0の点に向かう部分
std::shared_ptr<i_ent::ConicArc> MakeReversedParabola() {
    return i_ent::MakeParabolicArc(0.5, 2.0, -1.0, ConicAxis::kX, kZt);
}

/// @brief 横断軸がX軸の双曲線弧を作成する
/// @return x^2/4 - y^2 = 1 の+X側の枝の、パラメータが-0.5〜1.0 radの部分.
///         頂点 (2, 0) を含む
std::shared_ptr<i_ent::ConicArc> MakeHyperbolaAlongX() {
    return i_ent::MakeHyperbolicArc(2.0, 1.0, -0.5, 1.0, ConicAxis::kX, kZt);
}

/// @brief 横断軸がY軸の双曲線弧を作成する
/// @return y^2/4 - x^2 = 1 の+Y側の枝の、パラメータが-0.8〜0.6 radの部分.
///         頂点 (0, 2) を含む
std::shared_ptr<i_ent::ConicArc> MakeHyperbolaAlongY() {
    return i_ent::MakeHyperbolicArc(1.0, 2.0, -0.8, 0.6, ConicAxis::kY, kZt);
}

/// @brief 始点のパラメータが終点より大きい双曲線弧を作成する
/// @return x^2/4 - y^2 = 1 の+X側の枝の、パラメータが1.0 radの点から
///         -0.5 radの点に向かう部分
std::shared_ptr<i_ent::ConicArc> MakeReversedHyperbola() {
    return i_ent::MakeHyperbolicArc(2.0, 1.0, 1.0, -0.5, ConicAxis::kX, kZt);
}

/// @brief 弧のパラメータ範囲の内側から、検証に使うパラメータを取得する
/// @param arc 対象の弧
/// @return 範囲を4等分する3つのパラメータ (昇順)
std::array<double, 3> InteriorParameters(const i_ent::ConicArc& arc) {
    const auto range = arc.GetParameterRange();
    const double length = range[1] - range[0];
    return {range[0] + 0.25 * length, range[0] + 0.5 * length,
            range[0] + 0.75 * length};
}

/// @brief 放物線弧と双曲線弧ごとに、点と導関数の評価を検証するフィクスチャ
class ConicArcEvaluationTest : public ::testing::TestWithParam<ArcCase> {};

}  // namespace



/**
 * ファクトリ関数: MakeConicArc
 */

// 代表値: 係数・始終点・z_tが格納される
TEST(ConicArcFactoryTest, MakeConicArc_StoresCoefficientsAndPoints) {
    // 楕円 x^2/4 + y^2 = 1 (rx=2, ry=1): 係数 (ry^2, 0, rx^2, 0, 0, -rx^2*ry^2)
    const std::array<double, 6> coeffs{1.0, 0.0, 4.0, 0.0, 0.0, -4.0};
    const auto arc = i_ent::MakeConicArc(
            coeffs, Vector2d(2.0, 0.0), Vector2d(0.0, 1.0), 0.5);

    ASSERT_NE(arc, nullptr);
    EXPECT_EQ(arc->GetConicType(), ConicType::kEllipse);
    for (size_t i = 0; i < coeffs.size(); ++i) {
        EXPECT_DOUBLE_EQ(arc->ConicCoefficients()[i], coeffs[i]);
    }
    EXPECT_TRUE(i_num::IsApproxEqual(
            arc->ConicStartPoint(), Vector3d(2.0, 0.0, 0.5)));
    EXPECT_TRUE(i_num::IsApproxEqual(
            arc->ConicTerminatePoint(), Vector3d(0.0, 1.0, 0.5)));
    EXPECT_TRUE(arc->IsValid());
}

// 代表値: Form番号 (曲線種別) が係数から自動決定される
TEST(ConicArcFactoryTest, MakeConicArc_AutoDetectsFormNumber) {
    // 双曲線 x^2/4 - y^2 = 1: q2 = AC < 0 → kHyperbola
    const auto hyperbola = i_ent::MakeConicArc(
            {1.0, 0.0, -4.0, 0.0, 0.0, -4.0}, Vector2d(2.0, 0.0),
            Vector2d(2.0 / std::cos(1.0), std::tan(1.0)));
    EXPECT_EQ(hyperbola->GetConicType(), ConicType::kHyperbola);

    // 放物線 y^2 = 2x: q2 = 0 → kParabola
    const auto parabola = i_ent::MakeConicArc(
            {0.0, 0.0, 1.0, -2.0, 0.0, 0.0},
            Vector2d(0.5, -1.0), Vector2d(2.0, 2.0));
    EXPECT_EQ(parabola->GetConicType(), ConicType::kParabola);
}



/**
 * ファクトリ関数: MakeEllipticArc / MakeEllipse
 */

// 代表値: 半径・始終角の点・z_tが格納される
TEST(ConicArcFactoryTest, MakeEllipticArc_StoresRadiiAndAngles) {
    const auto arc = i_ent::MakeEllipticArc(
            2.0, 1.0, kPi / 6.0, 2.0 * kPi / 3.0, 0.5);

    ASSERT_NE(arc, nullptr);
    EXPECT_EQ(arc->GetConicType(), ConicType::kEllipse);
    const auto [rx, ry] = arc->EllipseRadii();
    EXPECT_NEAR(rx, 2.0, kTol);
    EXPECT_NEAR(ry, 1.0, kTol);
    EXPECT_TRUE(i_num::IsApproxEqual(
            arc->ConicStartPoint(),
            Vector3d(2.0 * std::cos(kPi / 6.0), std::sin(kPi / 6.0), 0.5),
            kTol));
    EXPECT_TRUE(i_num::IsApproxEqual(
            arc->ConicTerminatePoint(),
            Vector3d(2.0 * std::cos(2.0 * kPi / 3.0),
                     std::sin(2.0 * kPi / 3.0), 0.5),
            kTol));
    EXPECT_NEAR(arc->EllipseStartAngle(), kPi / 6.0, kTol);
    EXPECT_NEAR(arc->EllipseEndAngle(), 2.0 * kPi / 3.0, kTol);
    EXPECT_FALSE(arc->IsClosed());
    EXPECT_TRUE(arc->IsValid());
}

// 代表値: 負角度の指定でも始角の点から反時計回りの弧になる
TEST(ConicArcFactoryTest, MakeEllipticArc_NegativeAnglesYieldCcwArc) {
    const auto arc = i_ent::MakeEllipticArc(2.0, 1.0, -kPi / 2.0, kPi / 2.0);

    // 始点(0,-ry)から終点(0,ry)まで反時計回り (+X側を通る半周)
    EXPECT_TRUE(i_num::IsApproxEqual(
            arc->ConicStartPoint(), Vector3d(0.0, -1.0, 0.0), kTol));
    EXPECT_TRUE(i_num::IsApproxEqual(
            arc->ConicTerminatePoint(), Vector3d(0.0, 1.0, 0.0), kTol));
    const auto range = arc->GetParameterRange();
    EXPECT_NEAR(range[1] - range[0], kPi, kTol);
}

// 境界/縮退: 同角度 → 閉じた楕円 (範囲幅2π)
TEST(ConicArcFactoryTest, MakeEllipticArc_EqualAnglesYieldClosedEllipse) {
    const auto arc = i_ent::MakeEllipticArc(2.0, 1.0, kPi / 4.0, kPi / 4.0);
    EXPECT_TRUE(arc->IsClosed());
    const auto range = arc->GetParameterRange();
    EXPECT_NEAR(range[1] - range[0], 2.0 * kPi, kTol);
}

// エラー+境界精度: 半径の検証はIsApproxZero (kParameterTolerance≈2.22e-14)
TEST(ConicArcFactoryTest,
     MakeEllipticArc_ThrowsEntityValueErrorWhenRadiusNearZero) {
    // 許容誤差の内側 → throw
    EXPECT_THROW(i_ent::MakeEllipticArc(1e-15, 1.0, 0.0, kPi),
                 igesio::EntityValueError);
    EXPECT_THROW(i_ent::MakeEllipticArc(1.0, 1e-15, 0.0, kPi),
                 igesio::EntityValueError);
    // 許容誤差のすぐ外 → 受理
    EXPECT_NO_THROW(i_ent::MakeEllipticArc(1e-12, 1.0, 0.0, kPi));
}

// 代表値/縮退: 閉じた楕円が生成される
TEST(ConicArcFactoryTest, MakeEllipse_CreatesClosedEllipse) {
    const auto ellipse = i_ent::MakeEllipse(3.0, 1.5, -1.0);

    ASSERT_NE(ellipse, nullptr);
    EXPECT_TRUE(ellipse->IsClosed());
    const auto [rx, ry] = ellipse->EllipseRadii();
    EXPECT_NEAR(rx, 3.0, kTol);
    EXPECT_NEAR(ry, 1.5, kTol);
    // 始終点は一致し、(rx, 0, z_t) に置かれる
    EXPECT_TRUE(i_num::IsApproxEqual(
            ellipse->ConicStartPoint(), Vector3d(3.0, 0.0, -1.0), kTol));
    EXPECT_TRUE(i_num::IsApproxEqual(
            ellipse->ConicStartPoint(), ellipse->ConicTerminatePoint(), kTol));
    const auto range = ellipse->GetParameterRange();
    EXPECT_NEAR(range[1] - range[0], 2.0 * kPi, kTol);
}

// エラー透過: 半径0 → EntityValueError
TEST(ConicArcFactoryTest,
     MakeEllipse_ThrowsEntityValueErrorWhenRadiusNearZero) {
    EXPECT_THROW(i_ent::MakeEllipse(0.0, 1.0), igesio::EntityValueError);
    EXPECT_THROW(i_ent::MakeEllipse(1.0, 0.0), igesio::EntityValueError);
}



/**
 * ファクトリ関数: MakeParabolicArc
 */

// 代表値 (kX): 標準形の係数・端点が格納され、tが曲線パラメータとして復元される
TEST(ConicArcFactoryTest, MakeParabolicArc_AxisXStoresCanonicalCoefficients) {
    // y^2 = 2x (p=0.5)、tはy座標
    const auto arc = i_ent::MakeParabolicArc(0.5, -1.0, 2.0);

    ASSERT_NE(arc, nullptr);
    EXPECT_EQ(arc->GetConicType(), ConicType::kParabola);
    const std::array<double, 6> expected{0.0, 0.0, 1.0, -2.0, 0.0, 0.0};
    for (size_t i = 0; i < expected.size(); ++i) {
        EXPECT_DOUBLE_EQ(arc->ConicCoefficients()[i], expected[i]);
    }
    EXPECT_TRUE(i_num::IsApproxEqual(
            arc->ConicStartPoint(), Vector3d(0.5, -1.0, 0.0), kTol));
    EXPECT_TRUE(i_num::IsApproxEqual(
            arc->ConicTerminatePoint(), Vector3d(2.0, 2.0, 0.0), kTol));
    EXPECT_NEAR(ConicResidual(arc->ConicCoefficients(),
                              arc->ConicStartPoint()), 0.0, kTol);

    // ファクトリのtが曲線パラメータとして復元される
    const auto range = arc->GetParameterRange();
    EXPECT_NEAR(range[0], -1.0, kTol);
    EXPECT_NEAR(range[1], 2.0, kTol);
    EXPECT_TRUE(arc->IsValid());
}

// 代表値 (kY): 標準形の係数・端点が格納され、tが曲線パラメータとして復元される
TEST(ConicArcFactoryTest, MakeParabolicArc_AxisYStoresCanonicalCoefficients) {
    // x^2 = 4y (p=1)、tはx座標
    const auto arc = i_ent::MakeParabolicArc(1.0, 0.0, 2.0, ConicAxis::kY);

    EXPECT_EQ(arc->GetConicType(), ConicType::kParabola);
    const std::array<double, 6> expected{1.0, 0.0, 0.0, 0.0, -4.0, 0.0};
    for (size_t i = 0; i < expected.size(); ++i) {
        EXPECT_DOUBLE_EQ(arc->ConicCoefficients()[i], expected[i]);
    }
    EXPECT_TRUE(i_num::IsApproxEqual(
            arc->ConicStartPoint(), Vector3d(0.0, 0.0, 0.0), kTol));
    EXPECT_TRUE(i_num::IsApproxEqual(
            arc->ConicTerminatePoint(), Vector3d(2.0, 1.0, 0.0), kTol));
    const auto range = arc->GetParameterRange();
    EXPECT_NEAR(range[0], 0.0, kTol);
    EXPECT_NEAR(range[1], 2.0, kTol);
}

// 代表値: 負の焦点距離では-X方向に開く放物線になる
TEST(ConicArcFactoryTest,
     MakeParabolicArc_NegativeFocalDistanceOpensNegativeDirection) {
    // y^2 = -2x (p=-0.5)
    const auto arc = i_ent::MakeParabolicArc(-0.5, 1.0, 2.0);

    EXPECT_EQ(arc->GetConicType(), ConicType::kParabola);
    EXPECT_LT(arc->ConicStartPoint().x(), 0.0);
    EXPECT_LT(arc->ConicTerminatePoint().x(), 0.0);
    EXPECT_NEAR(ConicResidual(arc->ConicCoefficients(),
                              arc->ConicStartPoint()), 0.0, kTol);
    EXPECT_NEAR(ConicResidual(arc->ConicCoefficients(),
                              arc->ConicTerminatePoint()), 0.0, kTol);
}

// 境界: t_start > t_endの指定も受理され、入力の順序のまま格納される
TEST(ConicArcFactoryTest, MakeParabolicArc_AcceptsReversedParameterOrder) {
    const auto arc = i_ent::MakeParabolicArc(0.5, 2.0, -1.0);
    EXPECT_TRUE(i_num::IsApproxEqual(
            arc->ConicStartPoint(), Vector3d(2.0, 2.0, 0.0), kTol));
    EXPECT_TRUE(i_num::IsApproxEqual(
            arc->ConicTerminatePoint(), Vector3d(0.5, -1.0, 0.0), kTol));
}

// エラー+境界精度: 焦点距離がkGeometryTolerance (1e-9) の内側→throw、すぐ外→受理
TEST(ConicArcFactoryTest,
     MakeParabolicArc_ThrowsEntityValueErrorWhenFocalDistanceNearZero) {
    EXPECT_THROW(i_ent::MakeParabolicArc(1e-10, 0.0, 1.0),
                 igesio::EntityValueError);
    EXPECT_NO_THROW(i_ent::MakeParabolicArc(1e-8, 0.0, 1e-3));
}

// エラー+境界精度: t_start≈t_end (差がkGeometryToleranceの内側) → throw
TEST(ConicArcFactoryTest,
     MakeParabolicArc_ThrowsEntityValueErrorWhenParametersEqual) {
    EXPECT_THROW(i_ent::MakeParabolicArc(0.5, 1.0, 1.0),
                 igesio::EntityValueError);
    EXPECT_THROW(i_ent::MakeParabolicArc(0.5, 1.0, 1.0 + 1e-10),
                 igesio::EntityValueError);
    // 差が許容誤差のすぐ外 → 受理
    EXPECT_NO_THROW(i_ent::MakeParabolicArc(0.5, 1.0, 1.0 + 1e-8));
}



/**
 * ファクトリ関数: MakeHyperbolicArc
 */

// 代表値 (kX): 標準形の係数・端点が格納され、tが曲線パラメータとして復元される
TEST(ConicArcFactoryTest, MakeHyperbolicArc_AxisXStoresCanonicalCoefficients) {
    // x^2/4 - y^2 = 1 (a=2, b=1) の+X枝
    const auto arc = i_ent::MakeHyperbolicArc(2.0, 1.0, -0.5, 1.0);

    ASSERT_NE(arc, nullptr);
    EXPECT_EQ(arc->GetConicType(), ConicType::kHyperbola);
    const std::array<double, 6> expected{1.0, 0.0, -4.0, 0.0, 0.0, -4.0};
    for (size_t i = 0; i < expected.size(); ++i) {
        EXPECT_DOUBLE_EQ(arc->ConicCoefficients()[i], expected[i]);
    }
    // 始終点 C(t) = (a*sec(t), b*tan(t))
    EXPECT_TRUE(i_num::IsApproxEqual(
            arc->ConicStartPoint(),
            Vector3d(2.0 / std::cos(-0.5), std::tan(-0.5), 0.0), kTol));
    EXPECT_TRUE(i_num::IsApproxEqual(
            arc->ConicTerminatePoint(),
            Vector3d(2.0 / std::cos(1.0), std::tan(1.0), 0.0), kTol));
    EXPECT_NEAR(ConicResidual(arc->ConicCoefficients(),
                              arc->ConicStartPoint()), 0.0, kTol);

    // ファクトリのtが曲線パラメータとして復元される
    const auto range = arc->GetParameterRange();
    EXPECT_NEAR(range[0], -0.5, kTol);
    EXPECT_NEAR(range[1], 1.0, kTol);
    EXPECT_FALSE(arc->IsClosed());
    EXPECT_TRUE(arc->IsValid());
}

// 代表値 (kY): 標準形の係数・端点が格納され、tが曲線パラメータとして復元される
TEST(ConicArcFactoryTest, MakeHyperbolicArc_AxisYStoresCanonicalCoefficients) {
    // y^2/4 - x^2 = 1 (a=1, b=2) の+Y枝
    const auto arc = i_ent::MakeHyperbolicArc(
            1.0, 2.0, 0.2, 1.2, ConicAxis::kY);

    EXPECT_EQ(arc->GetConicType(), ConicType::kHyperbola);
    const std::array<double, 6> expected{-4.0, 0.0, 1.0, 0.0, 0.0, -4.0};
    for (size_t i = 0; i < expected.size(); ++i) {
        EXPECT_DOUBLE_EQ(arc->ConicCoefficients()[i], expected[i]);
    }
    // 始終点 C(t) = (a*tan(t), b*sec(t))
    EXPECT_TRUE(i_num::IsApproxEqual(
            arc->ConicStartPoint(),
            Vector3d(std::tan(0.2), 2.0 / std::cos(0.2), 0.0), kTol));
    const auto range = arc->GetParameterRange();
    EXPECT_NEAR(range[0], 0.2, kTol);
    EXPECT_NEAR(range[1], 1.2, kTol);
}

// エラー+境界精度: 半軸長がkGeometryTolerance (1e-9) 以下は正とみなされない
TEST(ConicArcFactoryTest,
     MakeHyperbolicArc_ThrowsEntityValueErrorWhenSemiAxisNotPositive) {
    EXPECT_THROW(i_ent::MakeHyperbolicArc(1e-10, 1.0, 0.1, 0.5),
                 igesio::EntityValueError);
    EXPECT_THROW(i_ent::MakeHyperbolicArc(1.0, 1e-10, 0.1, 0.5),
                 igesio::EntityValueError);
    EXPECT_THROW(i_ent::MakeHyperbolicArc(1.0, -1.0, 0.1, 0.5),
                 igesio::EntityValueError);
    // 許容誤差のすぐ外 → 受理
    EXPECT_NO_THROW(i_ent::MakeHyperbolicArc(1e-8, 1.0, 0.1, 0.5));
}

// エラー+境界精度: |t|がπ/2に達する場合は棄却され、すぐ内側は受理される
TEST(ConicArcFactoryTest,
     MakeHyperbolicArc_ThrowsEntityValueErrorWhenParameterReachesHalfPi) {
    EXPECT_THROW(i_ent::MakeHyperbolicArc(2.0, 1.0, 0.0, kPi / 2.0),
                 igesio::EntityValueError);
    EXPECT_THROW(i_ent::MakeHyperbolicArc(2.0, 1.0, -kPi / 2.0, 0.0),
                 igesio::EntityValueError);
    EXPECT_NO_THROW(i_ent::MakeHyperbolicArc(2.0, 1.0, 0.0,
                                             kPi / 2.0 - 1e-6));
}

// エラー+境界精度: t_start≈t_end (差がkGeometryToleranceの内側) → throw
TEST(ConicArcFactoryTest,
     MakeHyperbolicArc_ThrowsEntityValueErrorWhenParametersEqual) {
    EXPECT_THROW(i_ent::MakeHyperbolicArc(2.0, 1.0, 0.5, 0.5),
                 igesio::EntityValueError);
    EXPECT_THROW(i_ent::MakeHyperbolicArc(2.0, 1.0, 0.5, 0.5 + 1e-10),
                 igesio::EntityValueError);
    EXPECT_NO_THROW(i_ent::MakeHyperbolicArc(2.0, 1.0, 0.5, 0.5 + 1e-8));
}



/**
 * ICurve実装: 放物線弧と双曲線弧に共通する性質
 */

// 範囲の両端の点は、格納されている始点と終点に一致する
TEST_P(ConicArcEvaluationTest, TryGetPointAt_RangeEnds) {
    const auto arc = GetParam().make();
    const auto range = arc->GetParameterRange();

    const auto start = arc->TryGetPointAt(range[0]);
    const auto end = arc->TryGetPointAt(range[1]);

    ASSERT_TRUE(start.has_value());
    ASSERT_TRUE(end.has_value());
    EXPECT_TRUE(i_num::IsApproxEqual(*start, arc->ConicStartPoint(), kTol));
    EXPECT_TRUE(i_num::IsApproxEqual(*end, arc->ConicTerminatePoint(), kTol));
}

// 範囲の内側の点は、2次曲線の方程式を満たし、z座標がz_tになる
TEST_P(ConicArcEvaluationTest, TryGetPointAt_InteriorPointsLieOnConic) {
    const auto arc = GetParam().make();

    for (const double t : InteriorParameters(*arc)) {
        const auto point = arc->TryGetPointAt(t);

        ASSERT_TRUE(point.has_value()) << "t=" << t;
        EXPECT_NEAR(ConicResidual(arc->ConicCoefficients(), *point), 0.0, kTol)
                << "t=" << t;
        EXPECT_NEAR(point->z(), kZt, kTol) << "t=" << t;
    }
}

// 1階と2階の導関数は、点と1階導関数の中心差分に一致する
TEST_P(ConicArcEvaluationTest, TryGetDerivatives_MatchCentralDifferences) {
    const auto arc = GetParam().make();

    for (const double t : InteriorParameters(*arc)) {
        const auto at = arc->TryGetDerivatives(t, 2);
        const auto ahead = arc->TryGetDerivatives(t + kDifferenceStep, 1);
        const auto behind = arc->TryGetDerivatives(t - kDifferenceStep, 1);

        ASSERT_TRUE(at.has_value()) << "t=" << t;
        ASSERT_TRUE(ahead.has_value()) << "t=" << t;
        ASSERT_TRUE(behind.has_value()) << "t=" << t;
        const Vector3d first =
                ((*ahead)[0] - (*behind)[0]) / (2.0 * kDifferenceStep);
        const Vector3d second =
                ((*ahead)[1] - (*behind)[1]) / (2.0 * kDifferenceStep);
        EXPECT_TRUE(i_num::IsApproxEqual((*at)[1], first, kDifferenceTol))
                << "t=" << t;
        EXPECT_TRUE(i_num::IsApproxEqual((*at)[2], second, kDifferenceTol))
                << "t=" << t;
    }
}

// 範囲の端のすぐ外側では値が得られず、端では得られる
TEST_P(ConicArcEvaluationTest, TryGetPointAt_OutOfRange) {
    const auto arc = GetParam().make();
    const auto range = arc->GetParameterRange();

    EXPECT_FALSE(arc->TryGetPointAt(range[0] - kOutsideMargin).has_value());
    EXPECT_FALSE(arc->TryGetPointAt(range[1] + kOutsideMargin).has_value());
    EXPECT_TRUE(arc->TryGetPointAt(range[0]).has_value());
    EXPECT_TRUE(arc->TryGetPointAt(range[1]).has_value());
}

INSTANTIATE_TEST_SUITE_P(
        ConicArc, ConicArcEvaluationTest,
        ::testing::Values(
                // 放物線 (対称軸がX軸): 頂点を含む
                ArcCase{"ParabolaAlongX", &MakeParabolaAlongX},
                // 放物線 (対称軸がY軸): 頂点を含む
                ArcCase{"ParabolaAlongY", &MakeParabolaAlongY},
                // 放物線: 焦点距離が負で、-X方向に開く
                ArcCase{"ParabolaOpeningNegativeX",
                        &MakeParabolaOpeningNegativeX},
                // 放物線: 始点のパラメータが終点より大きい
                ArcCase{"ReversedParabola", &MakeReversedParabola},
                // 双曲線 (横断軸がX軸): 頂点を含む
                ArcCase{"HyperbolaAlongX", &MakeHyperbolaAlongX},
                // 双曲線 (横断軸がY軸): 頂点を含む
                ArcCase{"HyperbolaAlongY", &MakeHyperbolaAlongY},
                // 双曲線: 始点のパラメータが終点より大きい
                ArcCase{"ReversedHyperbola", &MakeReversedHyperbola}),
        [](const ::testing::TestParamInfo<ArcCase>& info) {
            return std::string(info.param.name);
        });



/**
 * ICurve実装: 放物線弧の点と導関数
 */

// 代表値 (対称軸がX軸): C(t) = (t^2/(4p), t) と、その2階までの導関数になる
TEST(ConicArcParabolaTest, TryGetDerivatives_AxisX) {
    // y^2 = 2x (p=0.5) では C(t) = (t^2/2, t)
    const auto arc = MakeParabolaAlongX();
    const double t = 1.5;

    const auto derivatives = arc->TryGetDerivatives(t, 2);

    ASSERT_TRUE(derivatives.has_value());
    EXPECT_TRUE(i_num::IsApproxEqual(
            (*derivatives)[0], Vector3d(t * t / 2.0, t, kZt), kTol));
    EXPECT_TRUE(i_num::IsApproxEqual(
            (*derivatives)[1], Vector3d(t, 1.0, 0.0), kTol));
    EXPECT_TRUE(i_num::IsApproxEqual(
            (*derivatives)[2], Vector3d(1.0, 0.0, 0.0), kTol));
}

// 代表値 (対称軸がY軸): C(t) = (t, t^2/(4p)) と、その2階までの導関数になる
TEST(ConicArcParabolaTest, TryGetDerivatives_AxisY) {
    // x^2 = 4y (p=1) では C(t) = (t, t^2/4)
    const auto arc = MakeParabolaAlongY();
    const double t = -1.2;

    const auto derivatives = arc->TryGetDerivatives(t, 2);

    ASSERT_TRUE(derivatives.has_value());
    EXPECT_TRUE(i_num::IsApproxEqual(
            (*derivatives)[0], Vector3d(t, t * t / 4.0, kZt), kTol));
    EXPECT_TRUE(i_num::IsApproxEqual(
            (*derivatives)[1], Vector3d(1.0, t / 2.0, 0.0), kTol));
    EXPECT_TRUE(i_num::IsApproxEqual(
            (*derivatives)[2], Vector3d(0.0, 0.5, 0.0), kTol));
}

// 境界値: 0階だけを要求した場合も、曲線上の点が得られる
TEST(ConicArcParabolaTest, TryGetDerivatives_ZerothOrderOnly) {
    const auto arc = MakeParabolaAlongX();
    const double t = 1.5;

    const auto derivatives = arc->TryGetDerivatives(t, 0);

    ASSERT_TRUE(derivatives.has_value());
    EXPECT_TRUE(i_num::IsApproxEqual(
            (*derivatives)[0], Vector3d(t * t / 2.0, t, kZt), kTol));
}

// 境界値: 3階の導関数はゼロになり、2階までの値は変わらない
TEST(ConicArcParabolaTest, TryGetDerivatives_ThirdOrderIsZero) {
    const auto arc = MakeParabolaAlongX();

    const auto derivatives = arc->TryGetDerivatives(1.5, 3);

    ASSERT_TRUE(derivatives.has_value());
    EXPECT_TRUE(i_num::IsApproxEqual(
            (*derivatives)[2], Vector3d(1.0, 0.0, 0.0), kTol));
    EXPECT_TRUE(i_num::IsApproxEqual(
            (*derivatives)[3], Vector3d(0.0, 0.0, 0.0), kTol));
}

// 退化: 頂点 (t=0) では点が原点になり、接線が対称軸に垂直になる
TEST(ConicArcParabolaTest, TryGetDerivatives_Vertex) {
    const auto arc = MakeParabolaAlongX();

    const auto derivatives = arc->TryGetDerivatives(0.0, 1);

    ASSERT_TRUE(derivatives.has_value());
    EXPECT_TRUE(i_num::IsApproxEqual(
            (*derivatives)[0], Vector3d(0.0, 0.0, kZt), kTol));
    EXPECT_TRUE(i_num::IsApproxEqual(
            (*derivatives)[1], Vector3d(0.0, 1.0, 0.0), kTol));
}



/**
 * ICurve実装: 双曲線弧の点と導関数
 */

// 代表値 (横断軸がX軸): C(t) = (a*sec(t), b*tan(t)) と、その2階までの導関数になる
TEST(ConicArcHyperbolaTest, TryGetDerivatives_AxisX) {
    // x^2/4 - y^2 = 1 (a=2, b=1)
    const auto arc = MakeHyperbolaAlongX();
    const double t = 0.6;
    const double sec_t = 1.0 / std::cos(t);
    const double tan_t = std::tan(t);

    const auto derivatives = arc->TryGetDerivatives(t, 2);

    ASSERT_TRUE(derivatives.has_value());
    EXPECT_TRUE(i_num::IsApproxEqual(
            (*derivatives)[0], Vector3d(2.0 * sec_t, tan_t, kZt), kTol));
    EXPECT_TRUE(i_num::IsApproxEqual(
            (*derivatives)[1],
            Vector3d(2.0 * sec_t * tan_t, sec_t * sec_t, 0.0), kTol));
    EXPECT_TRUE(i_num::IsApproxEqual(
            (*derivatives)[2],
            Vector3d(2.0 * sec_t * (sec_t * sec_t + tan_t * tan_t),
                     2.0 * sec_t * sec_t * tan_t, 0.0),
            kTol));
}

// 代表値 (横断軸がY軸): C(t) = (a*tan(t), b*sec(t)) と、その2階までの導関数になる
TEST(ConicArcHyperbolaTest, TryGetDerivatives_AxisY) {
    // y^2/4 - x^2 = 1 (a=1, b=2)
    const auto arc = MakeHyperbolaAlongY();
    const double t = -0.4;
    const double sec_t = 1.0 / std::cos(t);
    const double tan_t = std::tan(t);

    const auto derivatives = arc->TryGetDerivatives(t, 2);

    ASSERT_TRUE(derivatives.has_value());
    EXPECT_TRUE(i_num::IsApproxEqual(
            (*derivatives)[0], Vector3d(tan_t, 2.0 * sec_t, kZt), kTol));
    EXPECT_TRUE(i_num::IsApproxEqual(
            (*derivatives)[1],
            Vector3d(sec_t * sec_t, 2.0 * sec_t * tan_t, 0.0), kTol));
    EXPECT_TRUE(i_num::IsApproxEqual(
            (*derivatives)[2],
            Vector3d(2.0 * sec_t * sec_t * tan_t,
                     2.0 * sec_t * (sec_t * sec_t + tan_t * tan_t), 0.0),
            kTol));
}

// 境界値: 0階だけを要求した場合も、曲線上の点が得られる
TEST(ConicArcHyperbolaTest, TryGetDerivatives_ZerothOrderOnly) {
    const auto arc = MakeHyperbolaAlongX();
    const double t = 0.6;

    const auto derivatives = arc->TryGetDerivatives(t, 0);

    ASSERT_TRUE(derivatives.has_value());
    EXPECT_TRUE(i_num::IsApproxEqual(
            (*derivatives)[0],
            Vector3d(2.0 / std::cos(t), std::tan(t), kZt), kTol));
}

// 退化: 頂点 (t=0) では点が (a, 0) になり、接線が横断軸に垂直になる
TEST(ConicArcHyperbolaTest, TryGetDerivatives_Vertex) {
    const auto arc = MakeHyperbolaAlongX();

    const auto derivatives = arc->TryGetDerivatives(0.0, 1);

    ASSERT_TRUE(derivatives.has_value());
    EXPECT_TRUE(i_num::IsApproxEqual(
            (*derivatives)[0], Vector3d(2.0, 0.0, kZt), kTol));
    EXPECT_TRUE(i_num::IsApproxEqual(
            (*derivatives)[1], Vector3d(0.0, 1.0, 0.0), kTol));
}

// エラー+境界精度: 3階以上は未実装として例外になり、2階までは値が得られる
TEST(ConicArcHyperbolaTest,
     TryGetDerivatives_ThrowsNotImplementedErrorWhenOrderExceedsTwo) {
    const auto arc = MakeHyperbolaAlongX();

    EXPECT_THROW(arc->TryGetDerivatives(0.6, 3), igesio::NotImplementedError);
    EXPECT_NO_THROW(arc->TryGetDerivatives(0.6, 2));
}
