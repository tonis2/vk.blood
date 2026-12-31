#include <stdint.h>
#include <stddef.h>
#include <string.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

uint64_t vk_blood_dlopen(const char* path) {
    if (!path) return 0;
    HMODULE h = LoadLibraryA(path);
    return (uint64_t)(uintptr_t)h;
}

uint64_t vk_blood_dlsym(uint64_t handle, const char* name) {
    if (!handle || !name) return 0;
    FARPROC sym = GetProcAddress((HMODULE)(uintptr_t)handle, name);
    return (uint64_t)(uintptr_t)sym;
}

void vk_blood_dlclose(uint64_t handle) {
    if (handle) {
        FreeLibrary((HMODULE)(uintptr_t)handle);
    }
}
#else
#include <dlfcn.h>

uint64_t vk_blood_dlopen(const char* path) {
    if (!path) return 0;
    void* h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    return (uint64_t)(uintptr_t)h;
}

uint64_t vk_blood_dlsym(uint64_t handle, const char* name) {
    if (!handle || !name) return 0;
    void* sym = dlsym((void*)(uintptr_t)handle, name);
    return (uint64_t)(uintptr_t)sym;
}

void vk_blood_dlclose(uint64_t handle) {
    if (handle) {
        dlclose((void*)(uintptr_t)handle);
    }
}
#endif

uint64_t vk_blood_addr(const void* ptr) {
    return (uint64_t)(uintptr_t)ptr;
}

void vk_blood_memcpy(uint64_t dst, uint64_t src, uint64_t len) {
    if (len > 0 && dst != 0 && src != 0) {
        memcpy((void*)(uintptr_t)dst, (const void*)(uintptr_t)src, (size_t)len);
    }
}
