#pragma once

#include <bvr/config.h>
#include <bvr/math.h>

#include <bvr/mesh.h>
#include <bvr/shader.h>
#include <bvr/image.h>
#include <bvr/physics.h>
#include <bvr/assets.h>

#include <bvr/collections/string.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef BVR_MAX_ACTOR_CLASSES
    #define BVR_MAX_ACTOR_CLASSES 128
#endif

#define BVR_ACTOR_FIELD_DECLARE(parent, ctype, cname) ctype cname;
#define BVR_ACTOR_FIELD_REGISTRY(parent, ctype, cname) {    \
    .name = #cname,                                         \
    .offset = offsetof(parent, cname),                      \
    .size = sizeof(ctype),                                  \
    .type = BVR_TYPEOF_ID(ctype)                            \
},

#define BVR_ACTOR_FIELD_IGNORE(parent, ctype, cname) 

#define BVR_ACTOR_METHOD_IMPLEMENT(parent, fname, fclbk) .fname = fclbk,
#define BVR_ACTOR_METHOD_IGNORE(parent, fname, fclbk)

// default actor class field
#define BVR_ACTOR_INHERENT_FIELDS(parent)                       \
    BVR_ACTOR_FIELD_REGISTRY(parent, bvr_transform_t, transform)\
    BVR_ACTOR_FIELD_REGISTRY(bvr_transform_t, vec3, position)   \
    BVR_ACTOR_FIELD_REGISTRY(bvr_transform_t, vec3, scale)      \
    BVR_ACTOR_FIELD_REGISTRY(bvr_transform_t, vec4, rotation)   \
    BVR_ACTOR_FIELD_REGISTRY(bvr_transform_t, mat4x4, world)    \
    BVR_ACTOR_FIELD_REGISTRY(parent, bvr_string_t, name)        \
    BVR_ACTOR_FIELD_REGISTRY(parent, uint16, flags)             \
    BVR_ACTOR_FIELD_REGISTRY(parent, uint16, order_in_layer)    \
    BVR_ACTOR_FIELD_REGISTRY(parent, uint16, active) 

#define BVR_DEFINE_ACTOR(name, fields)                          \
    __struct_packed(struct name {                               \
        struct bvr_actor_s self;                                \
        fields(name,                                            \
            BVR_ACTOR_FIELD_DECLARE,                            \
            BVR_ACTOR_METHOD_IGNORE)                            \
    });                                                         \
    typedef struct name name;                                   \
    extern const struct bvr_actor_vtable_s _##name##able;              

#define BVR_IMPLEMENT_ACTOR(name, fields, serializable)         \
    static const struct bvr_fields_s _##name##ablef[] = {       \
        BVR_ACTOR_INHERENT_FIELDS(struct bvr_actor_s)           \
        fields(name,                                            \
            BVR_ACTOR_FIELD_REGISTRY,                           \
            BVR_ACTOR_METHOD_IGNORE                             \
        )                                                       \
    };                                                          \
    const struct bvr_actor_vtable_s _##name##able = {           \
        fields(name,                                            \
            BVR_ACTOR_FIELD_IGNORE,                             \
            BVR_ACTOR_METHOD_IMPLEMENT)                         \
        .ftable = _##name##ablef,                               \
        .class_size = sizeof(name),                             \
        .field_count = sizeof(_##name##ablef) /                 \
            sizeof(struct bvr_fields_s)                         \
    };                                                          \
    BVR_H_FUNC void __constructor _cst_##name##able(void) {     \
        if(serializable){                                       \
            bvr_actor_serializable(#name, &_##name##able);      \
        }                                                       \
    }

#define BVR_CREATE_ACTOR(actor, type)                   \
    {                                                   \
        (actor)->self.active = 1;                       \
        (actor)->self.vtable =                          \
            (struct bvr_actor_vtable_s*)&_##type##able; \
    }   

#define BVR_ACTOR_DRAW(actor, drawmode) do {(actor)->self.vtable->draw(&(actor)->self, drawmode); } while(0)
#define BVR_ACTOR_UPDATE(actor) do {(actor)->self.vtable->update(&(actor)->self); } while(0)
#define BVR_ACTOR_DESTROY(actor) do {(actor)->self.vtable->destroy(&(actor)->self); } while(0)

// opaque type for vtable
struct bvr_actor_s;

/* struct bvr_fields_s {
    const char* name;
    uint32 offset;
    uint32 size;
}; */

struct bvr_actor_vtable_s {
    void (*update)(struct bvr_actor_s* self);
    void (*draw)(struct bvr_actor_s* self, int drawmode);
    void (*destroy)(struct bvr_actor_s* self);
    void (*serialize)(struct bvr_actor_s* self, bvr_fhandle_t token);
    void (*deserialize)(struct bvr_actor_s* self, bvr_fhandle_t token);

    // depreciate
    void (*user)(struct bvr_actor_s* self);

    uint32 class_size;

    // fields
    struct bvr_fields_s* ftable;
    uint16 field_count;
};

struct bvr_actor_s {
    bvr_transform_t transform;
    bvr_string_t name;

    struct bvr_actor_s* parent;
    struct bvr_actor_s** childs;
    uint16 child_slots;
    uint16 children_count;

    // gui equivalent
    uint32 hash;
    uint16 flags;

    uint16 order_in_layer;
    uint16 active;

    struct bvr_actor_vtable_s* vtable;
};

// generic functions
void bvr_actor_serializable(const char* cname, struct bvr_actor_vtable_s* table);

struct bvr_actor_vtable_s* bvr_actor_get_vtable(const char* cname);
struct bvr_fields_s* bvr_actor_get_field(const char* cname, const char* fname);

void bvr_actor_set_parent(struct bvr_actor_s* actor, struct bvr_actor_s* parent);

#include "actorsdef.h"

#ifdef __cplusplus
}
#endif