#include <bvr/audio.h>
#include <bvr/book.h>
#include <bvr/io.h>
#include <bvr/window.h>

// #include <SDL3/SDL_audio.h>

#include <stdlib.h>
#include <memory.h>

#ifdef _WIN32    
    #define INITGUID
    #include <initguid.h>
    // #include <wrl.h>
    #include <audioclient.h>

    #include <mmdeviceapi.h>
    #include <mmreg.h>

    #include <windows.h>
#elif __unix__
    #include <spa/param/audio/format-utils.h>
    #include <pipewire/pipewire.h>
#else
    #error unable to find a supported audio backend.
#endif

#define BVR_AUDIO_FORMAT BVR_AUDIO_FORMAT_INT16
#define BVR_AUDIO_NO_SIGNAL (0)

// audio implementations promises
void bvri_create_mixer_impl(bvr_audio_mixer_t* mixer);
void* bvri_write_audio_stream_impl(void* userdata);
void bvri_destroy_mixer_impl(bvr_audio_mixer_t* mixer);

// callbacks
// static void bvri_audio_callback(void* _stream, int additional_amount, int total_amount);
static struct bvr_audio_command_s* bvri_audio_find_audio_command(uint32 id);

#pragma region AUDIO_SOURCE

#ifndef BVR_NO_WAV

static int bvri_is_wav(FILE* file){
    uint8 sig[4];
    fseek(file, 0, SEEK_SET);
    fread(sig, sizeof(uint8), 4, file);

    return strncmp(sig, "RIFF", 4) == 0;
}

struct bvri_wavheader_s {
    uint8 sig[4];
    uint32 size;

    // WAVE
    uint8 cdda[4]; 

};

struct bvri_wavchunk_s {
    uint8 sig[4];
    uint32 size;
};

struct bvri_wavfmt_s {
    // bloc signature
    struct bvri_wavchunk_s chunk;

    uint16 audio_format;
    uint16 channel_count;
    uint32 sample_rate;
    uint32 byte_per_sec;
    uint16 bloc_align;
    uint16 bits_per_sample;
};

/*
https://www.mmsp.ece.mcgill.ca/Documents/AudioFormats/WAVE/WAVE.html
*/
static int bvri_load_wav(FILE* file, bvr_audio_t* audio){
    BVR_ASSERT(audio);
    BVR_ASSERT(file);

    uint8* wave_bytes = NULL;
    struct bvri_wavheader_s header;
    struct bvri_wavfmt_s fmt;
    struct bvri_wavchunk_s chunk;
    
    uint32 unpacked_bytes;

    fseek(file, 0, SEEK_SET);
    fread(&header, sizeof(struct bvri_wavheader_s), 1, file);
    fread(&fmt.chunk, sizeof(struct bvri_wavchunk_s), 1, file);

    if(!BVR_STRNCMP(fmt.chunk.sig, "fmt", 3)){
        BVR_PRINT("enable to find fmt chunk!");
        return BVR_FALSE;
    }

    // read fmt informations
    fmt.audio_format = bvr_fread16_le(file);
    fmt.channel_count = bvr_fread16_le(file);
    fmt.sample_rate = bvr_fread32_le(file);
    fmt.byte_per_sec = bvr_fread32_le(file);
    fmt.bloc_align = bvr_fread16_le(file);
    fmt.bits_per_sample = bvr_fread16_le(file);

    // search data chunk
    while (!feof(file))
    {
        fread(&chunk, sizeof(struct bvri_wavchunk_s), 1, file);
        
        if(BVR_STRNCMP(chunk.sig, "data", 4)){
            break;
        }

        fseek(file, chunk.size, SEEK_CUR);
    }

    audio->wave = NULL;
    audio->wave_length = 0;

    audio->channels = fmt.channel_count;
    audio->sample_rate = fmt.sample_rate;
    audio->sample_depth = fmt.bits_per_sample / 8;
    audio->duration = chunk.size / audio->sample_depth;

    switch (fmt.bits_per_sample)
    {
    case 8:  audio->format = BVR_AUDIO_FORMAT_INT8; break;
    case 16: audio->format = BVR_AUDIO_FORMAT_INT16; break;
    case 24: audio->format = BVR_AUDIO_FORMAT_INT24; break;
    case 32: audio->format = BVR_AUDIO_FORMAT_INT32; break;
    
    default:
        audio->format = BVR_AUDIO_FORMAT_INT8;
        break;
    }

    if(audio->format == BVR_AUDIO_FORMAT_INT24){
        // because it's hard to store 24bit audio
        // we need to read them as 32bit 
        uint32* wave = malloc(chunk.size / audio->sample_depth * sizeof(int32));

        audio->wave = (short*)wave;
        audio->wave_length = chunk.size / audio->sample_depth * sizeof(int32);

        for(int f = 0; f < chunk.size / audio->sample_depth; f++)
        {
            wave[f] = bvr_fread24_le(file);
        }
        
        // make shure to overwrite values to fake 32bit
        audio->format = BVR_AUDIO_FORMAT_INT32;
        audio->sample_depth = 4;
    }
    else {
        // just copy raw data
        audio->wave = malloc(chunk.size);
        audio->wave_length = chunk.size;

        unpacked_bytes = fread(audio->wave, sizeof(uint8), chunk.size, file);
        BVR_ASSERT(chunk.size == unpacked_bytes);
    }
    
    return audio->wave && audio->wave_length;
}

#endif

#ifndef BVR_NO_VORBIS

#define BVRI_OGG_SEGMENT_SIZE 255
#define BVRI_OGG_DATA_SIZE 65025

#define BVRI_VORBIS_CODEBOOK_MAX 256
#define BVRI_VORBIS_FLOOR_MAX 64
#define BVRI_VORBIS_RESIDUE_MAX 64
#define BVRI_VORBIS_MAPPING_MAX 64
#define BVRI_VORBIS_MODE_MAX 64
#define BVRI_VORBIS_CHANNEL_MAX 8

#define BVRI_VORBIS_UNUSED 0xFF

#define BVRI_OGG_CP 0x01 // Continued package
#define BVRI_OGG_BOS 0x02 // First page of the bitstream
#define BVRI_OGG_EOF 0x04 // End of stream

// floor inverse
static float __vorbis_floor1_db[256] ={
  1.0649863e-07f, 1.1341951e-07f, 1.2079015e-07f, 1.2863978e-07f, 
  1.3699951e-07f, 1.4590251e-07f, 1.5538408e-07f, 1.6548181e-07f, 
  1.7623575e-07f, 1.8768855e-07f, 1.9988561e-07f, 2.1287530e-07f, 
  2.2670913e-07f, 2.4144197e-07f, 2.5713223e-07f, 2.7384213e-07f, 
  2.9163793e-07f, 3.1059021e-07f, 3.3077411e-07f, 3.5226968e-07f, 
  3.7516214e-07f, 3.9954229e-07f, 4.2550680e-07f, 4.5315863e-07f, 
  4.8260743e-07f, 5.1396998e-07f, 5.4737065e-07f, 5.8294187e-07f, 
  6.2082472e-07f, 6.6116941e-07f, 7.0413592e-07f, 7.4989464e-07f, 
  7.9862701e-07f, 8.5052630e-07f, 9.0579828e-07f, 9.6466216e-07f, 
  1.0273513e-06f, 1.0941144e-06f, 1.1652161e-06f, 1.2409384e-06f, 
  1.3215816e-06f, 1.4074654e-06f, 1.4989305e-06f, 1.5963394e-06f, 
  1.7000785e-06f, 1.8105592e-06f, 1.9282195e-06f, 2.0535261e-06f, 
  2.1869758e-06f, 2.3290978e-06f, 2.4804557e-06f, 2.6416497e-06f, 
  2.8133190e-06f, 2.9961443e-06f, 3.1908506e-06f, 3.3982101e-06f, 
  3.6190449e-06f, 3.8542308e-06f, 4.1047004e-06f, 4.3714470e-06f, 
  4.6555282e-06f, 4.9580707e-06f, 5.2802740e-06f, 5.6234160e-06f, 
  5.9888572e-06f, 6.3780469e-06f, 6.7925283e-06f, 7.2339451e-06f, 
  7.7040476e-06f, 8.2047000e-06f, 8.7378876e-06f, 9.3057248e-06f, 
  9.9104632e-06f, 1.0554501e-05f, 1.1240392e-05f, 1.1970856e-05f, 
  1.2748789e-05f, 1.3577278e-05f, 1.4459606e-05f, 1.5399272e-05f, 
  1.6400004e-05f, 1.7465768e-05f, 1.8600792e-05f, 1.9809576e-05f, 
  2.1096914e-05f, 2.2467911e-05f, 2.3928002e-05f, 2.5482978e-05f, 
  2.7139006e-05f, 2.8902651e-05f, 3.0780908e-05f, 3.2781225e-05f, 
  3.4911534e-05f, 3.7180282e-05f, 3.9596466e-05f, 4.2169667e-05f, 
  4.4910090e-05f, 4.7828601e-05f, 5.0936773e-05f, 5.4246931e-05f, 
  5.7772202e-05f, 6.1526565e-05f, 6.5524908e-05f, 6.9783085e-05f, 
  7.4317983e-05f, 7.9147585e-05f, 8.4291040e-05f, 8.9768747e-05f, 
  9.5602426e-05f, 0.00010181521f, 0.00010843174f, 0.00011547824f, 
  0.00012298267f, 0.00013097477f, 0.00013948625f, 0.00014855085f, 
  0.00015820453f, 0.00016848555f, 0.00017943469f, 0.00019109536f, 
  0.00020351382f, 0.00021673929f, 0.00023082423f, 0.00024582449f, 
  0.00026179955f, 0.00027881276f, 0.00029693158f, 0.00031622787f, 
  0.00033677814f, 0.00035866388f, 0.00038197188f, 0.00040679456f, 
  0.00043323036f, 0.00046138411f, 0.00049136745f, 0.00052329927f, 
  0.00055730621f, 0.00059352311f, 0.00063209358f, 0.00067317058f, 
  0.00071691700f, 0.00076350630f, 0.00081312324f, 0.00086596457f, 
  0.00092223983f, 0.00098217216f, 0.0010459992f,  0.0011139742f, 
  0.0011863665f,  0.0012634633f,  0.0013455702f,  0.0014330129f, 
  0.0015261382f,  0.0016253153f,  0.0017309374f,  0.0018434235f, 
  0.0019632195f,  0.0020908006f,  0.0022266726f,  0.0023713743f, 
  0.0025254795f,  0.0026895994f,  0.0028643847f,  0.0030505286f, 
  0.0032487691f,  0.0034598925f,  0.0036847358f,  0.0039241906f, 
  0.0041792066f,  0.0044507950f,  0.0047400328f,  0.0050480668f, 
  0.0053761186f,  0.0057254891f,  0.0060975636f,  0.0064938176f, 
  0.0069158225f,  0.0073652516f,  0.0078438871f,  0.0083536271f, 
  0.0088964928f,  0.009474637f,   0.010090352f,   0.010746080f, 
  0.011444421f,   0.012188144f,   0.012980198f,   0.013823725f, 
  0.014722068f,   0.015678791f,   0.016697687f,   0.017782797f, 
  0.018938423f,   0.020169149f,   0.021479854f,   0.022875735f, 
  0.024362330f,   0.025945531f,   0.027631618f,   0.029427276f, 
  0.031339626f,   0.033376252f,   0.035545228f,   0.037855157f, 
  0.040315199f,   0.042935108f,   0.045725273f,   0.048696758f, 
  0.051861348f,   0.055231591f,   0.058820850f,   0.062643361f, 
  0.066714279f,   0.071049749f,   0.075666962f,   0.080584227f, 
  0.085821044f,   0.091398179f,   0.097337747f,   0.10366330f, 
  0.11039993f,    0.11757434f,    0.12521498f,    0.13335215f, 
  0.14201813f,    0.15124727f,    0.16107617f,    0.17154380f, 
  0.18269168f,    0.19456402f,    0.20720788f,    0.22067342f, 
  0.23501402f,    0.25028656f,    0.26655159f,    0.28387361f, 
  0.30232132f,    0.32196786f,    0.34289114f,    0.36517414f, 
  0.38890521f,    0.41417847f,    0.44109412f,    0.46975890f, 
  0.50028648f,    0.53279791f,    0.56742212f,    0.60429640f, 
  0.64356699f,    0.68538959f,    0.72993007f,    0.77736504f, 
  0.82788260f,    0.88168307f,    0.9389798f,     1.0f
};


// Check if it is an ogg container
static int bvri_is_ogg(FILE* file){
    uint8 sig[4];
    fseek(file, 0, SEEK_SET);
    fread(sig, sizeof(uint8), 4, file);

    bvr_freadu8_le(file); // version

    // get the header type
    // 0x02 meaning it's the begining of the stream
    uint8 type = bvr_freadu8_le(file);

    return BVR_STRNCMP(sig, "OggS", 4) && BVR_HAS_FLAG(type, BVRI_OGG_BOS);
}

struct bvri_oggpage_s {
    uint8 header_type;
    int64 absolute_position;
    int serial_number;
    int page_number;

    uint8 lacing[BVRI_OGG_SEGMENT_SIZE];
    uint8 lacing_count;

    uint8 data[BVRI_OGG_DATA_SIZE];
    uint32 data_size;
    
    uint64 lacing_cursor;
    uint64 data_cursor;

    bool continued;
    bool eof;
};

struct bvri_vorbis_s {
    uint32 version;

    uint8 channels;
    uint32 sample_rate;
    uint32 bitrate_max;
    uint32 bitrate_nominal;
    uint32 bitrate_min;
    uint32 blocksize_0;
    uint32 blocksize_1;

    uint16 codebook_count;
    uint8 floor_count;
    uint8 residue_count;
    uint8 mapping_count;
    uint8 mode_count;

    short final_y[256];

    struct bvri_vorbis_codebook_s {
        uint16 dimension;
        uint32 entries;
        uint8 ordered;
        uint8 sparsed;

        uint8 lookup_type;
        uint32 lookup_values;

        uint32* lenghts;
        float* vqs;

        struct bvri_vorbis_huffman_s {
            // > 0 : inner node, < 0 : -(entry + 1), 0 : unassigned
            int32 (*tree)[2];
            uint32 tree_size;
        } huff;

    } codebooks[BVRI_VORBIS_CODEBOOK_MAX];

    union bvri_vorbis_floor_s{
        struct {
            uint8 floor_type;

            uint8 order;
            uint16 rate;
            uint16 bark_map_size;
            uint16 amplitude_bits;
            uint16 amplitude_offset;
            uint8 book_count;
            uint8 books[16];
        } lsp;

        struct {
            uint8 floor_type;

            uint8 partition_count;
            uint8 partitions[32];

            uint8 class_dimensions[16];
            uint8 class_subclasses[16];
            uint8 class_masterbooks[16];
            uint8 class_books[16][8];

            uint8 floor_multiplier;
            uint8 floor_rangebits;

            uint16 x_points[256];
            uint16 sort_order[256];
            uint8 neighbors[256][2];
            uint16 x_count;
        } piecewire;
    } floors[BVRI_VORBIS_FLOOR_MAX];

    struct bvri_vorbis_residue_s {
        uint8 residue_type;
        uint32 begin;
        uint32 end;
        uint32 partition_size;
        uint8 classification;
        uint8 class_book;

        uint8 cascade[64];
        uint8 books[64][8];
    } residues[BVRI_VORBIS_RESIDUE_MAX];

    struct bvri_vorbis_mapping_s {
        uint8 mapping_submaps;
        uint16 mapping_steps;
        uint32 magnitudes[256];
        uint32 angles[256];
        uint32 muxs[BVRI_VORBIS_CHANNEL_MAX]; // max two audio channels
        uint32 floors[16];
        uint32 residues[16];
    } mapping[BVRI_VORBIS_MAPPING_MAX];

    struct bvri_vorbis_mode_s {
        uint8 block_flag;
        uint16 window_type;
        uint16 transform_type;
        uint8 mapping;
    } modes[BVRI_VORBIS_MODE_MAX];

    struct bvri_vorbis_imdct_s {
        int blocksize;
        int L;
        float* tw;
        float* ftw;
        uint32* rev;
        float* buf;
    } imdct[2]; // short and long blocks

    bool ready; // setup header successfully decoded

    // overlap-add state
    float* previous; // last windowed frame of each channel
    uint32 previous_size;
    uint32 sample_capacity; // allocated samples in audio->wave
};

struct bvri_vorbis_bitread_s {
    uint8* buffer;
    uint64 size;
    uint64 byte_cursor;
    int bit_cursor;
    bool eop; // tried to read past the end of the packet
};

/**
 * https://xiph.org/ogg/doc/framing.html
 */
static uint64 bvri_oggreadpage(FILE* file, struct bvri_oggpage_s* page){
    BVR_ASSERT(page);
    
    uint8 sig[4];
    uint64 readed_bytes = 0;

    // read sig
    if(fread(sig, sizeof(uint8), 4, file) != 4 || !BVR_STRNCMP(sig, "OggS", 4)){
        return BVR_FALSE; // end of file
    }

    // version
    bvr_freadu8_le(file);

    page->header_type = bvr_freadu8_le(file);
    page->absolute_position = bvr_fread64_le(file);
    page->serial_number = bvr_fread32_le(file);
    page->page_number = bvr_fread32_le(file);

    // checksum
    bvr_fread32_le(file);

    // segment table
    page->data_size = 0;
    page->lacing_cursor = 0;
    page->data_cursor = 0;
    page->lacing_count = bvr_freadu8_le(file);
    for (size_t i = 0; i < page->lacing_count; i++)
    {
        page->lacing[i] = bvr_freadu8_le(file);
        page->data_size += page->lacing[i];
    }

    page->continued = BVR_HAS_FLAG(page->header_type, BVRI_OGG_CP);
    page->eof = BVR_HAS_FLAG(page->header_type, BVRI_OGG_EOF);
    
    readed_bytes = fread(page->data, sizeof(uint8), page->data_size, file);
    return readed_bytes == page->data_size;
}

/**
 * https://www.xiph.org/ogg/doc/framing.html
 */
static int bvri_oggnext(FILE* file, struct bvri_oggpage_s* page, struct bvr_buffer_s* packet){
    BVR_ASSERT(file);
    BVR_ASSERT(page);
    BVR_ASSERT(packet);

    uint64 packet_offset = 0;

    // make shure to have empty buffers
    if(packet->size){    
        free(packet->data);

        packet->data = NULL;
        packet->size = 0; // avail size
        packet->elemsize = 0; // used size
    }

    do
    {
        if(page->lacing_cursor >= page->lacing_count){
            if(!bvri_oggreadpage(file, page)){
                // when failed to read file
                return BVR_FALSE; 
            }
        }

        while (page->lacing_cursor < page->lacing_count)
        {
            uint8 lz = page->lacing[page->lacing_cursor++];

            packet->elemsize += lz;

            if(packet->size < packet->elemsize){
                BVR_BUFFER_REALLOC((*packet), packet->elemsize);
            }

            memcpy(packet->data + packet_offset, page->data + page->data_cursor, lz);
            packet_offset += lz;
            page->data_cursor += lz;

            if(lz < 255){
                return BVR_TRUE;
            }
        }
    } while (!page->eof);
    
    return BVR_FALSE;
}

static int bvri_is_vorbis(FILE* file){
    fseek(file, 0, SEEK_SET);

    uint8 sig[6];
    struct bvri_oggpage_s page;
    if(!bvri_oggreadpage(file, &page)){
        return BVR_FALSE;
    }
    
    // Check if this is the start of the ogg file
    if(page.page_number != 0 && !BVR_HAS_FLAG(page.header_type, BVRI_OGG_BOS)){
        return BVR_FALSE;
    }

    // set signature
    memcpy(sig, &page.data[1], sizeof(sig));

    // check for signature
    return BVR_STRNCMP(sig, "vorbis", 6);
}

/**
 * Returns the smallest number of bits to represent a number
 */
static int bvri_vorbis_ilog(int value){
    int n = 0;
    while (value > 0)
    {
        n++;
        value >>= 1;
    }

    return n;
}

/**
 * Integer comparative function
 */
// depreciated
// static int bvri_vorbis_compfunc(const void* a, const void* b) {
//     uint16* x = (uint16*) a;
//     uint16* y = (uint16*) b;
//     return *x - *y;
// }

/**
 * Vorbis formatted float casting
 */
static float bvri_vorbis_castf32(int a){
    int mantissa = a & 0x1FFFFF;
    int exponent = (a >> 21) & 0x3FF;
    int sign = (a >> 31) & 1;
    float value = mantissa * (powf(2.0f, (exponent - 788)));
    return sign ? -value : value;
}

/**
 * Return scalar length of a lookup table of 1
 * ?????
 */
static int bvri_vorbis_lookup1(struct bvri_vorbis_codebook_s* codebook){
    int rounded = (int)powf(codebook->entries, (1.0f / codebook->dimension));
    
    while (powf(rounded + 1, codebook->dimension) <= codebook->entries)
    {
        rounded++;
    }

    while (powf(rounded, codebook->dimension) > codebook->entries)
    {
        rounded--;
    }
    

    return rounded;
}

/**
 * Small bit reader function
 */
static uint32 bvri_vorbis_readbit(struct bvri_vorbis_bitread_s* reader, const int bit_count)
{
    uint32 result = 0;
    int i;

    for (i = 0; i < bit_count; i++) {
        if (reader->byte_cursor >= reader->size){
            reader->eop = true;
            return 0;
        }

        result |= (uint32)((*reader->buffer >> reader->bit_cursor) & 1) << i;

        if (++reader->bit_cursor == 8) {
            reader->bit_cursor = 0;
            reader->byte_cursor++;
            reader->buffer++;
        }
    }

    return result;
}

// huffman from  
// https://github.com/kalven/stb_vorbis/blob/master/stb_vorbis.c

/**
 * insert a new code inside a codebook huffman tree
 */
static int bvri_vorbis_huff_insert(struct bvri_vorbis_huffman_s* huff, uint32 code, int length, uint32 entry){
    BVR_ASSERT(huff);

    int node = 0;
    for (int i = length - 1; i >= 0; i--)
    {
        int bit = (code >> i) & 1;
        int next = huff->tree[node][bit];

        if(i == 0){
            if(next) {
                // no-op, code exists
                return BVR_FALSE;
            }

            huff->tree[node][bit] = -(uint32)(entry + 1);
            return BVR_TRUE;
        }
        if(next < 0){
            // already taken
            return BVR_FALSE;
        }
        if(next == 0){
            next = huff->tree_size++;
            huff->tree[node][bit] = next;
        }
        node = next;
    }

    return BVR_FALSE;
}

/**
 * initiliaze a new huffman tree for the codebook
 */
static int bvri_vorbis_create_huff(struct bvri_vorbis_codebook_s* codebook){
    BVR_ASSERT(codebook);
    
    uint32 avail[33] = {0};
    uint32 max_node = 1;

    for (size_t i = 0; i < codebook->entries; i++)
    {
        if(codebook->lenghts[i] != BVRI_VORBIS_UNUSED){
            max_node += codebook->lenghts[i];
        }
    }

    codebook->huff.tree = calloc(max_node, sizeof(*codebook->huff.tree));
    BVR_ASSERT(codebook->huff.tree);
    codebook->huff.tree_size = 1;
    
    int f = 1;
    for (size_t i = 0; i < codebook->entries; i++)
    {
        int len = codebook->lenghts[i];
        if(len == BVRI_VORBIS_UNUSED){
            continue;
        }

        uint32 code;
        if(f){
            f = 0;
            code = 0;
            for (int l = 1; l <= len; l++)
            {
                avail[l] = 1u << (32 - l);
            }
        }
        else {
            int z = len;
            while (z > 0 && !avail[z])
            {
                z--;
            }
            
            if(z == 0) {
                return BVR_FALSE;
            }

            uint32 res = avail[z];
            avail[z] = 0;
            code = res >> (32 - len);

            for (size_t y = len; y > z; y--)
            {
                avail[y] = res + (1u << (32 - y));
            }
        }

        if(!bvri_vorbis_huff_insert(&codebook->huff, code, len, i)){
            return BVR_FALSE;
        }
    }

    // a codebook with a single entry of length 1 accepts both bit values
    if(codebook->huff.tree_size == 1 && codebook->huff.tree[0][0] < 0){
        codebook->huff.tree[0][1] = codebook->huff.tree[0][0];
    }

    return BVR_TRUE;
}

/**
 * destory and free the huffman tree of a codebook
 */
static void bvri_vorbis_destroy_huff(struct bvri_vorbis_codebook_s* codebook){
    free(codebook->huff.tree);
    codebook->huff.tree = NULL;
    codebook->huff.tree_size = 0;
}

static int bvri_vorbis_codebook_decode(struct bvri_vorbis_bitread_s* r, struct bvri_vorbis_codebook_s* cb){
    int node = 0;

    for (;;) {
        int next = cb->huff.tree[node][bvri_vorbis_readbit(r, 1)];
        
        // end of packet or unassigned code
        if (r->eop || next == 0){
            r->eop = true;
            return -1;
        }

        if (next < 0){
            return -next - 1;
        } 

        node = next;
    }
}

/**
 * vorbis render point function implementation
 */
static int bvri_vrobis_render_point(int x0, int y0, int x1, int y1, int x){
    int dy = y1 - y0, adx = x1 - x0, ady = abs(dy);
    int off = (ady * (x - x0)) / adx;
    return dy < 0 ? y0 - off : y0 + off;
}

/**
 * vorbis render line function implementation
 */
static void bvri_vrobis_render_line(int x0, int y0, int x1, int y1, float *out, int n){
    int dy = y1 - y0, adx = x1 - x0, ady = abs(dy);
    int base = dy / adx, sy = dy < 0 ? base - 1 : base + 1;
    int x = x0, y = y0, err = 0;

    ady -= abs(base) * adx;

    if (x < n){
        out[x] = __vorbis_floor1_db[y < 0 ? 0 : y > 255 ? 255: y];
    }

    for (x = x0 + 1; x < x1 && x < n; x++){
        err += ady;

        if (err >= adx)
        {
            err -= adx;
            y += sy;
        }
        else {
            y += base;
        }

        out[x] = __vorbis_floor1_db[y < 0 ? 0 : y > 255 ? 255: y];
    }
}

static int bvri_vorbis_imdct_init(struct bvri_vorbis_imdct_s* imdct, int n) {
    int M = n / 2, L = n / 4;
    int bits = 0;
    
    while ((1 << bits) < L){
        bits++;
    }

    imdct->blocksize = n;
    imdct->L = L;
    imdct->tw = (float*)malloc(sizeof(float) * 2 * L);
    imdct->ftw = (float *)malloc(sizeof(float) * L);
    imdct->rev = (uint32 *)malloc(sizeof(uint32) * L);
    imdct->buf = (float *)malloc(sizeof(float) * n);

    if (!imdct->tw || !imdct->ftw || !imdct->rev || !imdct->buf){
        return BVR_FALSE;
    }

    for (int j = 0; j < L; j++){
        double a = BVR_PI * (j + 0.125) / M;
        imdct->tw[2 * j] = (float)cos(a);
        imdct->tw[2 * j + 1] = (float)-sin(a);

        uint32 r = 0;
        for (int b = 0; b < bits; b++){
            if (j & (1 << b)){
                r |= 1u << (bits - 1 - b);
            }
        }
        imdct->rev[j] = r;
    }

    for (int j = 0; j < L / 2; j++){
        double a = 2.0 * BVR_PI * j / L;
        imdct->ftw[2 * j] = (float)cos(a);
        imdct->ftw[2 * j + 1] = (float)-sin(a);
    }

    return BVR_TRUE;
}

static void bvri_vorbis_imdct_free(struct bvri_vorbis_imdct_s* imdct)
{
    free(imdct->tw);
    free(imdct->ftw);
    free(imdct->rev);
    free(imdct->buf);
    memset(imdct, 0, sizeof(*imdct));
}

/**
 * in place radix-2 FFT on L interleaved complex values
 */
static void bvri_vorbis_fft(const struct bvri_vorbis_imdct_s* imdct, float *c)
{
    int L = imdct->L;

    for (int i = 0; i < L; i++)
    {
        uint32 j = imdct->rev[i];
        if (j > (uint32)i)
        {
            float re = c[2 * i], im = c[2 * i + 1];
            c[2 * i] = c[2 * j];
            c[2 * i + 1] = c[2 * j + 1];
            c[2 * j] = re;
            c[2 * j + 1] = im;
        }
    }

    for (int len = 2; len <= L; len <<= 1)
    {
        int half = len >> 1, step = L / len;
        for (int i = 0; i < L; i += len)
        {
            for (int j = 0; j < half; j++)
            {
                float wr = imdct->ftw[2 * j * step], wi = imdct->ftw[2 * j * step + 1];
                float *a = &c[2 * (i + j)];
                float *b = &c[2 * (i + j + half)];
                float br = b[0] * wr - b[1] * wi;
                float bi = b[0] * wi + b[1] * wr;
                b[0] = a[0] - br;
                b[1] = a[1] - bi;
                a[0] += br;
                a[1] += bi;
            }
        }
    }
}

/**
 * X : N/2 coefficients, y : N samples (not windowed)
 */
static void bvri_vorbis_imdct(const struct bvri_vorbis_imdct_s *t, const float *X, float *y)
{
    int N = t->blocksize, M = N / 2, L = N / 4;
    float *c = t->buf;
    float *u = t->buf + M;

    for (int n = 0; n < L; n++)
    {
        float re = X[2 * n], im = X[M - 1 - 2 * n];
        float wr = t->tw[2 * n], wi = t->tw[2 * n + 1];
        c[2 * n] = re * wr - im * wi;
        c[2 * n + 1] = re * wi + im * wr;
    }

    bvri_vorbis_fft(t, c);

    for (int p = 0; p < L; p++)
    {
        float re = c[2 * p], im = c[2 * p + 1];
        float wr = t->tw[2 * p], wi = t->tw[2 * p + 1];
        u[2 * p] = re * wr - im * wi;
        u[M - 1 - 2 * p] = -(re * wi + im * wr);
    }

    for (int i = 0; i < M / 2; i++){
        y[i] = u[i + M / 2];
    }

    for (int i = M / 2; i < 3 * M / 2; i++){
        y[i] = -u[3 * M / 2 - 1 - i];
    }

    for (int i = 3 * M / 2; i < 2 * M; i++){
        y[i] = -u[i - 3 * M / 2];
    }
}

/**
 * https://www.xiph.org/vorbis/doc/Vorbis_I_spec.pdf
 */
static int bvri_vorbis_decodeheader(struct bvri_vorbis_s *vorbis, const uint8* c_packet, const uint64 packet_size)
{
    BVR_ASSERT(vorbis);
    BVR_ASSERT(c_packet);
    BVR_ASSERT(packet_size);

    struct bvri_vorbis_bitread_s stream;
    stream.buffer = c_packet;
    stream.size = packet_size;
    stream.byte_cursor = 0;
    stream.bit_cursor = 0;
    stream.eop = false;

    switch (bvr_mread8_le(&stream.buffer))
    {
    case 0x1:
        // align packet pointer
        BVR_ASSERT(packet_size >= 30);
        stream.buffer = &c_packet[7];

        /* information packet */
        vorbis->version = bvr_mread32_le(&stream.buffer);
        vorbis->channels = bvr_mread8_le(&stream.buffer);
        vorbis->sample_rate = bvr_mread32_le(&stream.buffer);
        vorbis->bitrate_max = bvr_mread32_le(&stream.buffer);
        vorbis->bitrate_nominal = bvr_mread32_le(&stream.buffer);
        vorbis->bitrate_min = bvr_mread32_le(&stream.buffer);
        stream.size = packet_size - (stream.buffer - c_packet);
        vorbis->blocksize_0 = 1u << bvri_vorbis_readbit(&stream, 4);
        vorbis->blocksize_1 = 1u << bvri_vorbis_readbit(&stream, 4);

        if(!bvri_vorbis_readbit(&stream, 1) || !vorbis->sample_rate ||
            !vorbis->channels || vorbis->channels > BVRI_VORBIS_CHANNEL_MAX ||
            vorbis->blocksize_0 < 64 || vorbis->blocksize_1 > 8192 ||
            vorbis->blocksize_0 > vorbis->blocksize_1 || vorbis->imdct[0].blocksize){
            return BVR_FALSE;
        }

        if(!bvri_vorbis_imdct_init(&vorbis->imdct[0], vorbis->blocksize_0) ||
            !bvri_vorbis_imdct_init(&vorbis->imdct[1], vorbis->blocksize_1)){
            return BVR_FALSE;
        }

        vorbis->previous = calloc((size_t)vorbis->channels * vorbis->blocksize_1, sizeof(float));
        BVR_ASSERT(vorbis->previous);
        break;

    case 0x3:
        /* comment packet do nothing for now */
        break;

    case 0x5:
        /* setup packet */

        // align packet pointer
        stream.buffer = &c_packet[7];
        stream.size = packet_size - 7;

        if(!vorbis->previous || vorbis->ready){
            return BVR_FALSE;
        }

        // decode codebooks
        {    
            uint32 codebook_sig;

            vorbis->codebook_count = bvri_vorbis_readbit(&stream, 8) + 1;
            BVR_ASSERT(vorbis->codebook_count <= BVRI_VORBIS_CODEBOOK_MAX);

            for (size_t i = 0; i < vorbis->codebook_count; i++)
            {
                // check for codebook signature
                codebook_sig = bvri_vorbis_readbit(&stream, 24);

                // not a valid codebook
                if(codebook_sig != 0x564342){
                    return BVR_FALSE;
                }

                vorbis->codebooks[i].dimension = bvri_vorbis_readbit(&stream, 16);
                vorbis->codebooks[i].entries = bvri_vorbis_readbit(&stream, 24);
                vorbis->codebooks[i].ordered = bvri_vorbis_readbit(&stream, 1);

                if(!vorbis->codebooks[i].dimension || !vorbis->codebooks[i].entries){
                    return BVR_FALSE;
                }

                vorbis->codebooks[i].lenghts = malloc(vorbis->codebooks[i].entries * sizeof(uint32));
                vorbis->codebooks[i].vqs = malloc(vorbis->codebooks[i].entries * vorbis->codebooks[i].dimension * sizeof(float));
                BVR_ASSERT(vorbis->codebooks[i].lenghts);
                BVR_ASSERT(vorbis->codebooks[i].vqs);

                // if is ordered
                if(vorbis->codebooks[i].ordered){
                    uint32 current_entry = 0;
                    uint32 current_length = bvri_vorbis_readbit(&stream, 5) + 1;
                    uint32 bit_count = 0;
                    uint32 packed_lengths = 0;

                    while (current_entry < vorbis->codebooks[i].entries)
                    {
                        bit_count = bvri_vorbis_ilog(vorbis->codebooks[i].entries - current_entry);
                        packed_lengths = bvri_vorbis_readbit(&stream, bit_count);

                        if(stream.eop || current_length > 32 ||
                            packed_lengths > vorbis->codebooks[i].entries - current_entry){
                            return BVR_FALSE;
                        }

                        for (size_t p = 0; p < packed_lengths; p++)
                        {
                            vorbis->codebooks[i].lenghts[current_entry++] = current_length;  
                        }
                        
                        current_length++;
                    }
                }
                else {
                    uint32 current_entry = 0;

                    vorbis->codebooks[i].sparsed = bvri_vorbis_readbit(&stream, 1);

                    for (size_t y = 0; y < vorbis->codebooks[i].entries; y++)
                    {
                        uint32 current_length = 0; 
                        
                        if(vorbis->codebooks[i].sparsed){
                            uint8 flag = bvri_vorbis_readbit(&stream, 1);
                            
                            // check for flag
                            if(flag){
                                current_length = bvri_vorbis_readbit(&stream, 5) + 1;
                            }   
                            else {
                                current_length = BVRI_VORBIS_UNUSED;
                            }                         
                        }
                        else {
                            current_length = bvri_vorbis_readbit(&stream, 5) + 1;
                        }
                        
                        vorbis->codebooks[i].lenghts[current_entry++] = current_length;
                    }
                    
                }

                vorbis->codebooks[i].lookup_type = bvri_vorbis_readbit(&stream, 4);
                BVR_ASSERT(vorbis->codebooks[i].lookup_type <= 2);

                if(vorbis->codebooks[i].lookup_type > 0) {
                    uint32* unpacked_vectors = NULL;
                    float minimum = bvri_vorbis_castf32(bvri_vorbis_readbit(&stream, 32));
                    float delta = bvri_vorbis_castf32(bvri_vorbis_readbit(&stream, 32));
                    uint8 bits = bvri_vorbis_readbit(&stream, 4) + 1;
                    uint8 seq = bvri_vorbis_readbit(&stream, 1);

                    if(vorbis->codebooks[i].lookup_type == 1){
                        // type 1
                        vorbis->codebooks[i].lookup_values = bvri_vorbis_lookup1(&vorbis->codebooks[i]);
                    }
                    else {
                        // type 2
                        vorbis->codebooks[i].lookup_values = vorbis->codebooks[i].entries * vorbis->codebooks[i].dimension;
                    }

                    unpacked_vectors = malloc(vorbis->codebooks[i].lookup_values * sizeof(uint32));
                    BVR_ASSERT(unpacked_vectors);

                    // read each unpacked vectors from stream
                    for (size_t y = 0; y < vorbis->codebooks[i].lookup_values; y++)
                    {
                        unpacked_vectors[y] = bvri_vorbis_readbit(&stream, bits);
                    }
                    
                    for (size_t e = 0; e < vorbis->codebooks[i].entries; e++)
                    {
                        float last = 0.0f;
                        float value = 0.0f;
                        uint32 index;
                        uint32 multiplicand_offset = 0;

                        if(vorbis->codebooks[i].lookup_type == 1){
                            // type 1
                            int index_divisor = 1;
                            int lookup = bvri_vorbis_lookup1(&vorbis->codebooks[i]);

                            for (size_t d = 0; d < vorbis->codebooks[i].dimension; d++)
                            {
                                index = e * vorbis->codebooks[i].dimension + d;

                                multiplicand_offset = e / index_divisor % lookup;
                                value = unpacked_vectors[multiplicand_offset] * delta + minimum + last;

                                vorbis->codebooks[i].vqs[index] = value;
                                if(seq){
                                    last = value;
                                }

                                index_divisor *= lookup;
                            }
                            
                        }
                        else {
                            // type 2
                            multiplicand_offset = e * vorbis->codebooks[i].dimension;

                            for (size_t d = 0; d < vorbis->codebooks[i].dimension; d++)
                            {
                                index = e * vorbis->codebooks[i].dimension + d;
                                value = unpacked_vectors[multiplicand_offset + d] * delta + minimum + last;

                                vorbis->codebooks[i].vqs[index] = value;
                                if(seq){
                                    last = value;
                                }
                            }
                            
                        }
                    }
                    
                    // BVR_PRINTF("minimum %f delta %f bits %i", minimum, delta, bits);

                    free(unpacked_vectors);
                }
                else {
                    // no-op
                }

                // create the huffman tree
                if(stream.eop || !bvri_vorbis_create_huff(&vorbis->codebooks[i])){
                    return BVR_FALSE;
                }

                // BVR_PRINTF("dimension %i entries %i order %i", vorbis->codebooks[i].dimension, vorbis->codebooks[i].entries, vorbis->codebooks[i].ordered);
            }
        }

        // check for time domain
        {
            uint16 time_count = bvri_vorbis_readbit(&stream, 6) + 1;
            for (size_t i = 0; i < time_count; i++)
            {
                if(bvri_vorbis_readbit(&stream, 16) != 0){
                    return BVR_FALSE;
                }
            }
        }

        // decode floors
        {
            vorbis->floor_count = bvri_vorbis_readbit(&stream, 6) + 1;
            BVR_ASSERT(vorbis->floor_count <= BVRI_VORBIS_FLOOR_MAX);

            for (size_t i = 0; i < vorbis->floor_count; i++)
            {
                vorbis->floors[i].lsp.floor_type = bvri_vorbis_readbit(&stream, 16);
                BVR_ASSERT(vorbis->floors[i].lsp.floor_type <= 1);
                
                if(vorbis->floors[i].lsp.floor_type == 0){
                    // support old floor type (Line Spectral Pair)
                    // may not support?
                    vorbis->floors[i].lsp.order = bvri_vorbis_readbit(&stream, 8);
                    vorbis->floors[i].lsp.rate = bvri_vorbis_readbit(&stream, 16);
                    vorbis->floors[i].lsp.bark_map_size = bvri_vorbis_readbit(&stream, 16);
                    vorbis->floors[i].lsp.amplitude_bits = bvri_vorbis_readbit(&stream, 6);
                    vorbis->floors[i].lsp.amplitude_offset = bvri_vorbis_readbit(&stream, 8);
                    vorbis->floors[i].lsp.book_count = bvri_vorbis_readbit(&stream, 4) + 1;

                    for (size_t b = 0; b < vorbis->floors[i].lsp.book_count; b++)
                    {
                        vorbis->floors[i].lsp.books[b] = bvri_vorbis_readbit(&stream, 8);
                    }
                }
                else {
                    // support for piecewire straight line
                    int max_partition = -1;

                    vorbis->floors[i].piecewire.partition_count = bvri_vorbis_readbit(&stream, 5);
                    for (size_t p = 0; p < vorbis->floors[i].piecewire.partition_count; p++)
                    {
                        vorbis->floors[i].piecewire.partitions[p] = bvri_vorbis_readbit(&stream, 4);
                        max_partition = MAX(max_partition, vorbis->floors[i].piecewire.partitions[p]);
                    }

                    for (int m = 0; m <= max_partition; m++)
                    {
                        vorbis->floors[i].piecewire.class_dimensions[m] = bvri_vorbis_readbit(&stream, 3) + 1;
                        vorbis->floors[i].piecewire.class_subclasses[m] = bvri_vorbis_readbit(&stream, 2);
                        vorbis->floors[i].piecewire.class_masterbooks[m] = 0;

                        if(vorbis->floors[i].piecewire.class_subclasses[m]){
                            vorbis->floors[i].piecewire.class_masterbooks[m] = bvri_vorbis_readbit(&stream, 8);
                            if(vorbis->floors[i].piecewire.class_masterbooks[m] >= vorbis->codebook_count){
                                return BVR_FALSE;
                            }
                        }

                        for (int j = 0; j < (1 << vorbis->floors[i].piecewire.class_subclasses[m]); j++)
                        {
                            vorbis->floors[i].piecewire.class_books[m][j] = bvri_vorbis_readbit(&stream, 8) - 1;
                            if(vorbis->floors[i].piecewire.class_books[m][j] != BVRI_VORBIS_UNUSED &&
                                vorbis->floors[i].piecewire.class_books[m][j] >= vorbis->codebook_count){
                                return BVR_FALSE;
                            }
                        }
                    }

                    vorbis->floors[i].piecewire.floor_multiplier = bvri_vorbis_readbit(&stream, 2) + 1;
                    vorbis->floors[i].piecewire.floor_rangebits = bvri_vorbis_readbit(&stream, 4);

                    vorbis->floors[i].piecewire.x_points[0] = 0;
                    vorbis->floors[i].piecewire.x_points[1] = pow(2, vorbis->floors[i].piecewire.floor_rangebits);
                    vorbis->floors[i].piecewire.x_count = 2;

                    uint32 class = 0;
                    for (size_t p = 0; p < vorbis->floors[i].piecewire.partition_count; p++)
                    {
                        class = vorbis->floors[i].piecewire.partitions[p];

                        for (size_t j = 0; j < vorbis->floors[i].piecewire.class_dimensions[class]; j++)
                        {
                            vorbis->floors[i].piecewire.x_points[vorbis->floors[i].piecewire.x_count++] 
                                = bvri_vorbis_readbit(&stream, vorbis->floors[i].piecewire.floor_rangebits);
                        }
                    }

                    // sort x points
                    // qsort(
                    //     vorbis->floors[i].piecewire.x_points, 
                    //     vorbis->floors[i].piecewire.x_count,
                    //     sizeof(uint16), bvri_vorbis_compfunc
                    // );

                    // calculate neighbors
                    vorbis->floors[i].piecewire.neighbors[0][0] = 0;
                    vorbis->floors[i].piecewire.neighbors[0][1] = 0;
                    vorbis->floors[i].piecewire.neighbors[1][0] = 0;
                    vorbis->floors[i].piecewire.neighbors[1][1] = 0;

                    for (size_t n = 2; n < vorbis->floors[i].piecewire.x_count; n++)
                    {
                        uint16 low_neighbor = 0; 
                        uint16 high_neighbor = BVR_UINT16_MAX; 
                        int low_index = 0;
                        int high_index = 0;

                        for (size_t m = 0; m < n; m++)
                        {
                            if(vorbis->floors[i].piecewire.x_points[m] > low_neighbor && 
                                vorbis->floors[i].piecewire.x_points[m] < vorbis->floors[i].piecewire.x_points[n]){

                                low_neighbor = vorbis->floors[i].piecewire.x_points[m];
                                low_index = m;
                            }
                            
                            if(vorbis->floors[i].piecewire.x_points[m] < high_neighbor &&
                                vorbis->floors[i].piecewire.x_points[m] > vorbis->floors[i].piecewire.x_points[n]){

                                high_neighbor = vorbis->floors[i].piecewire.x_points[m];
                                high_index = m;
                            }
                        }
                        
                        vorbis->floors[i].piecewire.neighbors[n][0] = low_index;
                        vorbis->floors[i].piecewire.neighbors[n][1] = high_index;
                    }

                    // BVR_PRINTF("partition count %i, point count %i", vorbis->floors[i].piecewire.partition_count, vorbis->floors[i].piecewire.x_count);                

                    // define the sort order by using indices
                    for (size_t k = 0; k < vorbis->floors[i].piecewire.x_count; k++)
                    {
                        int l = k;
                        while (l > 0 && 
                            vorbis->floors[i].piecewire.x_points[vorbis->floors[i].piecewire.sort_order[l - 1]] > 
                            vorbis->floors[i].piecewire.x_points[k]){

                            vorbis->floors[i].piecewire.sort_order[l] = vorbis->floors[i].piecewire.sort_order[l - 1];
                            l--;
                        }

                        vorbis->floors[i].piecewire.sort_order[l] = k;
                    }

                    // two points cannot share the same position
                    for (size_t k = 1; k < vorbis->floors[i].piecewire.x_count; k++)
                    {
                        if(vorbis->floors[i].piecewire.x_points[vorbis->floors[i].piecewire.sort_order[k]] ==
                            vorbis->floors[i].piecewire.x_points[vorbis->floors[i].piecewire.sort_order[k - 1]]){
                            return BVR_FALSE;
                        }
                    }
                }
            }
        }

        // read residues
        {
            vorbis->residue_count = bvri_vorbis_readbit(&stream, 6) + 1;
            BVR_ASSERT(vorbis->residue_count <= BVRI_VORBIS_RESIDUE_MAX);

            for (size_t i = 0; i < vorbis->residue_count; i++)
            {
                vorbis->residues[i].residue_type = bvri_vorbis_readbit(&stream, 16);
                BVR_ASSERT(vorbis->residues[i].residue_type <= 2);

                vorbis->residues[i].begin = bvri_vorbis_readbit(&stream, 24);
                vorbis->residues[i].end = bvri_vorbis_readbit(&stream, 24);
                vorbis->residues[i].partition_size = bvri_vorbis_readbit(&stream, 24) + 1;
                vorbis->residues[i].classification = bvri_vorbis_readbit(&stream, 6) + 1;
                vorbis->residues[i].class_book = bvri_vorbis_readbit(&stream, 8);
                if(vorbis->residues[i].class_book >= vorbis->codebook_count){
                    return BVR_FALSE;
                }

                for (size_t c = 0; c < vorbis->residues[i].classification; c++)
                {
                    uint8 high_bit = 0;
                    uint8 low_bit = bvri_vorbis_readbit(&stream, 3);

                    if(bvri_vorbis_readbit(&stream, 1)){
                        high_bit = bvri_vorbis_readbit(&stream, 5);
                    }

                    vorbis->residues[i].cascade[c] = high_bit * 8 + low_bit;
                }

                for (size_t c = 0; c < vorbis->residues[i].classification; c++)
                {
                    for (size_t b = 0; b < 8; b++)
                    {
                        vorbis->residues[i].books[c][b] = BVRI_VORBIS_UNUSED;
                        if(vorbis->residues[i].cascade[c] & (1 << b)){
                            vorbis->residues[i].books[c][b] = bvri_vorbis_readbit(&stream, 8);
                            if(vorbis->residues[i].books[c][b] >= vorbis->codebook_count ||
                                !vorbis->codebooks[vorbis->residues[i].books[c][b]].lookup_type){
                                return BVR_FALSE;
                            }
                        }
                    }
                }                
            }
        }

        // read mappings
        {
            vorbis->mapping_count = bvri_vorbis_readbit(&stream, 6) + 1;
            BVR_ASSERT(vorbis->channels); // check for audio channels
            BVR_ASSERT(vorbis->mapping_count <= BVRI_VORBIS_MAPPING_MAX);

            for (size_t i = 0; i < vorbis->mapping_count; i++)
            {
                uint16 mapping_type = bvri_vorbis_readbit(&stream, 16);
                BVR_ASSERT(mapping_type == 0);

                vorbis->mapping[i].mapping_submaps = 1;
                if(bvri_vorbis_readbit(&stream, 1)){
                    vorbis->mapping[i].mapping_submaps = bvri_vorbis_readbit(&stream, 4) + 1;
                }

                vorbis->mapping[i].mapping_steps = 0;
                if(bvri_vorbis_readbit(&stream, 1)){
                    // polar channel mapping

                    vorbis->mapping[i].mapping_steps = bvri_vorbis_readbit(&stream, 8) + 1;
                    for (size_t j = 0; j < vorbis->mapping[i].mapping_steps; j++)
                    {
                        vorbis->mapping[i].magnitudes[j] = bvri_vorbis_readbit(&stream, bvri_vorbis_ilog(vorbis->channels - 1));    
                        vorbis->mapping[i].angles[j] = bvri_vorbis_readbit(&stream, bvri_vorbis_ilog(vorbis->channels - 1));    

                        if(vorbis->mapping[i].magnitudes[j] == vorbis->mapping[i].angles[j] ||
                            vorbis->mapping[i].magnitudes[j] >= vorbis->channels ||
                            vorbis->mapping[i].angles[j] >= vorbis->channels){
                            return BVR_FALSE;
                        }
                    }
                }

                bvri_vorbis_readbit(&stream, 2); // unused fields
                if(vorbis->mapping[i].mapping_submaps > 1){
                    for (size_t j = 0; j < vorbis->channels; j++)
                    {
                        if(j < BVRI_VORBIS_CHANNEL_MAX){
                            vorbis->mapping[i].muxs[j] = bvri_vorbis_readbit(&stream, 4);
                            BVR_ASSERT(vorbis->mapping[i].muxs[j] < vorbis->mapping[i].mapping_submaps);
                        }
                        else {
                            // skip to avoid channel overflow
                            bvri_vorbis_readbit(&stream, 4);
                        }
                    }
                }

                for (size_t j = 0; j < vorbis->mapping[i].mapping_submaps; j++)
                {
                    bvri_vorbis_readbit(&stream, 8); // discard
                    vorbis->mapping[i].floors[j] = bvri_vorbis_readbit(&stream, 8);
                    vorbis->mapping[i].residues[j] = bvri_vorbis_readbit(&stream, 8);

                    BVR_ASSERT(vorbis->mapping[i].floors[j] < vorbis->floor_count);
                    BVR_ASSERT(vorbis->mapping[i].residues[j] < vorbis->residue_count);
                }
            }
        }

        // read modes
        {
            vorbis->mode_count = bvri_vorbis_readbit(&stream, 6) + 1;
            BVR_ASSERT(vorbis->mode_count <= BVRI_VORBIS_MODE_MAX);

            for (size_t i = 0; i < vorbis->mode_count; i++)
            {
                vorbis->modes[i].block_flag = bvri_vorbis_readbit(&stream, 1);
                vorbis->modes[i].window_type = bvri_vorbis_readbit(&stream, 16);
                vorbis->modes[i].transform_type = bvri_vorbis_readbit(&stream, 16);
                vorbis->modes[i].mapping = bvri_vorbis_readbit(&stream, 8);

                BVR_ASSERT(vorbis->modes[i].mapping < vorbis->mapping_count);
            }
            
        }
        
        // framing flag
        if(!bvri_vorbis_readbit(&stream, 1) || stream.eop){
            return BVR_FALSE;
        }

        vorbis->ready = true;
        break;

    default:
        BVR_PRINT("invalid packet type!");
        return BVR_FALSE;
    }

    return BVR_TRUE;
}

static int bvri_vorbis_decodeaudio(struct bvri_vorbis_s* vorbis, bvr_audio_t* audio, const uint8* c_packet, const uint64 packet_size){
    BVR_ASSERT(vorbis);
    BVR_ASSERT(c_packet);
    BVR_ASSERT(packet_size);

    struct bvri_vorbis_bitread_s stream;
    stream.buffer = c_packet;
    stream.size = packet_size;
    stream.byte_cursor = 0;
    stream.bit_cursor = 0;
    stream.eop = false;

    struct {
        uint8 mode;
        uint8 mapping;
    } packet;

    struct {
        uint16 blocksize;

        uint8 prev_window_flag;
        uint8 new_window_flag;

        uint32 window_center;
        uint32 left_win_start;
        uint32 left_win_end;
        uint32 left_win_n;
        
        uint32 right_win_start;
        uint32 right_win_end;
        uint32 right_win_n;

        // maybe use malloc instead?
        float* window;
    } window;

    // check for audio packet
    if(bvri_vorbis_readbit(&stream, 1) != 0){
        return BVR_FALSE;
    }

    packet.mode = bvri_vorbis_readbit(&stream, bvri_vorbis_ilog(vorbis->mode_count - 1));
    if(packet.mode >= vorbis->mode_count){
        return BVR_FALSE;
    }

    packet.mapping = vorbis->modes[packet.mode].mapping;
    BVR_ASSERT(packet.mapping < vorbis->mapping_count);

    window.blocksize = vorbis->blocksize_0;
    
    if(vorbis->modes[packet.mode].block_flag){
        window.blocksize = vorbis->blocksize_1;
    }

    // only long blocks store the shape of their neighbors
    window.prev_window_flag = 0;
    window.new_window_flag = 0;
    if(vorbis->modes[packet.mode].block_flag){
        window.prev_window_flag = bvri_vorbis_readbit(&stream, 1);
        window.new_window_flag = bvri_vorbis_readbit(&stream, 1);
    }
    window.window_center = window.blocksize / 2;

    // left side is a hybrid window for laping with a short block 
    if(!window.prev_window_flag && vorbis->modes[packet.mode].block_flag){    
        window.left_win_start = window.blocksize / 4 - vorbis->blocksize_0 / 4;
        window.left_win_end = window.blocksize / 4 + vorbis->blocksize_0 / 4;
        window.left_win_n = vorbis->blocksize_0 / 2;
    }
    else {
        // left half win have normal long shape
        window.left_win_start = 0;
        window.left_win_end = window.window_center;
        window.left_win_n = window.blocksize / 2;
    }

    // right side is a hybrid win for laping with a short block
    if(!window.new_window_flag && vorbis->modes[packet.mode].block_flag){
        window.right_win_start = window.blocksize * 3 / 4 - vorbis->blocksize_0 / 4;
        window.right_win_end = window.blocksize * 3 / 4  + vorbis->blocksize_0 / 4;
        window.right_win_n = vorbis->blocksize_0 / 2;
    }
    else {
        // right half win have normal long shape
        window.right_win_start = window.window_center;
        window.right_win_end = window.blocksize;
        window.right_win_n = window.blocksize / 2;
    }

    // set all to zero
    window.window = calloc(window.blocksize, sizeof(float));
    BVR_ASSERT(window.window);

    // create left side window
    for (size_t i = window.left_win_start; i < window.left_win_end; i++)
    {
        float offset = i - window.left_win_start + 0.5f;
        window.window[i] = sinf(BVR_HALF_PI * powf(sinf(offset / window.left_win_n * BVR_HALF_PI), 2));
    }

    // set the center to be 1
    for (size_t i = window.left_win_end; i < window.right_win_start; i++)
    {
        window.window[i] = 1.0f;
    }
    
    // create right side window
    for (size_t i = window.right_win_start; i < window.right_win_end; i++)
    {
        float offset = i - window.right_win_start + 0.5f;
        window.window[i] = sinf(BVR_HALF_PI * powf(sinf(offset / window.right_win_n * BVR_HALF_PI + BVR_HALF_PI), 2));
    }

    uint8 nzero[BVRI_VORBIS_CHANNEL_MAX];

    // floor curves, then residue vectors, then one frame of samples
    const uint32 half = window.window_center;
    float* floors = calloc((size_t)vorbis->channels * half, sizeof(float));
    float* residues = calloc((size_t)vorbis->channels * half, sizeof(float));
    float* frame = malloc((size_t)vorbis->channels * window.blocksize * sizeof(float));
    BVR_ASSERT(floors && residues && frame);
    
    // do floots
    for (size_t channel = 0; channel < vorbis->channels; channel++)
    {
        union bvri_vorbis_floor_s* floor;
        float* floor_out = floors + channel * half;

        uint16 submap = vorbis->mapping[packet.mapping].muxs[channel];
        floor = &vorbis->floors[vorbis->mapping[packet.mapping].floors[submap]];
        
        if(floor->lsp.floor_type == 0){
            // do lsp packet decode
            BVR_ASSERT(0 || "unsupported packet type");
        }
        else {
            // do piecewire packet decode
            static int range_const[4] = { 256, 128, 86, 64 };

            uint8 step2[256];

            // get the non zero value
            nzero[channel] = bvri_vorbis_readbit(&stream, 1);
            if(!nzero[channel]){
                continue; // unused channel, floor stays at zero
            }

            int range = range_const[floor->piecewire.floor_multiplier - 1];
            int offset = 2;

            vorbis->final_y[0] = bvri_vorbis_readbit(&stream, bvri_vorbis_ilog(range - 1));
            vorbis->final_y[1] = bvri_vorbis_readbit(&stream, bvri_vorbis_ilog(range - 1));

            for (size_t j = 0; j < floor->piecewire.partition_count; j++)
            {
                int pclass = floor->piecewire.partitions[j];
                int cdim = floor->piecewire.class_dimensions[pclass];
                int cbits = floor->piecewire.class_subclasses[pclass];
                int csub = (1 << cbits) - 1; // 2 exp cbits
                int cval = 0;

                if(cbits > 0){
                    cval = bvri_vorbis_codebook_decode(&stream, &vorbis->codebooks[floor->piecewire.class_masterbooks[pclass]]);
                }

                for (size_t k = 0; k < cdim; k++)
                {
                    int book = floor->piecewire.class_books[pclass][cval & csub];
                    cval >>= cbits;

                    if(book != BVRI_VORBIS_UNUSED){
                        vorbis->final_y[offset++] = bvri_vorbis_codebook_decode(&stream, &vorbis->codebooks[book]);
                    }
                    else {
                        vorbis->final_y[offset++] = 0;
                    }
                }
            }

            // a truncated floor means the channel is unused
            if(stream.eop){
                nzero[channel] = 0;
                continue;
            }

            step2[0] = 1;
            step2[1] = 1;
            for (size_t i = 2; i < floor->piecewire.x_count; i++)
            {
                int low = floor->piecewire.neighbors[i][0];
                int high = floor->piecewire.neighbors[i][1];
                int prediction = bvri_vrobis_render_point(
                    floor->piecewire.x_points[low],
                    vorbis->final_y[low],
                    floor->piecewire.x_points[high],
                    vorbis->final_y[high],
                    floor->piecewire.x_points[i]
                );

                int val = vorbis->final_y[i];
                int highroom = range - prediction;
                int lowroom = prediction;
                int room = 2 * MIN(highroom, lowroom);

                if (val) {
                    step2[low] = 1;
                    step2[high] = 1; 
                    step2[i] = 1;

                    if (val >= room) {
                        if(highroom > lowroom){
                            vorbis->final_y[i] = val - lowroom + prediction;
                        }
                        else {
                            vorbis->final_y[i] = prediction - val + highroom - 1;
                        }
                    } else {
                        if(val & 1){
                            vorbis->final_y[i] = prediction - ((val + 1) >> 1);
                        }
                        else {
                            vorbis->final_y[i] = prediction + (val >> 1);
                        }
                    }
                } else {
                    step2[i] = 0;
                    vorbis->final_y[i] = prediction;
                }
            }

            int hx = 0;
            int lx = 0;
            int ly = vorbis->final_y[floor->piecewire.sort_order[0]] * floor->piecewire.floor_multiplier;
            int hy = ly;
            for (size_t i = 1; i < floor->piecewire.x_count; i++)
            {
                int index = floor->piecewire.sort_order[i];
                if(step2[index]){
                    hy = vorbis->final_y[index] * floor->piecewire.floor_multiplier;
                    hx = floor->piecewire.x_points[index];
                    bvri_vrobis_render_line(lx, ly, hx, hy, floor_out, half);
                    lx = hx;
                    ly = hy;
                }
            }

            if(hx < window.window_center){
                bvri_vrobis_render_line(hx, hy, half, hy, floor_out, half);
            }
            
        }
    }

    // coupled channels
    for (size_t i = 0; i < vorbis->mapping[packet.mapping].mapping_steps; i++)
    {
        if(nzero[vorbis->mapping[packet.mapping].magnitudes[i]] || nzero[vorbis->mapping[packet.mapping].angles[i]]){
            nzero[vorbis->mapping[packet.mapping].magnitudes[i]] = 1;
            nzero[vorbis->mapping[packet.mapping].angles[i]] = 1;
        }
    }

    // do residues
    for (size_t submap = 0; submap < vorbis->mapping[packet.mapping].mapping_submaps; submap++)
    {
        struct bvri_vorbis_residue_s* residue = &vorbis->residues[vorbis->mapping[packet.mapping].residues[submap]];
        struct bvri_vorbis_codebook_s* class_book = &vorbis->codebooks[residue->class_book];

        float* vectors[BVRI_VORBIS_CHANNEL_MAX];
        uint8 decode[BVRI_VORBIS_CHANNEL_MAX];
        uint32 channels[BVRI_VORBIS_CHANNEL_MAX];
        uint32 channel_count = 0;
        uint8 any = 0;

        for (size_t channel = 0; channel < vorbis->channels; channel++)
        {
            if(vorbis->mapping[packet.mapping].muxs[channel] == submap){
                channels[channel_count] = channel;
                vectors[channel_count] = residues + channel * half;
                decode[channel_count] = nzero[channel];
                any |= nzero[channel];
                channel_count++;
            }
        }

        if(!any){
            continue;
        }

        // type 2 decodes all the channels as a single interleaved vector
        float* interleaved = NULL;
        uint32 vector_count = channel_count;
        uint32 vector_size = half;

        if(residue->residue_type == 2){
            vector_size = half * channel_count;
            interleaved = calloc(vector_size, sizeof(float));
            BVR_ASSERT(interleaved);

            vectors[0] = interleaved;
            decode[0] = 1;
            vector_count = 1;
        }

        uint32 begin = MIN(residue->begin, vector_size);
        uint32 end = MIN(residue->end, vector_size);
        uint32 partitions = end > begin ? (end - begin) / residue->partition_size : 0;
        uint32 classwords = class_book->dimension;

        uint8* classes = calloc((size_t)vector_count * (partitions + classwords), sizeof(uint8));
        BVR_ASSERT(classes);

        for (size_t pass = 0; pass < 8 && !stream.eop; pass++)
        {
            for (size_t p = 0; p < partitions && !stream.eop; )
            {
                if(pass == 0){
                    for (size_t j = 0; j < vector_count; j++)
                    {
                        if(!decode[j]){
                            continue;
                        }

                        int value = bvri_vorbis_codebook_decode(&stream, class_book);
                        if(stream.eop){
                            break;
                        }

                        for (int c = classwords - 1; c >= 0; c--)
                        {
                            classes[j * (partitions + classwords) + p + c] = value % residue->classification;
                            value /= residue->classification;
                        }
                    }
                }

                for (size_t c = 0; c < classwords && p < partitions && !stream.eop; c++, p++)
                {
                    for (size_t j = 0; j < vector_count && !stream.eop; j++)
                    {
                        if(!decode[j]){
                            continue;
                        }

                        uint8 book = residue->books[classes[j * (partitions + classwords) + p]][pass];
                        if(book == BVRI_VORBIS_UNUSED){
                            continue;
                        }

                        struct bvri_vorbis_codebook_s* cb = &vorbis->codebooks[book];
                        float* target = vectors[j] + begin + p * residue->partition_size;
                        uint32 step = residue->partition_size / cb->dimension;

                        // type 0 scatters each vector, types 1 and 2 are contiguous
                        for (size_t n = 0, k = 0; residue->residue_type == 0 ? n < step : k < residue->partition_size; n++)
                        {
                            int entry = bvri_vorbis_codebook_decode(&stream, cb);
                            if(stream.eop){
                                break;
                            }

                            for (size_t d = 0; d < cb->dimension; d++, k++)
                            {
                                size_t index = residue->residue_type == 0 ? n + d * step : k;
                                if(index < residue->partition_size){
                                    target[index] += cb->vqs[entry * cb->dimension + d];
                                }
                            }
                        }
                    }
                }
            }
        }

        if(interleaved){
            for (size_t i = 0; i < vector_size; i++)
            {
                residues[channels[i % channel_count] * half + i / channel_count] = interleaved[i];
            }
        }

        free(interleaved);
        free(classes);
    }

    // inverse channel coupling, in reverse order
    for (int i = vorbis->mapping[packet.mapping].mapping_steps - 1; i >= 0; i--)
    {
        float* magnitude = residues + vorbis->mapping[packet.mapping].magnitudes[i] * half;
        float* angle = residues + vorbis->mapping[packet.mapping].angles[i] * half;

        for (size_t j = 0; j < half; j++)
        {
            float m = magnitude[j], a = angle[j];

            if(a > 0){
                angle[j] = m > 0 ? m - a : m + a;
            }
            else {
                angle[j] = m;
                magnitude[j] = m > 0 ? m + a : m - a;
            }
        }
    }

    // apply floors, go back to time domain and apply the window
    for (size_t channel = 0; channel < vorbis->channels; channel++)
    {
        float* spectrum = floors + channel * half;
        float* samples = frame + channel * window.blocksize;

        for (size_t i = 0; i < half; i++)
        {
            spectrum[i] *= residues[channel * half + i];
        }

        bvri_vorbis_imdct(&vorbis->imdct[vorbis->modes[packet.mode].block_flag], spectrum, samples);

        for (size_t i = 0; i < window.blocksize; i++)
        {
            samples[i] *= window.window[i];
        }
    }

    // overlap-add with the previous block (the first block produces nothing)
    if(vorbis->previous_size){
        uint32 count = vorbis->previous_size / 4 + window.blocksize / 4;
        uint32 offset = audio->wave_length / sizeof(short);

        if(offset + count * vorbis->channels > vorbis->sample_capacity){
            vorbis->sample_capacity = (offset + count * vorbis->channels) * 2;
            audio->wave = realloc(audio->wave, vorbis->sample_capacity * sizeof(short));
            BVR_ASSERT(audio->wave);
        }

        for (size_t channel = 0; channel < vorbis->channels; channel++)
        {
            for (size_t i = 0; i < count; i++)
            {
                float value = 0.0f;
                size_t left = vorbis->previous_size / 2 + i;
                int right = (int)i - (int)vorbis->previous_size / 4 + (int)window.blocksize / 4;

                if(left < vorbis->previous_size){
                    value += vorbis->previous[channel * vorbis->blocksize_1 + left];
                }
                if(right >= 0){
                    value += frame[channel * window.blocksize + right];
                }

                audio->wave[offset + i * vorbis->channels + channel] = 
                    (short)clampi((int)lrintf(value * 32768.0f), BVR_INT16_MIN, BVR_INT16_MAX);
            }
        }

        audio->wave_length += count * vorbis->channels * sizeof(short);
    }

    for (size_t channel = 0; channel < vorbis->channels; channel++)
    {
        memcpy(
            vorbis->previous + channel * vorbis->blocksize_1, 
            frame + channel * window.blocksize, 
            window.blocksize * sizeof(float)
        );
    }
    vorbis->previous_size = window.blocksize;

    free(floors);
    free(residues);
    free(frame);
    free(window.window);
    window.window = NULL;

    return BVR_TRUE;
}

/**
 * https://xiph.org/vorbis/doc/Vorbis_I_spec.pdf
 */
static int bvri_load_vorbis(FILE* file, bvr_audio_t* audio){
    BVR_ASSERT(file);
    BVR_ASSERT(audio);

    fseek(file, 0, SEEK_SET);

    struct bvr_buffer_s packet;
    struct bvri_oggpage_s page = {0};
    struct bvri_vorbis_s vorbis = {0};

    packet.data = NULL;
    packet.size = 0;
    packet.elemsize = 0;

    // the PCM is allocated while decoding
    audio->wave = NULL;
    audio->wave_length = 0;

    int64 granule = -1; // last known position, in frames
    uint8 first_page = 1;

    while (bvri_oggnext(file, &page, &packet))
    {
        if(!packet.elemsize){
            continue;
        }

        if(packet.data[0] & 1){
            if(!bvri_vorbis_decodeheader(&vorbis, packet.data, packet.elemsize)){
                break;
            }
        }
        else if(vorbis.ready){
            bvri_vorbis_decodeaudio(&vorbis, audio, packet.data, packet.elemsize);

            // end of a page : its position tells how many frames should exist
            if(page.lacing_cursor >= page.lacing_count && page.absolute_position >= 0){
                granule = page.absolute_position;

                // a first position lower than the decoded length means the beginning must be cut
                if(first_page && !page.eof){
                    uint64 bytes = (uint64)granule * vorbis.channels * sizeof(short);
                    if(audio->wave && bytes < audio->wave_length){
                        memmove(audio->wave, (char*)audio->wave + (audio->wave_length - bytes), bytes);
                        audio->wave_length = bytes;
                    }
                }
                first_page = 0;
            }
        }
    }

    // cut the padding at the end of the stream
    if(granule >= 0 && (uint64)granule * vorbis.channels * sizeof(short) < audio->wave_length){
        audio->wave_length = (uint64)granule * vorbis.channels * sizeof(short);
    }

    // copy data
    audio->channels = vorbis.channels;
    audio->sample_rate = vorbis.sample_rate;
    audio->sample_depth = sizeof(short);
    audio->format = BVR_AUDIO_FORMAT_INT16;
    audio->duration = audio->wave_length / audio->sample_depth;

    // clear
    for (size_t i = 0; i < vorbis.codebook_count; i++)
    {
        free(vorbis.codebooks[i].lenghts);
        free(vorbis.codebooks[i].vqs);

        vorbis.codebooks[i].lenghts = NULL;
        vorbis.codebooks[i].vqs = NULL;

        bvri_vorbis_destroy_huff(&vorbis.codebooks[i]);
    }

    bvri_vorbis_imdct_free(&vorbis.imdct[0]);
    bvri_vorbis_imdct_free(&vorbis.imdct[1]);
    free(vorbis.previous);
    free(packet.data);
    
    return audio->wave && audio->wave_length;
}

#endif

static void bvri_quantize_audio(bvr_audio_t* audio, const bvr_audio_mixer_t* mixer){
    BVR_ASSERT(audio);

    if(!audio->wave){
        return;
    }

    if(audio->sample_depth != mixer->sample_depth){
        if(audio->format == BVR_AUDIO_FORMAT_INT24){
            BVR_PRINT("signed 24bit normalization should be done when loading the file, not through post-process normalization!");
        }

        uint32 src_length = audio->wave_length;
        uint32 new_length = (uint32)((float)audio->wave_length / ((float)audio->sample_depth / (float)mixer->sample_depth));

        char* src = (char*)audio->wave;
        short* dest = calloc(new_length, sizeof(char));
        
        BVR_ASSERT(src);
        BVR_ASSERT(dest);

        for (size_t i = 0; i < src_length / audio->sample_depth; i++)
        {
            // convert int8 to int6
            if(audio->format == BVR_AUDIO_FORMAT_INT8){
                dest[i] = *((int8*)src) << 2;
            }
            else if(audio->format == BVR_AUDIO_FORMAT_INT32){
                int32 r = *((int32*)src) + 0xff; // round the number
                
                if(r > BVR_INT32_MAX)  {
                    r = BVR_INT32_MAX; // avoid overflow
                }

                dest[i] = (short)(r >> 16);
            }
            else {
                // no op, just copy raw data
                dest[i] = (short)*src;
            }

            src += audio->sample_depth;
        }
        
        free(audio->wave);

        audio->wave = dest;
        audio->wave_length = new_length;
    }

    if(audio->sample_rate != mixer->sample_rate){
        BVR_PRINT("sample rates doesn't match");
        // try to match the sample rate to the mixer's sample rate

        uint32 src_length = audio->wave_length;
        uint32 new_length = (uint32)((float)audio->wave_length / ((float)mixer->sample_rate / (float)mixer->sample_depth)); 

        short* src = audio->wave;
        short* dest = calloc(new_length, sizeof(char));

        if(src_length > new_length){
            // desampling

        }
        else {
            // upsampling
        }

        free(dest);
    }
}

int bvr_create_audiof(bvr_audio_t* audio, FILE* file, const char* name){
    BVR_ASSERT(audio);
    BVR_ASSERT(file);

    // check for audio stream
    bvr_audio_mixer_t* mixer = &BVR_INSTANCE()->mixer;
    BVR_ASSERT(mixer->avail);
    
    int status = 0;

    bvr_create_string(&audio->name, name);

    audio->wave = NULL;
    audio->wave_length = 0;
    audio->channels = 0;
    audio->sample_rate = 0;
    audio->sample_depth = 0;

#ifndef BVR_NO_VORBIS
    if(bvri_is_ogg(file)){

        // check for vorbis format
        if(bvri_is_vorbis(file)){
            status |= bvri_load_vorbis(file, audio);
        }
    }
#endif

#ifndef BVR_NO_WAV
    if(bvri_is_wav(file)){
        status |= bvri_load_wav(file, audio);
    }
#endif

    // normalize audio for the targetted output
    bvri_quantize_audio(audio, mixer);

    // dump audio informations
    // BVR_PRINTF(
    //     "audio infos: \nduration: %fs\nsample rate: %i\nsample depth: %i\nchannels: %i\n", 
    //     audio->duration, audio->sample_rate, audio->sample_depth, audio->channels
    // );

    return status;
}

#pragma endregion

#pragma region AUDIO MIXER

#ifdef _WIN32
#warning plz do win32 audio pipeline

// a lot of implementations comes from:
// https://github.com/andrewrk/libsoundio/blob/master/src/wasapi.c

#define BVRI_AUDIO_CLIENT_BUFFER_DURATION 10000000

static CRITICAL_SECTION __wasapi_lock;

static const CLSID __CLSID_MMDeviceEnumerator = {
    0xbcde0395, 0xe52f, 0x467c, {0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e}
};

static const IID __IID_IMMDeviceEnumerator = {
    0xa95664d2, 0x9614, 0x4f35, {0xa7, 0x46, 0xde, 0x8d, 0xb6, 0x36, 0x17, 0xe6}
};

static const IID __IID_IAudioClient = {
    0x1cb9ad4c, 0xdbfa, 0x4c32, {0xb1, 0x78, 0xc2, 0xf5, 0x68, 0xa7, 0x03, 0xb2}
};

static const IID __IID_IAudioRenderClient = {
    0xf294acfc, 0x3146, 0x4483, {0xa7, 0xbf, 0xad, 0xdc, 0xa7, 0xc2, 0x60, 0xe2}
};


void bvri_create_mixer_impl(bvr_audio_mixer_t* mixer){
    HRESULT hr;

    // constant for the time unit per second
    // this is used as the buffer time
    // window sucks
    REFERENCE_TIME hnsRequestedDuration = 0;

    IMMDeviceEnumerator* pEnumerator = NULL;
    IMMDevice* pDevice = NULL;
    struct IAudioClient* pClient = NULL;
    struct IAudioRenderClient* pRenderClient = NULL;
    WAVEFORMATEX* pwfx = NULL;
    HANDLE hThread;
    HANDLE hEvent;

    CoInitializeEx(NULL, COINIT_MULTITHREADED);

    hr = CoCreateInstance(
        &__CLSID_MMDeviceEnumerator, NULL,
        CLSCTX_ALL, &__IID_IMMDeviceEnumerator,
        (void**)&pEnumerator
    );
    BVR_ASSERT(SUCCEEDED(hr));

    hr = pEnumerator->lpVtbl->GetDefaultAudioEndpoint(
        pEnumerator, eRender, eConsole, &pDevice
    );
    BVR_ASSERT(SUCCEEDED(hr));

    hr = pDevice->lpVtbl->Activate(
        pDevice, &__IID_IAudioClient, CLSCTX_ALL,
        NULL, (void**)&pClient
    );
    BVR_ASSERT(SUCCEEDED(hr));

    hr = pClient->lpVtbl->GetMixFormat(pClient, &pwfx);
    BVR_ASSERT(SUCCEEDED(hr));

    // overwrite the wave format
    pwfx->wFormatTag = WAVE_FORMAT_PCM;
    if(mixer->format == BVR_AUDIO_FORMAT_FLOAT){
        pwfx->wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    }

    pwfx->wBitsPerSample = mixer->sample_depth * 8;
    pwfx->nChannels = mixer->channels;
    pwfx->nSamplesPerSec = mixer->sample_rate;
    pwfx->nBlockAlign = mixer->channels * pwfx->wBitsPerSample / 8;
    pwfx->nAvgBytesPerSec = mixer->sample_rate * pwfx->nBlockAlign;
    pwfx->cbSize = 0;

    // initialize the client
    hr = pClient->lpVtbl->Initialize(
        pClient, AUDCLNT_SHAREMODE_SHARED, 
        AUDCLNT_STREAMFLAGS_EVENTCALLBACK |
        AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
        AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
        hnsRequestedDuration, 0,
        pwfx, NULL
    );

    BVR_ASSERT(SUCCEEDED(hr));

    hr = pClient->lpVtbl->GetService(
        pClient, &__IID_IAudioRenderClient,
        (void**)&pRenderClient
    );
    BVR_ASSERT(SUCCEEDED(hr));

    hEvent = CreateEvent(NULL, FALSE, FALSE, NULL);
    BVR_ASSERT(hEvent);

    hr = pClient->lpVtbl->SetEventHandle(pClient, hEvent);
    BVR_ASSERT(SUCCEEDED(hr));

    mixer->client.win.audio_client = pClient;
    mixer->client.win.device = pDevice;
    mixer->client.win.render_client = pRenderClient;
    mixer->client.win.is_active = 1;

    InitializeCriticalSection(&__wasapi_lock);

    // start thread after to avoid race conditions
    hThread = CreateThread(
        NULL, 0, (LPTHREAD_START_ROUTINE)bvri_write_audio_stream_impl, 
        mixer, 0, NULL
    );

    SetThreadPriority(hThread, THREAD_PRIORITY_TIME_CRITICAL);

    mixer->client.win.event = hEvent;
    mixer->client.win.thread = hThread;

    // start the client
    hr = pClient->lpVtbl->Start(pClient);
    BVR_ASSERT(SUCCEEDED(hr));
}

// ces fdp de microsoft la, c'est nul l'architecture de wasapi :(
// https://learn.microsoft.com/fr-fr/windows/win32/coreaudio/rendering-a-stream
void* bvri_write_audio_stream_impl(void* userdata){
    bvr_audio_mixer_t* mixer = (bvr_audio_mixer_t*)userdata;

    HRESULT hr;
    IMMDevice* pDevice = (IMMDevice*)mixer->client.win.device;
    struct IAudioClient* pClient = (struct IAudioClient*)mixer->client.win.audio_client;
    struct IAudioRenderClient* pRenderClient = (struct IAudioRenderClient*)mixer->client.win.render_client;
    HANDLE hEvent = (HANDLE)mixer->client.win.event;

    BVR_ASSERT(pDevice && pClient && pRenderClient);

    uint8* audio_buffer = NULL;

    uint32 avail_frame_count = 0;
    uint32 buffer_frame_count = 0;
    uint32 padding_frame_count = 0;
    uint32 done = 0;

    const uint32 buffer_capacity = BVR_AUDIO_FRAME_COUNT / mixer->channels;
    const uint32 block_sz = MAX(MIN( mixer->sample_rate / 100, buffer_capacity), 1);
    const uint32 rblock = block_sz * mixer->sample_depth * mixer->channels;

    pClient->lpVtbl->GetBufferSize(pClient, &buffer_frame_count);

    while (mixer->client.win.is_active)
    {
        // wait for the audio engine 
        DWORD wait = WaitForSingleObject(hEvent, 2000);

        if(wait != WAIT_OBJECT_0){
            // not sync yet, we need to wait
            continue;
        }

        hr = pClient->lpVtbl->GetCurrentPadding(pClient, &padding_frame_count);
        if(!SUCCEEDED(hr)){
            break;
        }
        
        avail_frame_count = buffer_frame_count - padding_frame_count;

        while(avail_frame_count >= block_sz){
            // here, we can write audio buffer
            // find the max available buffer length
            mixer->master.requested_length = block_sz;

            // get the available buffer
            hr = pRenderClient->lpVtbl->GetBuffer(pRenderClient, block_sz, &audio_buffer);
            BVR_ASSERT(SUCCEEDED(hr));
            
            memset(mixer->master.pcm, 0, rblock);
            done = 0;

            // write buffer
            {
                EnterCriticalSection(&__wasapi_lock);

                for (size_t i = 0; i < mixer->command_count; i++)
                {
                    bvr_audio_do_wave_command(&mixer->commands[i]);

                    if(mixer->commands[i].sample_count > 0){
                        mixer->commands[done++] = mixer->commands[i];
                    }
                }
            
                mixer->command_count = done;

                LeaveCriticalSection(&__wasapi_lock);
            }

            // copy the pcm to wasapi
            memcpy(audio_buffer, mixer->master.pcm, rblock);

            // release the buffer
            hr = pRenderClient->lpVtbl->ReleaseBuffer(pRenderClient, block_sz, 0);
            BVR_ASSERT(SUCCEEDED(hr));

            avail_frame_count -= block_sz;
        }
    }
    
}

void bvri_destroy_mixer_impl(bvr_audio_mixer_t* mixer){
    HRESULT hr;

    IMMDevice* pDevice = (IMMDevice*)mixer->client.win.device;
    struct IAudioClient* pClient = (struct IAudioClient*)mixer->client.win.audio_client;
    struct IAudioRenderClient* pRenderClient = (struct IAudioRenderClient*)mixer->client.win.render_client;
    HANDLE hThread = (HANDLE)mixer->client.win.thread;    
    HANDLE hEvent = (HANDLE)mixer->client.win.event;

    // disable the loop
    mixer->client.win.is_active = 0;

    SetEvent(hEvent);
    WaitForSingleObject(hThread, INFINITE);
    CloseHandle(hThread);
    CloseHandle(hEvent);
    DeleteCriticalSection(&__wasapi_lock);
    
    hr = pClient->lpVtbl->Stop(pClient);
    BVR_ASSERT(SUCCEEDED(hr));

    pDevice->lpVtbl->Release(pDevice);
    pClient->lpVtbl->Release(pClient);
    pRenderClient->lpVtbl->Release(pRenderClient);
}

#elif __unix__

static struct pw_stream_events __pipewire_global_events;
static struct spa_hook __pipewire_thread;

// i'm using this to encapsulate the callback
static void bvri_pw_callback_holder(void* p){
    bvri_write_audio_stream_impl(p);
}

void bvri_create_mixer_impl(bvr_audio_mixer_t* mixer){
    const struct spa_pod* params[1];
    uint8 buffer[BVR_BUFFER_SIZE];

    struct spa_audio_info_raw spa_info = {0};
    struct spa_pod_builder spa_builder = SPA_POD_BUILDER_INIT(buffer, sizeof(buffer));

    // register audio callback
    __pipewire_global_events = (struct pw_stream_events){0};
    __pipewire_global_events.version = PW_VERSION_STREAM_EVENTS;
    __pipewire_global_events.process = bvri_pw_callback_holder;    
    
    // find the correct format
    switch (mixer->format)
    {
    case BVR_AUDIO_FORMAT_FLOAT: spa_info.format = SPA_AUDIO_FORMAT_F32; break;
    case BVR_AUDIO_FORMAT_UINT8: spa_info.format = SPA_AUDIO_FORMAT_U8; break;
    case BVR_AUDIO_FORMAT_INT8: spa_info.format = SPA_AUDIO_FORMAT_S8; break;
    case BVR_AUDIO_FORMAT_INT16: spa_info.format = SPA_AUDIO_FORMAT_S16; break;
    case BVR_AUDIO_FORMAT_INT32: spa_info.format = SPA_AUDIO_FORMAT_S32; break;
    default: spa_info.format = SPA_AUDIO_FORMAT_S16; break;
    }

    spa_info.channels = mixer->channels;
    spa_info.rate = mixer->sample_rate;

    pw_init(NULL, NULL);

    // create the audio callback loop
    mixer->client.pipewire.loop = pw_thread_loop_new(BVR_CLASS_NAME "-ALOOP\0", NULL);
    BVR_ASSERT(mixer->client.pipewire.loop);

    mixer->client.pipewire.context = pw_context_new(
        pw_thread_loop_get_loop(mixer->client.pipewire.loop),
        NULL, 0
    );
    BVR_ASSERT(mixer->client.pipewire.context);

    mixer->client.pipewire.core = pw_context_connect(
        mixer->client.pipewire.context, NULL, 0
    );
    BVR_ASSERT(mixer->client.pipewire.core);

    mixer->client.pipewire.stream = pw_stream_new(
        mixer->client.pipewire.core,
        BVR_CLASS_NAME "-ASTREAM", 
        pw_properties_new(
            PW_KEY_MEDIA_TYPE, "Audio",
            PW_KEY_MEDIA_CATEGORY, "Playback",
            PW_KEY_MEDIA_ROLE, "Game",
            NULL
        )
    );
    BVR_ASSERT(mixer->client.pipewire.stream);

    pw_stream_add_listener(
        mixer->client.pipewire.stream,
        &__pipewire_thread, &__pipewire_global_events,
        mixer
    );

    params[0] = spa_format_audio_raw_build(
        &spa_builder, SPA_PARAM_EnumFormat, &spa_info
    );

    pw_stream_connect(
        mixer->client.pipewire.stream,
        PW_DIRECTION_OUTPUT,
        PW_ID_ANY,
        PW_STREAM_FLAG_AUTOCONNECT | 
        PW_STREAM_FLAG_MAP_BUFFERS |
        PW_STREAM_FLAG_RT_PROCESS,
        params, 1
    );

    pw_thread_loop_start(mixer->client.pipewire.loop);
}

void* bvri_write_audio_stream_impl(void* userdata){
    bvr_audio_mixer_t* mixer = (bvr_audio_mixer_t*)userdata;

    struct pw_buffer* pw_buffer;
    struct spa_buffer* spa_buffer;

    uint32 done = 0;
    short value;
    short* destination;
    const uint8 depth = mixer->sample_depth;

    pw_thread_loop_lock(mixer->client.pipewire.loop);

    if(((pw_buffer = pw_stream_dequeue_buffer(mixer->client.pipewire.stream)) == NULL)){
        BVR_PRINT("end of pipewire's buffer");
        pw_thread_loop_unlock(mixer->client.pipewire.loop);
        return NULL;
    }

    spa_buffer = pw_buffer->buffer;
    if((destination = spa_buffer->datas[0].data) == NULL){
        // invalid spa buffer
        pw_thread_loop_unlock(mixer->client.pipewire.loop);
        return NULL;
    }

    // find the maximum available buffer length
    mixer->master.requested_length = spa_buffer->datas[0].maxsize / (depth * mixer->channels);
    if(pw_buffer->requested){
        mixer->master.requested_length = MIN(pw_buffer->requested, mixer->master.requested_length);
    }
    
    // write buffer
    {
        memset(mixer->master.pcm, 0, mixer->master.requested_length * depth * mixer->channels);

        for (size_t i = 0; i < mixer->command_count; i++)
        {
            if(bvr_audio_do_wave_command(&mixer->commands[i]) > 1){
                mixer->commands[done++] = mixer->commands[i];
            }
        }

        mixer->command_count = done;
    }
    
    memcpy(destination, mixer->master.pcm, mixer->master.requested_length * depth * mixer->channels);

    spa_buffer->datas[0].chunk->offset = 0;
    spa_buffer->datas[0].chunk->stride = depth * mixer->channels;
    spa_buffer->datas[0].chunk->size = mixer->master.requested_length * depth * mixer->channels;

    pw_stream_queue_buffer(mixer->client.pipewire.stream, pw_buffer);
    pw_thread_loop_unlock(mixer->client.pipewire.loop);
    return NULL;
}

void bvri_destroy_mixer_impl(bvr_audio_mixer_t* mixer){
    pw_thread_loop_stop(mixer->client.pipewire.loop);
    pw_stream_destroy(mixer->client.pipewire.stream);
    pw_thread_loop_destroy(mixer->client.pipewire.loop);

    mixer->client.pipewire.stream = NULL;
    mixer->client.pipewire.loop = NULL;
}

#endif

void bvr_audio_play(bvr_audio_t* audio, uint8 track){
    BVR_ASSERT(audio);
    BVR_ASSERT(audio->wave);

    struct bvr_audio_command_s cmd;
    cmd.id = bvr_hash(audio->name.string);
    cmd.wave = audio->wave;
    cmd.sample_depth = audio->sample_depth;
    cmd.sample_count = audio->wave_length / cmd.sample_depth;
    cmd.channels = audio->channels;
    cmd.track_id = track;

    bvr_audio_add_wave_command(&cmd);
}

void bvr_audio_stop(bvr_audio_t* audio){
    BVR_ASSERT(audio);
    BVR_ASSERT(audio->name.string);

    const uint32 hash = bvr_hash(audio->name.string);

    struct bvr_audio_command_s* cmd = bvri_audio_find_audio_command(hash);
    if(!cmd){
        return;
    }

    cmd->sample_count = 0;
    cmd->wave = NULL;
}

void bvr_destroy_audio(bvr_audio_t* audio){
    BVR_ASSERT(audio);

    bvr_destroy_string(&audio->name);

    free(audio->wave);
    audio->wave = NULL;
}

// static void bvri_audio_callback(void* _stream, int additional_amount, int total_amount){
//     uint32 done = 0;
//     bvr_audio_mixer_t* mixer = (bvr_audio_mixer_t*)_stream;
// 
//     // update buffer length in bytes
//     mixer->master.requested_length = MIN(additional_amount, BVR_AUDIO_FRAME_COUNT * sizeof(short));
// 
//     // clear previous audio buffer
//     memset(mixer->master.pcm, 0, BVR_AUDIO_FRAME_COUNT * sizeof(short));
//     
//     for (size_t i = 0; i < mixer->command_count; i++)
//     {
//         bvr_audio_do_wave_command(&mixer->commands[i]);
// 
//         if (mixer->commands[i].sample_count > 0) {
//             // if we this sample is not finished
//             mixer->commands[done++] = mixer->commands[i];
//         }
//     }
// 
//     mixer->command_count = done;
// 
//     // SDL_PutAudioStreamData(mixer->context, mixer->master.pcm, mixer->master.avail_buffer_length);
// }

int bvr_create_audio_mixer(bvr_audio_mixer_t* mixer, const int sample_rate, const uint8 channels){
    BVR_ASSERT(mixer);
    BVR_ASSERT(sample_rate > 0);

    mixer->channels = channels;
    mixer->sample_rate = sample_rate;
    mixer->sample_depth = 2;
    mixer->format = BVR_AUDIO_FORMAT;
    mixer->device_id = BVR_AUDIO_DEFAULT_OUTPUT;
    mixer->gain = 1.0f;
    mixer->command_count = 0;

    for (size_t i = 0; i < BVR_MAX_AUDIO_TRACKS; i++)
    {
        bvr_create_audio_track(mixer, i, 100.0f, 0.0f);
    }

    bvri_create_mixer_impl(mixer);

    mixer->avail = true;

    return BVR_TRUE;
}

void bvr_create_audio_track(bvr_audio_mixer_t* mixer, uint8 track, float volume, float pan){
    BVR_ASSERT(mixer);
    BVR_ASSERT(track < BVR_MAX_AUDIO_TRACKS);

    mixer->master.tracks[track].gain = volume / 100.0f;
    mixer->master.tracks[track].pan = clamp(pan, -100.0f, 100.0f);
}

/**
 * Because of how audio works, we might need to follow the same way as real sound mixers
 * https://sound-au.com/articles/audio-mixing.html
 * 
 * https://lisyarus.github.io/blog/posts/audio-mixing.html
 */
uint32 bvr_audio_do_wave_command(struct bvr_audio_command_s* command){
    bvr_audio_mixer_t* mixer = &BVR_INSTANCE()->mixer;

    // maximum available frames
    uint32 mixer_wave_frames = mixer->master.requested_length;
    uint32 cmd_wave_frames = command->sample_count / command->channels;

    uint32 frame_count = MIN(cmd_wave_frames, mixer_wave_frames);
    
    // number of samples 
    uint32 wave_samples = frame_count * command->channels;

    for (uint32 s = 0; s < frame_count; s++)
    {
        // add audio's amplitude to previous master values
        int left = (mixer->master.pcm[mixer->channels * s] + command->wave[command->channels * s]);
        int right = (mixer->master.pcm[mixer->channels * s + 1] + command->wave[command->channels * s + 1]);

        float left_volume = (mixer->master.tracks[command->track_id].pan / 100.0f + 0.5f);
        float right_volume = 1.0 - (mixer->master.tracks[command->track_id].pan / 100.0f + 0.5f);
        
        left_volume *= mixer->gain * mixer->master.tracks[command->track_id].gain;
        right_volume *= mixer->gain * mixer->master.tracks[command->track_id].gain;

        left_volume = clamp(left_volume, 0.0f, 1.0f);
        right_volume = clamp(right_volume, 0.0f, 1.0f);

        // when master if mono
        mixer->master.pcm[mixer->channels * s + 0] = (short)(clampi(left, BVR_INT16_MIN, BVR_INT16_MAX) * left_volume);

        // when master is stereo
        if(mixer->channels > 1){
            mixer->master.pcm[mixer->channels * s + 1] = (short)(clampi(left, BVR_INT16_MIN, BVR_INT16_MAX) * left_volume);
    
            // when audio clip is stereo
            if(command->channels > 1){
                mixer->master.pcm[mixer->channels * s + 1] = (short)(clampi(right, BVR_INT16_MIN, BVR_INT16_MAX) * right_volume);
            }
        }
    }

    command->wave += wave_samples;
    command->sample_count -= wave_samples;

    return command->sample_count;
}

void bvr_audio_add_wave_command(const struct bvr_audio_command_s* command){
    BVR_ASSERT(command);

    // when there is no initialized instance
    if(!BVR_INSTANCE()->mixer.avail){
        return;
    }

    // when there is no space for a new command
    if(BVR_INSTANCE()->mixer.command_count + 1 >= BVR_MAX_AUDIO_COMMAND){
        return;
    }

    // try to find an available command storing space
    memcpy(
        &BVR_INSTANCE()->mixer.commands[BVR_INSTANCE()->mixer.command_count++], 
        command, sizeof(struct bvr_audio_command_s)
    );
}

static struct bvr_audio_command_s* bvri_audio_find_audio_command(uint32 id){
    bvr_audio_mixer_t* mixer = &BVR_INSTANCE()->mixer;
    if(!mixer){
        return NULL;
    }

    for (size_t i = 0; i < mixer->command_count; i++)
    {
        if(mixer->commands[i].id == id){
            return &mixer->commands[i];
        }
    }
    
    return NULL;
}

void bvr_destroy_audio_mixer(bvr_audio_mixer_t* mixer){
    BVR_ASSERT(mixer);

    bvri_destroy_mixer_impl(mixer);
    mixer->avail = false;
}

#pragma endregion