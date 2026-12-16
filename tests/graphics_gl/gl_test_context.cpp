/**
 * @file tests/graphics_gl/gl_test_context.cpp
 * @brief 実OpenGLコンテキストを用いるテストのための、コンテキストの作成とフィクスチャ
 * @author Yayoi Habami
 * @date 2026-12-15
 * @copyright 2026 Yayoi Habami
 * @note プラットフォームに依らない部分を定義する. `CreateGLTestContext`は
 *       gl_test_context_glfw.cppまたはgl_test_context_cgl.cppで定義する.
 */
#include "gl_test_context.h"

#include <cstdlib>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <utility>

#include "igesio/common/errors.h"
#include "igesio/graphics/core/gl_backend.h"

namespace igesio::graphics::test {

namespace {

/// @brief glGetStringの関数ポインタ型
using GetStringFunction = const unsigned char* (*)(unsigned int);

/// @brief GL_RENDERERの値
constexpr unsigned int kGLRendererName = 0x1F01;
/// @brief GL_VERSIONの値
constexpr unsigned int kGLVersionName = 0x1F02;

/// @brief カレントコンテキストの文字列を取得する
/// @param loader OpenGL関数のローダ
/// @param name 取得する文字列の種類 (GL_VERSION等)
/// @return 取得できなかった場合は空文字列
std::string GetGLString(const GLProcLoader loader, const unsigned int name) {
    if (loader == nullptr) return {};

    const auto get_string =
            reinterpret_cast<GetStringFunction>(loader("glGetString"));
    if (get_string == nullptr) return {};

    const unsigned char* text = get_string(name);
    if (text == nullptr) return {};
    return std::string(reinterpret_cast<const char*>(text));
}

/// @brief コンテキストの説明を、種類ごとに1回だけ標準出力に書き出す
/// @param kind コンテキストの種類
/// @param loader OpenGL関数のローダ
/// @note CIのログから、実際に使われたドライバとバージョンを確認できるようにする
void PrintContextOnce(const ContextKind kind, const GLProcLoader loader) {
    static std::set<ContextKind> printed;
    if (!printed.insert(kind).second) return;

    std::cout << "[ GL context ] " << ToString(kind) << ": "
              << DescribeContext(loader) << std::endl;
}

}  // namespace



std::string ToString(const ContextKind kind) {
    switch (kind) {
        case ContextKind::kMinimum: return "Minimum";
        case ContextKind::kLatest: return "Latest";
        case ContextKind::kBelowMinimum: return "BelowMinimum";
    }
    return "Unknown";
}

GLVersion QueryContextVersion(const GLProcLoader loader) {
    // GL_VERSIONの文字列は「メジャー.マイナー」で始まる
    std::istringstream stream(GetGLString(loader, kGLVersionName));
    GLVersion version;
    char separator = '\0';
    if (!(stream >> version.major >> separator >> version.minor) ||
        separator != '.') {
        return {};
    }
    return version;
}

std::string DescribeContext(const GLProcLoader loader) {
    return "GL_VERSION=\"" + GetGLString(loader, kGLVersionName) +
           "\", GL_RENDERER=\"" + GetGLString(loader, kGLRendererName) + "\"";
}

std::string ReadEnvironmentVariable(const std::string& name) {
    const char* value = std::getenv(name.c_str());
    return (value != nullptr) ? std::string(value) : std::string();
}

bool IsGLContextRequired() {
    const std::string value =
            ReadEnvironmentVariable("IGESIO_REQUIRE_GL_CONTEXT");
    return !value.empty() && value != "0";
}



/**
 * GLContextTest
 */

bool GLContextTest::Acquire(const ContextKind kind) {
    Release();

    auto result = CreateGLTestContext(kind);
    if (result.context == nullptr) {
        ReportUnavailable("cannot create an OpenGL context (" +
                          ToString(kind) + "): " + result.failure_reason);
        return false;
    }
    context_ = std::move(result.context);
    PrintContextOnce(kind, context_->Loader());

    // 最低バージョンに満たないコンテキストではバックエンドを生成できない
    if (kind == ContextKind::kBelowMinimum) return true;

    try {
        gl_ = CreateGLBackend(context_->Loader());
    } catch (const igesio::ImplementationError& e) {
        const std::string description = DescribeContext(context_->Loader());
        Release();
        ReportUnavailable("cannot create a GL backend on the context (" +
                          description + "): " + e.what());
        return false;
    }
    return true;
}

void GLContextTest::Release() {
    gl_.reset();
    context_.reset();
}

void GLContextTest::TearDown() {
    Release();
}

GLVersion GLContextTest::ContextVersion() const {
    if (gl_ != nullptr) return gl_->ContextVersion();
    if (context_ != nullptr) return QueryContextVersion(context_->Loader());
    return {};
}

void GLContextTest::ReportUnavailable(const std::string& reason) {
    if (IsGLContextRequired()) {
        RecordFailure(reason + " (IGESIO_REQUIRE_GL_CONTEXT is set)");
    } else {
        RecordSkip(reason);
    }
}

void GLContextTest::RecordSkip(const std::string& reason) {
    GTEST_SKIP() << reason;
}

void GLContextTest::RecordFailure(const std::string& reason) {
    FAIL() << reason;
}



/**
 * GLContextKindTest
 */

void GLContextKindTest::SetUp() {
    Acquire(GetParam());
}

}  // namespace igesio::graphics::test
