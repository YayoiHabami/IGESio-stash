/**
 * @file tests/graphics/test_shader_availability.cpp
 * @brief シェーダーが要求するOpenGLバージョンと、コンテキストごとの可否の検証
 * @author Yayoi Habami
 * @date 2026-12-15
 * @copyright 2026 Yayoi Habami
 * @note テスト対象:
 *       - `ShaderInfo::min_gl_version`の既定値と、組み込みシェーダーの値
 *       - `EntityRenderer::IsShaderAvailable`
 *       - コンテキストのバージョンが要求に満たないシェーダーを、
 *         `EntityRenderer::Initialize`と`EntityRenderer::Draw`がコンパイル
 *         しないこと
 *       - 使用できないシェーダーへの差し替え (`SetShaderOverride`) を、
 *         描画時に無視すること
 * @note MockOpenGLの`context_version`でコンテキストのバージョンを切り替える.
 *       コンパイルの有無は`CreateProgram`の呼び出し回数で観測する.
 *       実際にOpenGL 4.3を要求するGLSLがOpenGL 4.1のコンテキストで例外に
 *       ならないことは、実コンテキストのテスト (tests/graphics_gl) で確認する.
 * @note ShaderRegistryに登録解除は無いため、登録は名前ごとに1回に限る.
 * @note TODO: `IsShaderAvailable`は例外を投げないため、エラーケースは無い.
 *       `SetShaderOverride`の引数の検査はtest_shader_override.cppで検証する.
 */
#include <gtest/gtest.h>

#include <memory>
#include <set>
#include <string>
#include <vector>

#include "mock_open_gl.h"

#include "igesio/common/errors.h"
#include "igesio/numerics/core/matrix.h"
#include "igesio/entities/surfaces/rational_b_spline_surface.h"
#include "igesio/models/assembly.h"
#include "igesio/models/scene.h"
#include "igesio/graphics/core/gl_types.h"
#include "igesio/graphics/renderer.h"
#include "igesio/graphics/shader_registry.h"

namespace {

namespace i_graph = igesio::graphics;
namespace i_ent = igesio::entities;
namespace i_mod = igesio::models;
namespace gl = igesio::graphics::gl;
using igesio::Vector3d;
using i_graph::GLVersion;
using i_graph::ShaderCode;
using i_graph::ShaderDrawCategory;
using i_graph::ShaderId;
using i_graph::ShaderInfo;
using i_graph::ShaderOverride;
using i_graph::ShaderRegistry;
using i_graph::test::MockOpenGL;

/// @brief OpenGL 4.3 (コンピュートシェーダー等が使える最初のバージョン)
constexpr GLVersion kGL43 = {4, 3};

/// @brief 面塗りのシェーダーを取得する (初回のみ登録)
/// @param name 一意なシェーダー名
/// @param min_gl_version 要求する最低のOpenGLバージョン
/// @return 登録済みのShaderId
/// @note MockOpenGLはコンパイルを常に成功させるため、コードはダミーでよい
ShaderId GetOrRegisterFill(const std::string& name,
                           const GLVersion min_gl_version) {
    if (const auto found = ShaderRegistry::Find(name)) return *found;
    ShaderInfo info;
    info.name = name;
    info.code = ShaderCode("void main() {}", "void main() {}");
    info.category = ShaderDrawCategory::kSurfaceFill;
    info.min_gl_version = min_gl_version;
    return ShaderRegistry::Register(info);
}

/// @brief OpenGL 4.3を要求する面塗りのシェーダーを取得する
/// @return 登録済みのShaderId
ShaderId GL43FillShader() {
    return GetOrRegisterFill("TestAvailabilityGL43Fill", kGL43);
}

/// @brief 最低バージョン (OpenGL 4.1) で使える面塗りのシェーダーを取得する
/// @return 登録済みのShaderId
ShaderId MinimumFillShader() {
    return GetOrRegisterFill("TestAvailabilityMinimumFill",
                             i_graph::kMinGLVersion);
}

/// @brief 登録済みのシェーダーのうち、指定のコンテキストでコンパイルされる数
/// @param context コンテキストのバージョン
/// @return コードを持ち、要求するバージョンがcontext以下のシェーダーの数
int CountCompilableShaders(const GLVersion context) {
    int count = 0;
    for (const auto id : ShaderRegistry::AllIds()) {
        const auto* info = ShaderRegistry::Get(id);
        if (info == nullptr || info->code.IsIncomplete()) continue;
        if (info->min_gl_version <= context) ++count;
    }
    return count;
}

/// @brief 双一次NURBS平面 (z=0、ドメイン0.0〜1.0の正方形) を作成する
/// @return 128の平面. 面塗りは`ShaderId::kRationalBSplineSurface`で描かれる
std::shared_ptr<i_ent::RationalBSplineSurface> MakePlane() {
    const std::vector<std::vector<Vector3d>> grid{
        {{0, 0, 0}, {0, 1, 0}},
        {{1, 0, 0}, {1, 1, 0}}};
    return i_ent::MakeBezierSurface(grid);
}

/// @brief 平面1つのSceneと、指定バージョンのモックで初期化したレンダラの構成
struct Fixture {
    /// @brief GLモック
    std::shared_ptr<MockOpenGL> mock = std::make_shared<MockOpenGL>();
    /// @brief ルートアセンブリ
    std::shared_ptr<i_mod::Assembly> root = i_mod::MakeAssembly();
    /// @brief シーン
    std::unique_ptr<i_mod::Scene> scene;
    /// @brief レンダラ
    std::unique_ptr<i_graph::EntityRenderer> renderer;

    /// @brief 構成を作成してレンダラを初期化する
    /// @param context モックが報告するコンテキストのバージョン
    /// @throw igesio::ImplementationError シェーダーの初期化に失敗した場合
    explicit Fixture(const GLVersion context) {
        mock->context_version = context;
        root->AddEntity(MakePlane());
        scene = std::make_unique<i_mod::Scene>(root);
        renderer = std::make_unique<i_graph::EntityRenderer>(mock);
        renderer->Initialize();
        renderer->SetScene(scene.get());
    }

    /// @brief 1回描画し、使われたプログラムIDの集合を取得する
    /// @return UseProgramに渡されたIDの集合
    std::set<gl::Uint> DrawAndCollectPrograms() {
        mock->used_programs.clear();
        renderer->Draw();
        return std::set<gl::Uint>(mock->used_programs.begin(),
                                  mock->used_programs.end());
    }
};

/// @brief 指定バージョンの構成を作成する
/// @param context モックが報告するコンテキストのバージョン
/// @return 作成した構成. シェーダーの初期化に失敗した場合はnullptr
/// @note nullptrの場合、呼び出し側は`GTEST_SKIP`すること
std::unique_ptr<Fixture> TryMakeFixture(const GLVersion context) {
    try {
        return std::make_unique<Fixture>(context);
    } catch (const igesio::ImplementationError&) {
        return nullptr;
    }
}

/// @brief バージョンの境界の入力と期待値
struct VersionCase {
    /// @brief シェーダーが要求する最低バージョン
    GLVersion required;
    /// @brief コンテキストのバージョン
    GLVersion context;
    /// @brief シェーダーを使用できるか
    bool available;
};

/// @brief バージョンの境界の検証用のフィクスチャ
class ShaderAvailabilityVersionTest
        : public ::testing::TestWithParam<VersionCase> {};

/// @brief コードを持たないシェーダーIDの検証用のフィクスチャ
class ShaderAvailabilitySentinelTest
        : public ::testing::TestWithParam<ShaderId> {};

}  // namespace



/**
 * 正常系: 要求バージョンの既定値
 */

// 何も指定しないシェーダーは、最低バージョンで使えるものとして扱う
TEST(ShaderAvailabilityTest, ShaderInfo_DefaultMinGLVersionIsMinimum) {
    const ShaderInfo info;
    EXPECT_EQ(info.min_gl_version, i_graph::kMinGLVersion);
}

// コードを持つ組み込みシェーダーは、すべて最低バージョンで使える
TEST(ShaderAvailabilityTest, BuiltinShaders_RequireOnlyMinimumVersion) {
    const std::vector<ShaderId> builtins{
        ShaderId::kGeneralCurve, ShaderId::kCircularArc, ShaderId::kEllipse,
        ShaderId::kCopiousData, ShaderId::kSegment, ShaderId::kLine,
        ShaderId::kPoint, ShaderId::kRationalBSplineCurve,
        ShaderId::kSurfaceEdge, ShaderId::kGeneralSurface,
        ShaderId::kRationalBSplineSurface};
    for (const auto id : builtins) {
        const auto* info = ShaderRegistry::Get(id);
        ASSERT_NE(info, nullptr);
        EXPECT_EQ(info->min_gl_version, i_graph::kMinGLVersion) << info->name;
    }
}



/**
 * 正常系: IsShaderAvailable
 */

// コンテキストのバージョンが、シェーダーの要求以上の場合のみ使用できる
TEST_P(ShaderAvailabilityVersionTest, IsShaderAvailable_VersionBoundary) {
    const auto& param = GetParam();
    const ShaderId shader = (param.required == kGL43) ? GL43FillShader()
                                                      : MinimumFillShader();
    auto mock = std::make_shared<MockOpenGL>();
    mock->context_version = param.context;
    const i_graph::EntityRenderer renderer(mock);

    EXPECT_EQ(renderer.IsShaderAvailable(shader), param.available);
}

INSTANTIATE_TEST_SUITE_P(
        ShaderAvailability, ShaderAvailabilityVersionTest,
        ::testing::Values(
                // 境界値: 要求4.3に対して、コンテキストが1つ古い (4.2)
                VersionCase{kGL43, {4, 2}, false},
                // 境界値: 要求4.3に対して、コンテキストがちょうど4.3
                VersionCase{kGL43, {4, 3}, true},
                // 代表値: 要求4.3に対して、コンテキストが新しい (4.6)
                VersionCase{kGL43, {4, 6}, true},
                // 代表値: 要求4.3に対して、コンテキストが最低バージョン (macOS)
                VersionCase{kGL43, {4, 1}, false},
                // 境界値: 要求4.1に対して、コンテキストがちょうど4.1
                VersionCase{i_graph::kMinGLVersion, {4, 1}, true},
                // 境界値: 要求4.1に対して、コンテキストが1つ古い (4.0)
                VersionCase{i_graph::kMinGLVersion, {4, 0}, false}));

// Initializeの前でも判定できる (OpenGLの関数を呼ばない)
TEST(ShaderAvailabilityTest, IsShaderAvailable_BeforeInitialize) {
    auto mock = std::make_shared<MockOpenGL>();
    const i_graph::EntityRenderer renderer(mock);

    EXPECT_FALSE(renderer.IsInitialized());
    EXPECT_TRUE(renderer.IsShaderAvailable(ShaderId::kGeneralCurve));
    EXPECT_EQ(mock->create_program_calls, 0);
}



/**
 * 正常系 (退化): IsShaderAvailable
 */

// GLバックエンドが未設定のレンダラでは、どのシェーダーも使用できない
TEST(ShaderAvailabilityTest, IsShaderAvailable_NoBackend) {
    const i_graph::EntityRenderer renderer;

    EXPECT_FALSE(renderer.IsShaderAvailable(ShaderId::kGeneralCurve));
    EXPECT_FALSE(renderer.IsShaderAvailable(MinimumFillShader()));
}

// コードを持たないシェーダーID (センチネル) は使用できない
TEST_P(ShaderAvailabilitySentinelTest, IsShaderAvailable_Sentinel) {
    auto mock = std::make_shared<MockOpenGL>();
    mock->context_version = {4, 6};
    const i_graph::EntityRenderer renderer(mock);

    EXPECT_FALSE(renderer.IsShaderAvailable(GetParam()));
}

INSTANTIATE_TEST_SUITE_P(
        ShaderAvailability, ShaderAvailabilitySentinelTest,
        ::testing::Values(
                // 複数のシェーダーを使う複合ノードを表すセンチネル
                ShaderId::kComposite,
                // シェーダーを使わないことを表すセンチネル
                ShaderId::kNone));

// 未登録のシェーダーIDは使用できない
TEST(ShaderAvailabilityTest, IsShaderAvailable_Unregistered) {
    auto mock = std::make_shared<MockOpenGL>();
    mock->context_version = {4, 6};
    const i_graph::EntityRenderer renderer(mock);

    EXPECT_FALSE(renderer.IsShaderAvailable(ShaderId(0x00FFFFFFu)));
}



/**
 * 正常系: コンパイルの省略 (要Initialize、失敗時はskip)
 */

// Initializeは、コンテキストのバージョンが要求に満たないシェーダーを
// コンパイルしない (例外にもしない)
TEST(ShaderAvailabilityTest, Initialize_SkipsShaderAboveContextVersion) {
    GL43FillShader();
    const auto minimum = TryMakeFixture(i_graph::kMinGLVersion);
    const auto gl43 = TryMakeFixture(kGL43);
    if (minimum == nullptr || gl43 == nullptr) {
        GTEST_SKIP() << "シェーダー初期化不可";
    }

    // コンパイルされた数は、そのコンテキストで使えるシェーダーの数と一致する
    EXPECT_EQ(minimum->mock->create_program_calls,
              CountCompilableShaders(i_graph::kMinGLVersion));
    EXPECT_EQ(gl43->mock->create_program_calls, CountCompilableShaders(kGL43));
    // OpenGL 4.3を要求するシェーダーの分だけ差がある
    EXPECT_LT(minimum->mock->create_program_calls,
              gl43->mock->create_program_calls);
}

// 使用できないシェーダーのコンパイルを、Drawのたびに試みない
TEST(ShaderAvailabilityTest, Draw_DoesNotRetryUnavailableShader) {
    GL43FillShader();
    const auto f = TryMakeFixture(i_graph::kMinGLVersion);
    if (f == nullptr) GTEST_SKIP() << "シェーダー初期化不可";
    const int after_initialize = f->mock->create_program_calls;

    f->renderer->Draw();
    f->renderer->Draw();

    EXPECT_EQ(f->mock->create_program_calls, after_initialize);
}

// Initializeの後に登録したシェーダーは、次のDrawで、使用できるコンテキストの
// レンダラだけがコンパイルする
TEST(ShaderAvailabilityTest, Draw_CompilesLateRegisteredShaderOnlyWhenAvailable) {
    const auto minimum = TryMakeFixture(i_graph::kMinGLVersion);
    const auto gl43 = TryMakeFixture(kGL43);
    if (minimum == nullptr || gl43 == nullptr) {
        GTEST_SKIP() << "シェーダー初期化不可";
    }
    const int minimum_before = minimum->mock->create_program_calls;
    const int gl43_before = gl43->mock->create_program_calls;

    // 登録解除が無いため、繰り返し実行でも未登録の名前になるよう連番を付ける
    static int serial = 0;
    GetOrRegisterFill("TestAvailabilityLateGL43_" + std::to_string(serial++),
                      kGL43);
    minimum->renderer->Draw();
    gl43->renderer->Draw();

    EXPECT_EQ(minimum->mock->create_program_calls, minimum_before);
    EXPECT_EQ(gl43->mock->create_program_calls, gl43_before + 1);
}



/**
 * 正常系: シェーダーの差し替え (要Initialize、失敗時はskip)
 */

// 使用できないシェーダーへの差し替えは、設定時点では例外にせず保持する
TEST(ShaderAvailabilityTest, SetShaderOverride_AcceptsUnavailableShader) {
    auto mock = std::make_shared<MockOpenGL>();
    i_graph::EntityRenderer renderer(mock);
    const auto base = ShaderId::kRationalBSplineSurface;
    ASSERT_FALSE(renderer.IsShaderAvailable(GL43FillShader()));

    EXPECT_NO_THROW(renderer.SetShaderOverride(
            base, ShaderOverride{GL43FillShader(), {}}));

    const auto* found = renderer.FindShaderOverride(base);
    ASSERT_NE(found, nullptr);
    EXPECT_EQ(found->shader, GL43FillShader());
}

// 差し替え先が使用できないコンテキストでは、差し替えずに元のシェーダーで描き、
// 差し替え先のsetupも呼ばない
TEST(ShaderAvailabilityTest, Draw_IgnoresUnavailableOverride) {
    const auto shader = GL43FillShader();
    const auto f = TryMakeFixture(i_graph::kMinGLVersion);
    if (f == nullptr) GTEST_SKIP() << "シェーダー初期化不可";
    const auto before = f->DrawAndCollectPrograms();

    int setup_calls = 0;
    f->renderer->SetShaderOverride(
            ShaderId::kRationalBSplineSurface,
            ShaderOverride{shader, [&](i_graph::IOpenGL&, gl::Uint) {
                               ++setup_calls;
                           }});
    const auto after = f->DrawAndCollectPrograms();

    EXPECT_EQ(after, before);
    EXPECT_EQ(setup_calls, 0);
    EXPECT_GT(f->mock->draw_arrays_calls + f->mock->draw_elements_calls, 0);
}

// 差し替え先が使用できるコンテキストでは、差し替え先のシェーダーで描き、
// setupを1回呼ぶ
TEST(ShaderAvailabilityTest, Draw_UsesOverrideWhenAvailable) {
    const auto shader = GL43FillShader();
    const auto f = TryMakeFixture(kGL43);
    if (f == nullptr) GTEST_SKIP() << "シェーダー初期化不可";
    const auto before = f->DrawAndCollectPrograms();

    int setup_calls = 0;
    gl::Uint setup_program = 0;
    f->renderer->SetShaderOverride(
            ShaderId::kRationalBSplineSurface,
            ShaderOverride{shader,
                           [&](i_graph::IOpenGL&, const gl::Uint program) {
                               ++setup_calls;
                               setup_program = program;
                           }});
    const auto after = f->DrawAndCollectPrograms();

    EXPECT_EQ(setup_calls, 1);
    EXPECT_EQ(after.count(setup_program), 1u);
    EXPECT_EQ(before.count(setup_program), 0u);
}
