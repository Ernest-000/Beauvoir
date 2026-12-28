#include <bvr/bvr.h>

#define WINDOW_WIDTH 800
#define WINDOW_HEIGHT 800
#define BUFFER_SIZE 1024

/**
 * book is the core application structure
 */
static bvr_book_t book;

/**
 * draw all scene actors to the scene
 */
static void draw_actors(){
    void *_actor;

    // iterate through all actors
    BVR_TABLE_FOR_EACH(&BVR_PAGE()->actors, _actor)
    {
        // cast table pointer to an actual actor pointer
        struct bvr_actor_s *actor = *(struct bvr_actor_s **)_actor;

        // if the actor is valid, we draw it
        if (actor->active)
        {
            BVR_ACTOR_DRAW((bvr_static_mesh_t*)actor, BVR_DRAWMODE_TRIANGLES);
        }
    }
}

static void new_image(const char* path){
    // create a new actor and allocate on the scene's garbage collector
    bvr_sprite_t* sprite = BVR_ALLOC_ACTOR(BVR_PAGE(), path, bvr_sprite_t);
    BVR_CREATE_ACTOR(sprite, bvr_sprite_t);

    // create a simple 2d place
    bvr_create_2d_square_mesh(&sprite->mesh, 100.0f, 100.0f); 

    // create a new texture
    bvr_create_texture(&sprite->texture, path, BVR_TEXTURE_FILTER_LINEAR, BVR_TEXTURE_WRAP_CLAMP_TO_EDGE);
    bvr_create_composite(&sprite->composite, &sprite->texture.image);

    // create the shader, the shader contains a vertex shader and a fragment shader stages 
    bvr_create_shader(&sprite->shader, "composite.glsl",
        BVR_VERTEX_SHADER | BVR_FRAGMENT_SHADER |
        BVR_SHADER_EXT_SHARE_LAYERS
    );

    // link the shader and the texture together
    // BVR_CREATE_FIELD_PHANDLE will create a serializable link
    // BVR_CREATE_FIELD_PHANDLE takes the type of the actor, the actor pointer and the name 
    // of the field as a string
    bvr_shader_register_texture(&sprite->shader, BVR_TEXTURE_2D_ARRAY, 
        BVR_CREATE_FIELD_PHANDLE(bvr_sprite_t, sprite, "texture"),
        "bvr_texture"
    );

    // create a texture slot for the composite
    // the composite will blend each layer together
    // if the picture only contains one layer, the composite will not be used :)
    bvr_shader_register_texture(&sprite->shader, BVR_TEXTURE_2D_COMPOSITE,
        BVR_CREATE_FIELD_PHANDLE(bvr_sprite_t, sprite, "composite"), "bvr_composite"
    );

    // create a slot to hold layer informations in the shader
    bvr_shader_register_uniform(&sprite->shader, BVR_TEXTURE_2D_LAYER_STRUCT,
     BVR_UNIFORM_LAYER_INDEX, 1, "bvr_layer"
    );
}

static void new_mesh(const char* path){
    // create a new actor and allocate on the scene's garbage collector
    bvr_static_mesh_t* mesh = BVR_ALLOC_ACTOR(BVR_PAGE(), path, bvr_static_mesh_t);
    BVR_CREATE_ACTOR(mesh, bvr_static_mesh_t);

    // create a simple 2d place
    bvr_create_mesh(&mesh->mesh, path, BVR_MESH_ATTRIB_V3UV2N3);

    // create the shader, the shader contains a vertex shader and a fragment shader stages 
    bvr_create_shader(&mesh->shader, "lit.glsl", 
        BVR_VERTEX_SHADER | BVR_FRAGMENT_SHADER | 
        BVR_SHADER_EXT_GLOBAL_ILLUMINATION | BVR_SHADER_EXT_LIGHT
    );

    BVR_CREATE_TRANSFORM(
        mesh->self.transform,
        0, 0, -10.0f, 0, 90.0f, 0,
        200.0f
    );
}

int main(void){
    // create a new book descriptor
    struct bvr_book_attributes_s book_infos = {0};
    
    // application name
    book_infos.name = "COUCOU";

    // window infos
    book_infos.window_width = WINDOW_WIDTH;
    book_infos.window_height = WINDOW_HEIGHT;
    book_infos.window_flags = BVR_WINDOW_DEFAULT;
    
    // set the sample rate to the default value (44.1)
    book_infos.sample_rate = BVR_SAMPLE_RATE;
    book_infos.channels = BVR_AUDIO_STEREO;

    // stream size are set to default so that
    // beauvoir will use a generic value
    book_infos.garbage_stream_size = BUFFER_SIZE * 10000;
    book_infos.asset_stream_size = BUFFER_SIZE * 1;

    // create the book
    bvr_create_book_attributes(&book, &book_infos);

    // create a new orthographic camera
    // camera is needed to display shapes onto the screen
    bvr_create_ortho_camera(
        BVR_CAMERA(), WINDOW_WIDTH, WINDOW_HEIGHT,
        0.01f, 100.0f, 1.0f 
    );

    // try to import an image
    new_image("samples/template.psd");

    // try to import a 3d model
    // new_mesh("samples/fish.glb");

    // try to play an audio clip
    bvr_audio_t song;
    bvr_create_audio(&song, "samples/demo.ogg", "song");
    

    // play the clip on a specific track
    bvr_audio_play(&song, 1);

    // running loop
    while (true)
    {
        // ask for a new frame
        bvr_new_frame();

        // check if the game should exit
        if(BVR_CAN_QUIT()){
            break;
        }

        draw_actors();

        // render the queue and swap buffers
        bvr_render();
    }
    
    // free
    bvr_destroy_book(&book);

    return 0;
}
