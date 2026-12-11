/* SPDX-License-Identifier: GPL-3.0-or-later
 * Narrow window/input adapter for the upstream Vulkan frontend. No GLFW code.
 */
#ifndef MINES_GLFW_ADAPTER_H
#define MINES_GLFW_ADAPTER_H
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include "native_vk_loader.h"
typedef struct GLFWwindow GLFWwindow;
typedef void (*GLFWmousebuttonfun)(GLFWwindow *,int,int,int);
#define GLFW_CLIENT_API 0
#define GLFW_NO_API 0
#define GLFW_RESIZABLE 1
#define GLFW_FALSE 0
#define GLFW_RELEASE 0
#define GLFW_MOUSE_BUTTON_LEFT 0
#define GLFW_MOUSE_BUTTON_RIGHT 1
int glfwInit(void);
void glfwWindowHint(int,int);
GLFWwindow *glfwCreateWindow(int,int,const char *,void *,void *);
void glfwSetMouseButtonCallback(GLFWwindow *,GLFWmousebuttonfun);
void glfwGetCursorPos(GLFWwindow *,double *,double *);
void glfwGetFramebufferSize(GLFWwindow *,int *,int *);
const char **glfwGetRequiredInstanceExtensions(uint32_t *);
VkResult glfwCreateWindowSurface(VkInstance,GLFWwindow *,const VkAllocationCallbacks *,VkSurfaceKHR *);
void glfwPollEvents(void);
int glfwWindowShouldClose(GLFWwindow *);
void glfwDestroyWindow(GLFWwindow *);
void glfwTerminate(void);
#endif
