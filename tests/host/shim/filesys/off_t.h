#ifndef SHIM_OFF_T_H
#define SHIM_OFF_T_H
/* Host build: include system headers BEFORE this one. */
#include <stdint.h>
typedef int32_t pintos_off_t;
#define off_t pintos_off_t
#define PROTd "d"
#endif
