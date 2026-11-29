#include "syscall.h"
#include "idt.h"
#include "task.h"
#include "pit.h"
#include "vmm.h"
#include "wm.h"
#include "heap.h"
#include "screen.h"
#include "string.h"
#include "drivelayer.h"
#include "part.h"
#include "fs/fat.h"

extern fat_fs_t *root_fs;

static int32_t syscall_disk_rw(page_directory_t *pdir, uintptr_t u_ptr, bool write) {
    if (!vmm_is_user_range_mapped(pdir, u_ptr, sizeof(disk_rw_params_t), false)) {
        return -1;
    }

    disk_rw_params_t params = *(const disk_rw_params_t *)u_ptr;
    char dev_name[16];
    if (!vmm_copy_user_string(pdir, params.name, dev_name, sizeof(dev_name))) {
        return -1;
    }

    block_device_t *dev = drivelayer_find(dev_name);
    if (!dev) return -2;
    if (write && dev->read_only) return -6;
    if (dev->sector_size == 0 || params.count == 0) return -3;
    if (params.count > (4u * 1024u * 1024u) / dev->sector_size) return -3;
    if (params.lba > dev->total_sectors || params.count > dev->total_sectors - params.lba) return -4;

    size_t bytes = (size_t)params.count * dev->sector_size;
    if (!vmm_is_user_range_mapped(pdir, (uintptr_t)params.buf, bytes, !write)) {
        return -5;
    }

    if (write) {
        return (int32_t)blkdev_write(dev, params.lba, params.count, params.buf);
    }
    return (int32_t)blkdev_read(dev, params.lba, params.count, params.buf);
}

void syscall_handler(struct registers *regs) {
    if (!regs || !current_task) return;

    page_directory_t *pdir = current_task->page_dir ? current_task->page_dir : current_dir;
    uint32_t pid = current_task->id;

    switch (regs->eax) {
        case SYS_EXIT:
            task_exit((int)regs->ebx);
            break;

        case SYS_SLEEP:
            task_sleep(regs->ebx);
            regs->eax = 0;
            break;

        case SYS_GET_TICKS:
            regs->eax = timer_ticks_get();
            break;

        case SYS_DEBUG_LOG: {
            char msg[128];
            if (!vmm_copy_user_string(pdir, (const char *)regs->ebx, msg, sizeof(msg))) {
                regs->eax = (uint32_t)-1;
                break;
            }
            printf("[user %u] %s\n", pid, msg);
            regs->eax = 0;
            break;
        }

        case SYS_WIN_CREATE: {
            uintptr_t u_ptr = regs->ebx;
            if (!vmm_is_user_range_mapped(pdir, u_ptr, sizeof(win_create_params_t), true)) {
                regs->eax = (uint32_t)-1;
                break;
            }

            win_create_params_t params = *(const win_create_params_t *)u_ptr;
            char title_buf[WM_TITLE_MAX];
            const char *title_arg = NULL;
            if (params.title) {
                if (!vmm_copy_user_string(pdir, params.title, title_buf, sizeof(title_buf))) {
                    regs->eax = (uint32_t)-2;
                    break;
                }
                title_arg = title_buf;
            }

            uintptr_t u_canvas = 0;
            int32_t win_id = wm_create_window(pid, params.x, params.y,
                                              params.width, params.height,
                                              title_arg, params.flags, &u_canvas);
            if (win_id > 0) {
                ((win_create_params_t *)u_ptr)->out_canvas = (uint32_t *)u_canvas;
            }
            regs->eax = (uint32_t)win_id;
            break;
        }

        case SYS_WIN_DESTROY:
            regs->eax = (uint32_t)wm_destroy_window(regs->ebx, pid);
            break;

        case SYS_WIN_PRESENT:
            regs->eax = (uint32_t)wm_present_window(regs->ebx, pid);
            break;

        case SYS_WIN_POLL_EVENT: {
            uintptr_t u_evt = regs->ecx;
            if (!vmm_is_user_range_mapped(pdir, u_evt, sizeof(win_event_t), true)) {
                regs->eax = (uint32_t)-1;
                break;
            }
            win_event_t evt;
            int res = wm_poll_event(regs->ebx, pid, &evt);
            if (res > 0) {
                *(win_event_t *)u_evt = evt;
            }
            regs->eax = (uint32_t)res;
            break;
        }

        case SYS_WIN_WAIT_EVENT: {
            uintptr_t u_evt = regs->ecx;
            if (!vmm_is_user_range_mapped(pdir, u_evt, sizeof(win_event_t), true)) {
                regs->eax = (uint32_t)-1;
                break;
            }
            win_event_t evt;
            int res = wm_wait_event(regs->ebx, pid, &evt);
            if (res > 0) {
                *(win_event_t *)u_evt = evt;
            }
            regs->eax = (uint32_t)res;
            break;
        }

        case SYS_WIN_SET_TITLE: {
            char title_buf[WM_TITLE_MAX];
            if (!vmm_copy_user_string(pdir, (const char *)regs->ecx, title_buf, sizeof(title_buf))) {
                regs->eax = (uint32_t)-1;
                break;
            }
            regs->eax = (uint32_t)wm_set_title(regs->ebx, pid, title_buf);
            break;
        }

        case SYS_SPAWN: {
            char path[64];
            if (!root_fs || !vmm_copy_user_string(pdir, (const char *)regs->ebx, path, sizeof(path))) {
                regs->eax = (uint32_t)-1;
                break;
            }
            int fsize = fat_get_file_size(root_fs, path);
            if (fsize <= 0 || fsize > 4 * 1024 * 1024) {
                regs->eax = (uint32_t)-2;
                break;
            }
            void *buf = kmalloc((size_t)fsize);
            if (!buf) {
                regs->eax = (uint32_t)-3;
                break;
            }
            uint32_t read_sz = 0;
            int r = fat_read_file(root_fs, path, buf, (uint32_t)fsize, &read_sz);
            if (r != 0 || read_sz == 0) {
                kfree(buf);
                regs->eax = (uint32_t)-4;
                break;
            }
            int child_pid = task_spawn(buf, read_sz);
            kfree(buf);
            regs->eax = (uint32_t)child_pid;
            break;
        }

        case SYS_FS_READ_FILE: {
            char path[128];
            if (!root_fs || !vmm_copy_user_string(pdir, (const char *)regs->ebx, path, sizeof(path))) {
                regs->eax = (uint32_t)-1;
                break;
            }
            uint32_t max_size = regs->edx;
            uint32_t *u_out_size = (uint32_t *)regs->esi;
            if (u_out_size && !vmm_is_user_range_mapped(pdir, (uintptr_t)u_out_size, sizeof(uint32_t), true)) {
                regs->eax = (uint32_t)-1;
                break;
            }
            if (max_size == 0) {
                int sz = fat_get_file_size(root_fs, path);
                if (sz < 0) {
                    regs->eax = (uint32_t)sz;
                    break;
                }
                if (u_out_size) *u_out_size = 0;
                regs->eax = 0;
                break;
            }
            if (!vmm_is_user_range_mapped(pdir, regs->ecx, max_size, true)) {
                regs->eax = (uint32_t)-1;
                break;
            }
            uint32_t read_sz = 0;
            int res = fat_read_file(root_fs, path, (void *)regs->ecx, max_size, &read_sz);
            if (res == 0 && u_out_size) {
                *u_out_size = read_sz;
            }
            regs->eax = (uint32_t)res;
            break;
        }

        case SYS_FS_WRITE_FILE: {
            char path[128];
            if (!root_fs || !vmm_copy_user_string(pdir, (const char *)regs->ebx, path, sizeof(path))) {
                regs->eax = (uint32_t)-1;
                break;
            }
            uint32_t size = regs->edx;
            if (size > 0 && !vmm_is_user_range_mapped(pdir, regs->ecx, size, false)) {
                regs->eax = (uint32_t)-1;
                break;
            }
            regs->eax = (uint32_t)fat_write_file(root_fs, path, (const void *)regs->ecx, size);
            break;
        }

        case SYS_FS_DELETE_FILE: {
            char path[128];
            if (!root_fs || !vmm_copy_user_string(pdir, (const char *)regs->ebx, path, sizeof(path))) {
                regs->eax = (uint32_t)-1;
                break;
            }
            regs->eax = (uint32_t)fat_delete_file(root_fs, path);
            break;
        }

        case SYS_FS_READ_DIR: {
            char path[128];
            if (!root_fs || !vmm_copy_user_string(pdir, (const char *)regs->ebx, path, sizeof(path))) {
                regs->eax = (uint32_t)-1;
                break;
            }
            uint32_t max_entries = regs->edx;
            if (max_entries == 0 || max_entries > 4096) {
                regs->eax = (uint32_t)-1;
                break;
            }
            size_t bytes = (size_t)max_entries * sizeof(fat_dir_entry_t);
            if (!vmm_is_user_range_mapped(pdir, regs->ecx, bytes, true)) {
                regs->eax = (uint32_t)-1;
                break;
            }
            uint32_t *u_out_count = (uint32_t *)regs->esi;
            if (u_out_count && !vmm_is_user_range_mapped(pdir, (uintptr_t)u_out_count, sizeof(uint32_t), true)) {
                regs->eax = (uint32_t)-1;
                break;
            }
            uint32_t count = 0;
            int res = fat_read_dir(root_fs, path, (fat_dir_entry_t *)regs->ecx, max_entries, &count);
            if (res == 0 && u_out_count) {
                *u_out_count = count;
            }
            regs->eax = (uint32_t)res;
            break;
        }

        case SYS_FS_GET_SIZE: {
            char path[128];
            if (!root_fs || !vmm_copy_user_string(pdir, (const char *)regs->ebx, path, sizeof(path))) {
                regs->eax = (uint32_t)-1;
                break;
            }
            regs->eax = (uint32_t)fat_get_file_size(root_fs, path);
            break;
        }

        case SYS_FS_MKDIR: {
            char path[128];
            if (!root_fs || !vmm_copy_user_string(pdir, (const char *)regs->ebx, path, sizeof(path))) {
                regs->eax = (uint32_t)-1;
                break;
            }
            regs->eax = (uint32_t)fat_mkdir(root_fs, path);
            break;
        }

        case SYS_FS_RMDIR: {
            char path[128];
            if (!root_fs || !vmm_copy_user_string(pdir, (const char *)regs->ebx, path, sizeof(path))) {
                regs->eax = (uint32_t)-1;
                break;
            }
            regs->eax = (uint32_t)fat_delete_dir(root_fs, path);
            break;
        }

        case SYS_FS_STAT: {
            char path[128];
            if (!root_fs || !vmm_copy_user_string(pdir, (const char *)regs->ebx, path, sizeof(path))) {
                regs->eax = (uint32_t)-1;
                break;
            }
            if (!vmm_is_user_range_mapped(pdir, regs->ecx, sizeof(fat_dir_entry_t), true)) {
                regs->eax = (uint32_t)-1;
                break;
            }
            regs->eax = (uint32_t)fat_stat(root_fs, path, (fat_dir_entry_t *)regs->ecx);
            break;
        }

        case SYS_FS_INFO: {
            if (!root_fs || !vmm_is_user_range_mapped(pdir, regs->ebx, sizeof(fs_info_t), true)) {
                regs->eax = (uint32_t)-1;
                break;
            }
            fs_info_t info;
            memset(&info, 0, sizeof(info));
            if (root_fs->dev) {
                strncpy(info.dev_name, root_fs->dev->name, sizeof(info.dev_name) - 1);
            }
            info.fat_type = (uint32_t)root_fs->type;
            info.bytes_per_sector = root_fs->bytes_per_sector;
            info.sectors_per_cluster = root_fs->sectors_per_cluster;
            info.cluster_size = root_fs->cluster_size;
            info.total_clusters = root_fs->total_clusters;
            fat_count_free_clusters(root_fs, &info.free_clusters);
            *(fs_info_t *)regs->ebx = info;
            regs->eax = 0;
            break;
        }

        case SYS_DISK_COUNT: {
            int count = 0;
            for (block_device_t *d = drivelayer_get_all(); d != NULL; d = d->next) {
                count++;
            }
            regs->eax = (uint32_t)count;
            break;
        }

        case SYS_DISK_GET_INFO: {
            if (!vmm_is_user_range_mapped(pdir, regs->ecx, sizeof(disk_info_t), true)) {
                regs->eax = (uint32_t)-1;
                break;
            }
            uint32_t target_idx = regs->ebx;
            uint32_t idx = 0;
            block_device_t *found = NULL;
            for (block_device_t *d = drivelayer_get_all(); d != NULL; d = d->next) {
                if (idx == target_idx) {
                    found = d;
                    break;
                }
                idx++;
            }
            if (!found) {
                regs->eax = (uint32_t)-2;
                break;
            }
            disk_info_t info;
            memset(&info, 0, sizeof(info));
            strncpy(info.name, found->name, sizeof(info.name) - 1);
            info.sector_size = found->sector_size;
            info.total_sectors = found->total_sectors;
            info.read_only = found->read_only ? 1 : 0;
            info.hotplug = found->hotplug ? 1 : 0;
            info.is_partition = part_is_partition(found) ? 1 : 0;
            *(disk_info_t *)regs->ecx = info;
            regs->eax = 0;
            break;
        }

        case SYS_DISK_READ:
            regs->eax = (uint32_t)syscall_disk_rw(pdir, regs->ebx, false);
            break;

        case SYS_DISK_WRITE:
            regs->eax = (uint32_t)syscall_disk_rw(pdir, regs->ebx, true);
            break;

        case SYS_DISK_FLUSH: {
            char dev_name[16];
            if (!vmm_copy_user_string(pdir, (const char *)regs->ebx, dev_name, sizeof(dev_name))) {
                regs->eax = (uint32_t)-1;
                break;
            }
            block_device_t *dev = drivelayer_find(dev_name);
            if (!dev) {
                regs->eax = (uint32_t)-2;
                break;
            }
            regs->eax = (uint32_t)blkdev_flush(dev);
            break;
        }

        case SYS_DISK_RESCAN: {
            char dev_name[16];
            if (!vmm_copy_user_string(pdir, (const char *)regs->ebx, dev_name, sizeof(dev_name))) {
                regs->eax = (uint32_t)-1;
                break;
            }
            const block_device_t *busy_dev = root_fs ? root_fs->dev : NULL;
            regs->eax = (uint32_t)part_rescan(dev_name, busy_dev);
            break;
        }

        default:
            regs->eax = (uint32_t)-1;
            break;
    }
}
