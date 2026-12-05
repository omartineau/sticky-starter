#pragma once
using SemaphoreHandle_t = void *;
inline SemaphoreHandle_t xSemaphoreCreateMutex() { return nullptr; }
inline SemaphoreHandle_t xSemaphoreCreateRecursiveMutex() { return nullptr; }
inline void xSemaphoreTake(SemaphoreHandle_t, int) {}
inline void xSemaphoreGive(SemaphoreHandle_t) {}
inline void xSemaphoreTakeRecursive(SemaphoreHandle_t, int) {}
inline void xSemaphoreGiveRecursive(SemaphoreHandle_t) {}
