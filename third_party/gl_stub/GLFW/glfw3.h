/* glfw3.h — OFFLINE TYPE-CHECK STUB for <GLFW/glfw3.h>.
 *
 * Like the GLES stub, this is used ONLY by `make check` on a headless host
 * that lacks GLFW dev headers. The real build links against -lGLFW on the
 * target desktop. It declares the subset the engine uses; no bodies, since
 * `make check` compiles to object files only.
 */
#ifndef GL_STUB_GLFW_H
#define GL_STUB_GLFW_H

typedef struct GLFWwindow GLFWwindow;
typedef struct GLFWmonitor GLFWmonitor;
typedef void (*GLFWerrorfun)(int, const char *);
typedef void (*GLADloadproc)(const char *);

#define GLFW_CLIENT_API             0x00022001
#define GLFW_OPENGL_API             0x00030001
#define GLFW_OPENGL_ES_API          0x00030002
#define GLFW_CONTEXT_VERSION_MAJOR  0x00022002
#define GLFW_CONTEXT_VERSION_MINOR  0x00022003
#define GLFW_RESIZABLE              0x00020008
#define GLFW_TRUE                   1
#define GLFW_FALSE                  0

void glfwSetErrorCallback(GLFWerrorfun cbfun);
int glfwInit(void);
void glfwWindowHint(int hint, int value);
GLFWwindow *glfwCreateWindow(int width, int height, const char *title,
                             GLFWmonitor *monitor, GLFWwindow *share);
void glfwMakeContextCurrent(GLFWwindow *window);
void glfwSwapInterval(int interval);
void glfwPollEvents(void);
int glfwWindowShouldClose(GLFWwindow *window);
void glfwSwapBuffers(GLFWwindow *window);
void glfwDestroyWindow(GLFWwindow *window);
void glfwTerminate(void);
void *glfwGetProcAddress(const char *procname);

#endif /* GL_STUB_GLFW_H */
