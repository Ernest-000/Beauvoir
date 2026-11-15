#pragma once

#include <bvr/audio.h>
#include <bvr/window.h>
#include <bvr/camera.h>
#include <bvr/graphics.h>
#include <bvr/lights.h>

#include <bvr/collections/table.h>
#include <bvr/collections/string.h>
#include <bvr/collections/memstream.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef BVR_MAX_PAGE
    #define BVR_MAX_PAGE 8
#endif

/**
 * @brief return the current instanciate book.
 */
#define BVR_INSTANCE() (bvr_create_book(NULL))

/**
 * @brief return the active scene.
 */
#define BVR_PAGE() (bvr_create_page_raw(NULL, 0))

/**
 * @brief return the current active camera.
 */
#define BVR_CAMERA() (&BVR_PAGE()->camera)

/**
 * @brief verify if the window is sill awake or not.
 * @returns returns true if the 
 */
#define BVR_CAN_QUIT() (!BVR_INSTANCE()->window.awake)

#define BVR_ALLOC_ACTOR(page, name, type) ((type*)(bvr_alloc_actor(page, name, sizeof(type))))

typedef struct bvr_page_s {
    bvr_string_t name;

    bvr_camera_t camera;
    bvr_table_t actors;

    bvr_global_illumination_t global_illumination;
} bvr_page_t;

struct bvr_page_slot_s {
    uint8 order;
    
    bool is_active;
    bool is_assigned;

    bvr_page_t page;
};

struct bvr_book_attributes_s {
    // the window width
    uint16 window_width;

    // the window width
    uint16 window_height;

    // the window flags
    int window_flags;

    // audio sample rate
    int sample_rate;

    // audio output channel count.
    // either BVR_AUDIO_MONO or BVR_AUDIO_STEREO
    uint8 channels;

    // garbage memorystream size
    size_t garbage_stream_size;

    // asset memorystream size
    size_t asset_stream_size;

    // book's name
    char* name;
};

/** 
 * @brief a book is an instance of an application.
 * a book will manage all game's main components such as 
 * the audio output or the window.
 */
typedef struct bvr_book_s {
    /// @brief game's audio mixer object
    bvr_audio_mixer_t mixer;

    /// @brief game's window object
    bvr_window_t window;
    
    /// @brief game's graphic pipeline
    bvr_pipeline_t graphics;

    /// @brief game's global variables and static components
    struct bvr_predefs predefs;

    /// @brief current active scene slot index
    int8 active_slot;

    struct bvr_page_slot_s slots[BVR_MAX_PAGE];

    struct bvr_memstream_s garbage;
    struct bvr_memstream_s assets; 
} bvr_book_t;

/**
 * @brief create a default game instance. If a book is already created, it will return the 
 * previously created instance.
 * @param book a preallocated book object that will be initialized.
 * @returns the pointer to initialized book objet.
 */
bvr_book_t* bvr_create_book(bvr_book_t* book);

/**
 * @brief create a new game instance. If a book is already created, it will return the 
 * previously created instance.
 * @param book a preallocated book object that will be initialized.
 * @param attributes a collection of attributes to customize your book.
 * @returns the pointer to initialized book objet.
 */
bvr_book_t* bvr_create_book_attributes(bvr_book_t* book, struct bvr_book_attributes_s* attributes);

/**
 * @brief prepare Beauvoir to render a new frame.
 * Clear all states and reset the pipeline.
 */
void bvr_new_frame(void);

/**
 * Push the current drawing queue to the screen. 
 * Force the drawing queue to be displayed.
 */
void bvr_flush(void);

/**
 * flush the draw queue and swap buffers.
 */
void bvr_render(void);

/**
 * @brief destroy a game instance.
 */
void bvr_destroy_book(bvr_book_t* book);

/**
 * @brief create a new page. 
 * @param page the scene to create. If NULL, it will return the current scene.
 * @param name the name of the scene.
 */
bvr_page_t* bvr_create_page_raw(bvr_page_t* page, const char* name);

int bvr_create_pagef(bvr_page_t* page, FILE* file);

/**
 * @brief create a new page from a json page descriptor.
 * @param page the scene create.
 * @param path the path to the json file.
 */
BVR_H_FUNC int bvr_create_page(bvr_page_t* page, const char* path){
    FILE* f = fopen(path, "rb");
    int success = bvr_create_pagef(page, f);
    fclose(f);
    return success;
}

/**
 * @brief enable a page slot.
 * @param index the index of the slot.
 */
bvr_page_t* bvr_enable_page(uint32 index);

/**
 * @brief allocate a new actor. The allocated actor will be linked to a targetted page.
 * @param page the page the actor will be linked to.
 * @param name the name of the new actor. 
 * @param size the size allocated for the actor.
 * @returns a generic pointer to the allocated actor.
 */
struct bvr_actor_s* bvr_alloc_actor(bvr_page_t* page, const char* name, const uint32 size);

/**
 * @brief get an actor from a page.
 * @param page the page parent of the actor your looking for.
 * @param name the name of the actor to look for.
 */
struct bvr_actor_s* bvr_get_actor(bvr_page_t* page, const char* name);

void bvr_destroy_page(bvr_page_t* page);

#ifdef __cplusplus
}
#endif