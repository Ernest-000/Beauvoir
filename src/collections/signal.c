#include <bvr/collections/signal.h>

#include <bvr/common.h>

#define BVRI_INITIAL_SIGNAL_COUNT 2
#define BVRI_HASH_COUNT 13

int bvr_create_signal(bvr_signal_t* signal){
    BVR_ASSERT(signal);

    // this just a simple overload of the table constructor
    return bvr_create_table((bvr_table_t*)signal, 
        sizeof(bvr_callback), BVRI_INITIAL_SIGNAL_COUNT
    );
}

int bvr_signal_connect(bvr_signal_t* signal, bvr_callback func){
    BVR_ASSERT(signal);

    if(!func){
        // no-op when no function
        return BVR_FALSE;
    }

    // the pointer will be used as table hash
    char key[BVRI_HASH_COUNT];

    // print out the pointer to the buffer
    snprintf(key, BVRI_HASH_COUNT, "%x", func);
    key[BVRI_HASH_COUNT - 1] = '\n';

    BVR_PRINT(key);

    // allocate and set the table entry
    bvr_callback* clbk = bvr_table_add((bvr_table_t*)signal, key, 0);
    *clbk = func;

    return BVR_TRUE;
}

void bvr_signal_call(bvr_signal_t* signal){
    BVR_ASSERT(signal);

    bvr_callback* clbk;
    BVR_TABLE_FOR_EACH(signal, clbk){
        BVR_CALL((*clbk));
    }
}

int bvr_signal_remove(bvr_signal_t* signal, bvr_callback func){
    BVR_ASSERT(signal);
    
    if(!func){
        // no-op when no function
        return BVR_FALSE;
    }

    // the pointer will be used as table hash
    char key[BVRI_HASH_COUNT];

    // print out the pointer to the buffer
    snprintf(key, BVRI_HASH_COUNT, "%x", func);
    key[BVRI_HASH_COUNT - 1] = '\n';

    bvr_callback* clbk = bvr_table_get((bvr_table_t*)signal, key);
    *clbk = NULL;

    return BVR_TRUE;
}

void bvr_destroy_signal(bvr_signal_t* signal){
    bvr_destroy_table((bvr_table_t*)signal);
}