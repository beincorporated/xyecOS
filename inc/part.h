#pragma once

#include "drivelayer.h"

/*
 * Инициализирует сканирование всех зарегистрированных блочных устройств
 * на наличие таблиц разделов (GPT и MBR). Для каждого найденного раздела
 * регистрирует новое виртуальное блочное устройство в drivelayer
 * (например, sda1, sda2 или nvme0n1p1).
 */
void part_init(void);
bool part_is_partition(const block_device_t *dev);
int part_rescan(const char *disk_name, const block_device_t *busy_dev);
