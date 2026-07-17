/* gl32.h — OFFLINE TYPE-CHECK STUB for <GLES3/gl32.h>.
 *
 * This header is NOT used by the real build (target desktops provide the
 * genuine Khronos GLES3/gl32.h, and the binary links against -lGLESv2).
 * It exists ONLY so the whole codebase can be type-checked on a headless
 * host that lacks GL dev headers (`make check`). It declares the exact
 * subset of types, constants, and functions the engine calls. Function
 * bodies are intentionally absent — `make check` compiles to object files
 * only (-c), never links.
 */
#ifndef GL_STUB_GL32_H
#define GL_STUB_GL32_H

typedef unsigned int   GLenum;
typedef unsigned char  GLboolean;
typedef unsigned int   GLbitfield;
typedef void           GLvoid;
typedef signed char    GLbyte;
typedef short          GLshort;
typedef int            GLint;
typedef unsigned char  GLubyte;
typedef unsigned int   GLuint;
typedef int            GLsizei;
typedef float          GLfloat;
typedef float          GLclampf;
typedef double         GLdouble;
typedef char           GLchar;
typedef long           GLintptr;
typedef long           GLsizeiptr;

typedef void (*GLADloadproc)(const char *name);

/* Shader / program */
#define GL_COMPUTE_SHADER            0x91B9
#define GL_COMPILE_STATUS            0x8B81
#define GL_LINK_STATUS               0x8B82
#define GL_DYNAMIC_DRAW              0x88E8
#define GL_STATIC_DRAW               0x88E4
#define GL_STREAM_READ               0x88E1
#define GL_SHADER_STORAGE_BUFFER     0x90D2
#define GL_UNIFORM_BUFFER            0x8A11
#define GL_PIXEL_PACK_BUFFER         0x88EB
#define GL_TRUE                      1
#define GL_FALSE                     0
#define GL_VERSION                   0x1F02
#define GL_NO_ERROR                  0

/* Barriers */
#define GL_SHADER_STORAGE_BARRIER_BIT       0x2000
#define GL_SHADER_IMAGE_ACCESS_BARRIER_BIT  0x00000020
#define GL_TEXTURE_FETCH_BARRIER_BIT        0x00000008
#define GL_PIXEL_BUFFER_BARRIER_BIT         0x00000080
#define GL_FRAMEBUFFER_BARRIER_BIT          0x00000040
#define GL_ALL_BARRIER_BITS                 0xFFFFFFFFu

/* Buffer mapping */
#define GL_MAP_READ_BIT             0x0001
#define GL_MAP_UNSYNCHRONIZED_BIT  0x0020
#define GL_MAX_COMPUTE_WORK_GROUP_COUNT 0x91BE

/* Pixel / texture */
#define GL_RGB                      0x1907
#define GL_RGBA                     0x1908
#define GL_RGBA8                    0x8058
#define GL_UNSIGNED_BYTE            0x1401
#define GL_TEXTURE_2D               0x0DE1
#define GL_TEXTURE0                 0x84C0
#define GL_TEXTURE_MIN_FILTER       0x2801
#define GL_TEXTURE_MAG_FILTER       0x2800
#define GL_NEAREST                  0x2600
#define GL_COLOR_BUFFER_BIT         0x00004000

/* Framebuffer */
#define GL_FRAMEBUFFER              0x8D40
#define GL_COLOR_ATTACHMENT0       0x8CE0
#define GL_FRAMEBUFFER_COMPLETE     0x8CD5

/* Image access */
#define GL_WRITE_ONLY               0x88B9
#define GL_READ_ONLY                0x88B8

void glActiveTexture(GLenum texture);
void glAttachShader(GLuint program, GLuint shader);
void glBindBuffer(GLenum target, GLuint buffer);
void glBindBufferBase(GLenum target, GLuint index, GLuint buffer);
void glBindFramebuffer(GLenum target, GLuint framebuffer);
void glBindImageTexture(GLuint unit, GLuint texture, GLint level,
                        GLboolean layered, GLint layer, GLenum access,
                        GLenum format);
void glBindTexture(GLenum target, GLuint texture);
void glBufferData(GLenum target, GLsizeiptr size, const void *data, GLenum usage);
void glBufferSubData(GLenum target, GLintptr offset, GLsizeiptr size, const void *data);
GLenum glCheckFramebufferStatus(GLenum target);
void glClear(GLbitfield mask);
void glClearColor(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha);
GLuint glCreateProgram(void);
GLuint glCreateShader(GLenum type);
void glCompileShader(GLuint shader);
void glDeleteBuffers(GLsizei n, const GLuint *buffers);
void glDeleteFramebuffers(GLsizei n, const GLuint *framebuffers);
void glFramebufferTexture2D(GLenum target, GLenum attachment, GLenum textarget,
                            GLuint texture, GLint level);
void glDeleteProgram(GLuint program);
void glDeleteShader(GLuint shader);
void glDeleteTextures(GLsizei n, const GLuint *textures);
void glDetachShader(GLuint program, GLuint shader);
void glDispatchCompute(GLuint num_groups_x, GLuint num_groups_y, GLuint num_groups_z);
void glEnable(GLenum cap);
GLenum glGetError(void);
void glFinish(void);
void glFlush(void);
void glGenBuffers(GLsizei n, GLuint *buffers);
void glGenFramebuffers(GLsizei n, GLuint *framebuffers);
void glGenTextures(GLsizei n, GLuint *textures);
GLint glGetProgramiv(GLuint program, GLenum pname, GLint *params);
void glGetProgramInfoLog(GLuint program, GLsizei bufSize, GLsizei *length, GLchar *infoLog);
void glGetShaderiv(GLuint shader, GLenum pname, GLint *params);
void glGetShaderInfoLog(GLuint shader, GLsizei bufSize, GLsizei *length, GLchar *infoLog);
const GLubyte *glGetString(GLenum name);
GLint glGetUniformLocation(GLuint program, const GLchar *name);
void glLinkProgram(GLuint program);
void *glMapBufferRange(GLenum target, GLintptr offset, GLsizeiptr length, GLbitfield access);
void glMemoryBarrier(GLbitfield barriers);
void glPixelStorei(GLenum pname, GLint param);
void glReadPixels(GLint x, GLint y, GLsizei width, GLsizei height,
                  GLenum format, GLenum type, void *pixels);
void glShaderSource(GLuint shader, GLsizei count, const GLchar *const *string,
                    const GLint *length);
void glTexImage2D(GLenum target, GLint level, GLint internalformat,
                  GLsizei width, GLsizei height, GLint border,
                  GLenum format, GLenum type, const void *pixels);
void glTexStorage2D(GLenum target, GLint levels, GLint internalformat,
                    GLsizei width, GLsizei height);
void glTexParameteri(GLenum target, GLenum pname, GLint param);
void glUniform1f(GLint location, GLfloat v0);
void glUniform1i(GLint location, GLint v0);
void glUniform1ui(GLint location, GLuint v0);
void glUniform3f(GLint location, GLfloat v0, GLfloat v1, GLfloat v2);
GLboolean glUnmapBuffer(GLenum target);
void glUseProgram(GLuint program);
void glViewport(GLint x, GLint y, GLsizei width, GLsizei height);

#endif /* GL_STUB_GL32_H */
