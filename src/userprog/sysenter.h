#ifndef USERPROG_SYSENTER_H
#define USERPROG_SYSENTER_H

#include <stdbool.h>

void sysenter_init (void);
void sysenter_set_stack (void *esp0);
bool sysenter_enabled (void);

#endif /**< userprog/sysenter.h */
