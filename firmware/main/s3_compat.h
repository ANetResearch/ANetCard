// Included before every file of the ESP32-S3 images. The program was written for one core: its tasks stay together on core 1, in the order their
// priorities give, and Wi-Fi and Bluetooth have core 0. Stacks that lie in low-power RAM on the C6 come from the heap: on the S3 core 1
// does not reach that memory.
#pragma once
#ifdef __cplusplus
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/idf_additions.h>
#define xTaskCreate(fn, name, stack, arg, priority, handle) xTaskCreatePinnedToCore(fn, name, (stack) + 1024, arg, priority, handle, 1)
#define xTaskCreateStatic(fn, name, stack, arg, priority, memory, tcb) xTaskCreateStaticPinnedToCore(fn, name, stack, arg, priority, memory, tcb, 1)
#define xTaskCreateWithCaps(fn, name, stack, arg, priority, handle, caps) xTaskCreatePinnedToCore(fn, name, (stack) + 1024, arg, priority, handle, 1)
#endif
