#pragma once
#include "render/GlFunctions.hpp"
#include "core/Math.hpp"
#include <map>
namespace sos {
/// Owns a linked GLSL program and reports compiler and linker diagnostics.
class ShaderProgram {
    GlFunctions &gl;
    GLuint program = 0;
    mutable std::map<std::string, GLint, std::less<>> locations;
    GLint location(const char *key) const;

  public:
    ShaderProgram(GlFunctions &, const char *vertex, const char *fragment);
    ~ShaderProgram();
    ShaderProgram(const ShaderProgram &) = delete;
    ShaderProgram &operator=(const ShaderProgram &) = delete;
    void use() const {
        gl.UseProgram(program);
    }
    GLuint handle() const { return program; }
    GLint uniformLocation(const char *key) const { return location(key); }
    void bindUniformBlock(const char *blockName, GLuint binding) const;
    void integer(const char *, GLint) const;
    void uniform(const char *, Vec3) const;
    void uniform(const char *, float) const;
    void uniform(const char *, float, float) const;
    void uniform(const char *, float, float, float, float) const;
};
} // namespace sos
