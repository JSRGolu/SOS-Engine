#include "render/ShaderProgram.hpp"
#include <array>
namespace sos {
namespace {
class Shader {
    GlFunctions &gl;

  public:
    GLuint id;
    Shader(GlFunctions &g, GLenum kind, const char *source) : gl(g), id(g.CreateShader(kind)) {
        gl.ShaderSource(id, 1, &source, nullptr);
        gl.CompileShader(id);
        GLint ok;
        gl.GetShaderiv(id, 0x8b81, &ok);
        if (!ok) {
            std::array<char, 4096> log{};
            gl.GetShaderInfoLog(id, log.size(), nullptr, log.data());
            gl.DeleteShader(id);
            throw std::runtime_error(log.data());
        }
    }
    ~Shader() {
        gl.DeleteShader(id);
    }
};
} // namespace
ShaderProgram::ShaderProgram(GlFunctions &g, const char *vs, const char *fs) : gl(g) {
    Shader vertex(gl, 0x8b31, vs), fragment(gl, 0x8b30, fs);
    program = gl.CreateProgram();
    gl.AttachShader(program, vertex.id);
    gl.AttachShader(program, fragment.id);
    gl.LinkProgram(program);
    GLint ok;
    gl.GetProgramiv(program, 0x8b82, &ok);
    if (!ok) {
        std::array<char, 4096> log{};
        gl.GetProgramInfoLog(program, log.size(), nullptr, log.data());
        gl.DeleteProgram(program);
        throw std::runtime_error(log.data());
    }
}
ShaderProgram::~ShaderProgram() {
    gl.DeleteProgram(program);
}
GLint ShaderProgram::location(const char *key) const {
    auto cached = locations.find(key);
    if (cached != locations.end())
        return cached->second;
    auto value = gl.GetUniformLocation(program, key);
    locations.emplace(key, value);
    return value;
}
void ShaderProgram::bindUniformBlock(const char *blockName, GLuint binding) const {
    GLuint idx = gl.GetUniformBlockIndex(program, blockName);
    if (idx != InvalidUniformBlock)
        gl.UniformBlockBinding(program, idx, binding);
}
void ShaderProgram::integer(const char *key, GLint v) const {
    gl.Uniform1i(location(key),v);
}
void ShaderProgram::uniform(const char *key, Vec3 v) const {
    gl.Uniform3f(location(key), float(v.x), float(v.y), float(v.z));
}
void ShaderProgram::uniform(const char *key, float v) const {
    gl.Uniform1f(location(key), v);
}
void ShaderProgram::uniform(const char *key, float x, float y) const {
    gl.Uniform2f(location(key), x, y);
}
void ShaderProgram::uniform(const char *key, float x, float y, float z, float w) const {
    gl.Uniform4f(location(key), x, y, z, w);
}
} // namespace sos
