#pragma once
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#endif
#include <SFML/OpenGL.hpp>
#include <SFML/Window/Context.hpp>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#ifndef APIENTRY
#define APIENTRY
#endif
namespace sos {
/// The SFML context owns the procedure addresses. Construct after making it current.
class GlFunctions {
    template <class T> static T load(const char *name) {
        auto address = sf::Context::getFunction(name);
        auto bits = reinterpret_cast<std::uintptr_t>(address);
        if (!address || bits == 1 || bits == 2 || bits == 3 ||
            bits == ~static_cast<std::uintptr_t>(0)) {
            throw std::runtime_error(std::string("Missing OpenGL procedure: ") + name);
        }
        return reinterpret_cast<T>(address);
    }

  public:
#define SOS_GL(result, name, ...)                                                               \
    using name##Proc = result(APIENTRY *)(__VA_ARGS__);                                            \
    name##Proc name = load<name##Proc>("gl" #name)
    SOS_GL(void, GenFramebuffers, GLsizei, GLuint *);
    SOS_GL(void, DeleteFramebuffers, GLsizei, const GLuint *);
    SOS_GL(void, BindFramebuffer, GLenum, GLuint);
    SOS_GL(void, FramebufferTexture2D, GLenum, GLenum, GLenum, GLuint, GLint);
    SOS_GL(GLenum, CheckFramebufferStatus, GLenum);
    SOS_GL(void, ActiveTexture, GLenum);
    SOS_GL(void, Uniform1i, GLint, GLint);
    SOS_GL(void, GenVertexArrays, GLsizei, GLuint *);
    SOS_GL(void, DeleteVertexArrays, GLsizei, const GLuint *);
    SOS_GL(void, BindVertexArray, GLuint);
    SOS_GL(void, GenBuffers, GLsizei, GLuint *);
    SOS_GL(void, DeleteBuffers, GLsizei, const GLuint *);
    SOS_GL(void, BindBuffer, GLenum, GLuint);
    SOS_GL(void, BufferData, GLenum, std::ptrdiff_t, const void *, GLenum);
    SOS_GL(void, BufferSubData, GLenum, std::ptrdiff_t, std::ptrdiff_t, const void *);
    SOS_GL(void, EnableVertexAttribArray, GLuint);
    SOS_GL(void, VertexAttribPointer, GLuint, GLint, GLenum, GLboolean, GLsizei, const void *);
    SOS_GL(void, VertexAttribDivisor, GLuint, GLuint);
    SOS_GL(void, DrawArraysInstanced, GLenum, GLint, GLsizei, GLsizei);
    SOS_GL(void, DrawElementsInstanced, GLenum, GLsizei, GLenum, const void *, GLsizei);
    SOS_GL(GLuint, GetUniformBlockIndex, GLuint, const char *);
    SOS_GL(void, UniformBlockBinding, GLuint, GLuint, GLuint);
    SOS_GL(void, BindBufferBase, GLenum, GLuint, GLuint);
    SOS_GL(GLuint, CreateShader, GLenum);
    SOS_GL(void, ShaderSource, GLuint, GLsizei, const char *const *, const GLint *);
    SOS_GL(void, CompileShader, GLuint);
    SOS_GL(void, GetShaderiv, GLuint, GLenum, GLint *);
    SOS_GL(void, GetShaderInfoLog, GLuint, GLsizei, GLsizei *, char *);
    SOS_GL(void, DeleteShader, GLuint);
    SOS_GL(GLuint, CreateProgram, void);
    SOS_GL(void, AttachShader, GLuint, GLuint);
    SOS_GL(void, LinkProgram, GLuint);
    SOS_GL(void, GetProgramiv, GLuint, GLenum, GLint *);
    SOS_GL(void, GetProgramInfoLog, GLuint, GLsizei, GLsizei *, char *);
    SOS_GL(void, DeleteProgram, GLuint);
    SOS_GL(void, UseProgram, GLuint);
    SOS_GL(GLint, GetUniformLocation, GLuint, const char *);
    SOS_GL(void, Uniform3f, GLint, GLfloat, GLfloat, GLfloat);
    SOS_GL(void, Uniform1f, GLint, GLfloat);
    SOS_GL(void, Uniform2f, GLint, GLfloat, GLfloat);
    SOS_GL(void, Uniform4f, GLint, GLfloat, GLfloat, GLfloat, GLfloat);
    SOS_GL(void, DisableVertexAttribArray, GLuint);
    SOS_GL(void, VertexAttrib2f, GLuint, GLfloat, GLfloat);
    SOS_GL(void, GenerateMipmap, GLenum);
    SOS_GL(const GLubyte *, GetStringi, GLenum, GLuint);
    // Off-screen scene targets and GPU timing (core in OpenGL 3.3).
    SOS_GL(void, GenRenderbuffers, GLsizei, GLuint *);
    SOS_GL(void, DeleteRenderbuffers, GLsizei, const GLuint *);
    SOS_GL(void, BindRenderbuffer, GLenum, GLuint);
    SOS_GL(void, RenderbufferStorage, GLenum, GLenum, GLsizei, GLsizei);
    SOS_GL(void, RenderbufferStorageMultisample, GLenum, GLsizei, GLenum, GLsizei, GLsizei);
    SOS_GL(void, FramebufferRenderbuffer, GLenum, GLenum, GLenum, GLuint);
    SOS_GL(void, BlitFramebuffer, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint,
              GLbitfield, GLenum);
    SOS_GL(void, GenQueries, GLsizei, GLuint *);
    SOS_GL(void, DeleteQueries, GLsizei, const GLuint *);
    SOS_GL(void, BeginQuery, GLenum, GLuint);
    SOS_GL(void, EndQuery, GLenum);
    SOS_GL(void, GetQueryObjectui64v, GLuint, GLenum, std::uint64_t *);
#undef SOS_GL
};
inline constexpr GLenum ArrayBuffer = 0x8892, ElementArrayBuffer = 0x8893,
                        UniformBuffer = 0x8A11, StreamDraw = 0x88E0, StaticDraw = 0x88e4,
                        DynamicDraw = 0x88e8;
inline constexpr GLuint InvalidUniformBlock = 0xFFFFFFFFu;
inline constexpr GLenum FramebufferTarget = 0x8D40, ReadFramebuffer = 0x8CA8,
                        DrawFramebuffer = 0x8CA9, DrawFramebufferBinding = 0x8CA6,
                        ReadFramebufferBinding = 0x8CAA, RenderbufferTarget = 0x8D41,
                        RenderbufferBinding = 0x8CA7, ColorAttachment0 = 0x8CE0,
                        DepthAttachment = 0x8D00, FramebufferComplete = 0x8CD5,
                        DepthComponent24 = 0x81A6, Rgba16F = 0x881A, Rg16F = 0x822F, Rg = 0x8227,
                        HalfFloat = 0x140B,
                        Srgb8Alpha8 = 0x8C43, R8 = 0x8229,
                        MaxSamples = 0x8D57, ClampToEdge = 0x812F, Texture0 = 0x84C0,
                        TextureCubeMap = 0x8513, TextureCubeMapPositiveX = 0x8515,
                        TextureCubeMapSeamless = 0x884F, ClipDistance0 = 0x3000,
                        NumExtensions = 0x821D, TextureMaxAnisotropyExt = 0x84FE,
                        MaxTextureMaxAnisotropyExt = 0x84FF, TimeElapsed = 0x88BF,
                        QueryResult = 0x8866, QueryResultAvailable = 0x8867;
} // namespace sos
