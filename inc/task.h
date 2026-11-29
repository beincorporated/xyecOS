#pragma once
#include <stdint.h>
#include <stddef.h>
#include "vmm.h"
#define TASK_STACK_SIZE   16384
#define TASK_GUARD_SIZE   4096
#define USER_CODE_BASE  0x40000000
#define USER_SHM_BASE   0x50000000
#define USER_SHM_LIMIT  0x70000000
#define USER_STACK_TOP  0x80000000
#define USER_STACK_SIZE 16384
typedef enum {
    TASK_RUNNING,
    TASK_READY,
    TASK_TERMINATED,
    TASK_BLOCKED,
    TASK_WAITING
} task_state_t;
typedef struct task {
    uint32_t esp;
    uint32_t ebp;
    uint32_t id;
    task_state_t state;
    page_directory_t *page_dir;
    void *stack_base;
    uint32_t wakeup_tick;
    uintptr_t next_shm_virt;
    struct task *next;
} task_t;
extern task_t *current_task;
void task_init(void);
task_t *task_create(void (*entry_point)(void));
void schedule(void);
void task_exit(int code);
void task_sleep(uint32_t ms);
void task_wait_event_sleep(void);
void task_wake_by_pid(uint32_t pid);
task_t *task_create_user(void (*entry_point)(void), void *user_stack_top, page_directory_t *pdir);
task_t *task_find_by_pid(uint32_t pid);
int task_spawn(const void *binary_data, size_t size);
