#include <bvr/bvr.h>

#define WINDOW_WIDTH 800
#define WINDOW_HEIGHT 800

/**
 * book is the core application structure
 */
static bvr_book_t book;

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
    book_infos.garbage_stream_size = 0;
    book_infos.asset_stream_size = 0;

    // create the book
    bvr_create_book_attributes(&book, &book_infos);

    // create a new orthographic camera
    // camera is needed to display shapes onto the screen
    bvr_create_ortho_camera(
        BVR_CAMERA(), WINDOW_WIDTH, WINDOW_HEIGHT,
        0.01f, 100.0f, 1.0f 
    );

    // running loop
    while (true)
    {
        // ask for a new frame
        bvr_new_frame();

        // check if the game should exit
        if(BVR_CAN_QUIT()){
            break;
        }

        // render the queue and swap buffers
        bvr_render();
    }
    
    // free
    bvr_destroy_book(&book);

    return 0;
}