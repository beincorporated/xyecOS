#pragma once
#include <stdint.h>
#define COLOR_NORMAL    0x07  /* Black bg (0), Light Grey fg  (7)  */
#define COLOR_ATTENTION 0x0F  /* Black bg (0), White fg       (15) */
#define COLOR_WARNING   0x0E  /* Black bg (0), Light Brown/Yellow fg (14) */
#define COLOR_SUCCESS   0x0A  /* Black bg (0), Light Green fg (10) */
#define COLOR_ERROR     0x0C  /* Black bg (0), Light Red fg   (12) */
#define COLOR_CRITICAL  0xCF  /* Light Red bg (12), White fg  (15) */
void print(const char* a);
void printf(const char *fmt, ...);
