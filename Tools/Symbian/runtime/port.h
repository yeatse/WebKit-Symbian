/* Replaces the SDK's mimalloc_port.h: the thread register instead of a kernel
 * call for each allocation and free. */
#pragma once

#include <e32def.h>
#include <stdint.h>

#include "thread_slots.h"

#define MI_TLS_MODEL_PTHREADS 1
#define pthread_getspecific symbianThreadGetSpecific
#define MI_PRIM_THREAD_ID() symbianThreadRegister()
