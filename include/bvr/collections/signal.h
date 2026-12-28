#pragma once

#include <bvr/config.h>
#include <bvr/collections/table.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * The type used as a generic callback
 */
typedef void (* bvr_callback)(void);

typedef struct bvr_table_s bvr_signal_t;

int bvr_create_signal(bvr_signal_t* signal);

int bvr_signal_connect(bvr_signal_t* signal, bvr_callback func);
void bvr_signal_call(bvr_signal_t* signal);
int bvr_signal_remove(bvr_signal_t* signal, bvr_callback func);

void bvr_destroy_signal(bvr_signal_t* signal);

#ifdef __cplusplus
}
#endif