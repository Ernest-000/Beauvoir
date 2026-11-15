#include <bvr/graphics.h>

#include <bvr/gl.h>

#include <bvr/math.h>
#include <bvr/common.h>
#include <bvr/book.h>

#include <memory.h>
#include <malloc.h>

static void bvri_pipeline_restore_blending(struct bvr_pipeline_state_s* const state);
static void bvri_pipeline_restore_depth(struct bvr_pipeline_state_s* const state);

void bvr_pipeline_state_enable(struct bvr_pipeline_state_s* const state){
    bvri_pipeline_restore_blending(state);
    bvri_pipeline_restore_depth(state);

    // flags
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);

    if(BVR_HAS_FLAG(state->flags, BVR_SCISSORS_ENABLE)){
        glEnable(GL_SCISSOR_TEST);
    }

    if(BVR_HAS_FLAG(state->flags, BVR_FACE_CULLING_ENABLE)){
        glEnable(GL_CULL_FACE);
    }

    // force ogl to use the first vertex for
    // geometry shaders (only for ogl desktop i guess)
#ifdef BVR_USE_GLDESK
    // glProvokingVertex(GL_FIRST_VERTEX_CONVENTION);
#endif
}

void bvr_pipeline_do_draw_cmd(struct bvr_pipeline_state_s* state, struct bvr_draw_command_s* cmd){
    // check for invalid buffer
    BVR_ASSERT(cmd->array_buffer >= 1 && cmd->vertex_buffer >= 1);

    // try to apply local uniform
    bvr_shader_set_uniform_raw(
        bvr_find_uniform_tag(cmd->shader, BVR_UNIFORM_LOCAL_TRANSFORM), 
        BVR_CREATE_RAW_PHANDLE(cmd->vertex_group.matrix)
    );

    bvr_shader_enable(cmd->shader);

    glBindVertexArray(cmd->array_buffer);
    glBindBuffer(GL_ARRAY_BUFFER, cmd->vertex_buffer);

    // for (uint64 i = 0; i < cmd->attrib_count; i++)
    // {
    //     glEnableVertexAttribArray(i);
    // }
    
    // overwrite drawmonde if wireframe is enabled
    if(BVR_HAS_FLAG(state->flags, BVR_WIREFRAME_ENABLE)){
        cmd->draw_mode = GL_LINE_STRIP_ADJACENCY;      
    }

    // uint32 arr, buff, elem, tex;
    // glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &arr);
    // glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &buff);
    // glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING, &elem);
    // glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex);
    // 
    // BVR_PRINTF("buffer state: %i %i %i %i", arr, buff, elem, tex);
    // BVR_PRINTF("vertex group: start %i count %i end %i", 
    //     cmd->vertex_group.element_offset, 
    //     cmd->vertex_group.element_count, 
    //     cmd->vertex_group.element_offset + cmd->vertex_group.element_count
    // );

    // if use element 
    if(cmd->element_buffer){ 
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, cmd->element_buffer);

        glDrawRangeElements(
            cmd->draw_mode, 
            cmd->vertex_group.element_offset,
            cmd->vertex_group.element_offset + cmd->vertex_group.element_count,
            cmd->vertex_group.element_count,
            cmd->element_type, 
            NULL
        );
    }
    else {
        glDrawArrays(
            cmd->draw_mode, 
            cmd->vertex_group.element_offset, 
            cmd->vertex_group.element_count
        );
    }

    // for (uint64 i = 0; i < cmd->attrib_count; i++)
    // {
    //     glDisableVertexAttribArray(i);
    // }

    glBindVertexArray(0);
    // glBindBuffer(GL_ARRAY_BUFFER, 0);
    // glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

    bvr_shader_disable();
}

void bvr_pipeline_add_draw_cmd(struct bvr_draw_command_s* cmd){
    BVR_ASSERT(cmd);

    // old invalid shader implementation
    // if(!cmd->shader->program && BVR_INSTANCE()->predefs.is_available){
    //     cmd->shader = &BVR_INSTANCE()->predefs.c_shaders.c_invalid_shader;
    //     BVR_PRINT("invalid shader!");
    // }

    if(BVR_INSTANCE()->graphics.command_count + 1 < BVR_MAX_DRAW_COMMAND){
        memcpy(
            &BVR_INSTANCE()->graphics.commands[BVR_INSTANCE()->graphics.command_count++], 
            cmd, sizeof(struct bvr_draw_command_s)
        );
    }
}

void bvr_poll_errors(void){
#if !defined(GLAD_GL_KHR_debug)
    char found_error = 0;
    uint32 err;

    while ((err = glGetError()) != GL_NO_ERROR)
    {
        switch (err)
        {
        case GL_INVALID_ENUM:
            BVR_PRINT("GL_INVALID_ENUM");
            break;
    
        case GL_INVALID_VALUE:
            BVR_PRINT("GL_INVALID_VALUE");
            break;
    
        case GL_INVALID_OPERATION:
            BVR_PRINT("GL_INVALID_OPERATION");
            break;
    
        case GL_STACK_OVERFLOW:
            found_error = 1;
            
            BVR_PRINT("GL_STACK_OVERFLOW");
            break;
    
        case GL_STACK_UNDERFLOW:
            found_error = 1;
            
            BVR_PRINT("GL_STACK_UNDERFLOW");
            break;
    
        case GL_OUT_OF_MEMORY:
            found_error = 1;
            
            BVR_PRINT("GL_OUT_OF_MEMORY");
            break;

        case GL_INVALID_FRAMEBUFFER_OPERATION:
            BVR_PRINT("GL_INVALID_FRAMEBUFFER_OPERATION");
            break;

        default:
            BVR_ASSERT(0);
        }
    }

    // break if a fatal error is catch
    if(found_error){
        BVR_BREAK();
    }
#endif
}

int bvr_create_framebuffer(bvr_framebuffer_t* framebuffer, const uint16 width, const uint16 height, const char* shader){
    BVR_ASSERT(framebuffer);
    BVR_ASSERT(width > 0 && height > 0);

    framebuffer->width = width;
    framebuffer->height = height;
    framebuffer->target_width = width;
    framebuffer->target_height = height;

    {
        int half_width = width * 0.5f;
        int half_height = height * 0.5f;

        const float quad[24] = {
            -half_width,   half_height, 0.0f, 1.0f,
            -half_width,  -half_height, 0.0f, 0.0f,
             half_width,  -half_height, 1.0f, 0.0f,
            -half_width,   half_height, 0.0f, 1.0f,
             half_width,  -half_height, 1.0f, 0.0f,
             half_width,   half_height, 1.0f, 1.0f,
        };

        glGenVertexArrays(1, &framebuffer->array_buffer);
        glBindVertexArray(framebuffer->array_buffer);

        glGenBuffers(1, &framebuffer->vertex_buffer);
        glBindBuffer(GL_ARRAY_BUFFER, framebuffer->vertex_buffer);

        glBufferData(GL_ARRAY_BUFFER, 24 * sizeof(float), &quad, GL_STATIC_DRAW);

        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)8);
    }

    if(shader){
        bvr_create_shader(&framebuffer->shader, shader, BVR_FRAMEBUFFER_SHADER);
    }

    glGenFramebuffers(1, &framebuffer->buffer);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer->buffer);

    glGenTextures(1, &framebuffer->color_buffer);
    glBindTexture(GL_TEXTURE_2D, framebuffer->color_buffer);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, width, height, 0, GL_RGB, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, framebuffer->color_buffer, 0);

    glGenRenderbuffers(1, &framebuffer->depth_buffer);
    glBindRenderbuffer(GL_RENDERBUFFER, framebuffer->depth_buffer);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, width, height);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, framebuffer->depth_buffer);

    if(glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE){
        BVR_PRINT("failed to create a new framebuffer!");
        return BVR_FALSE;
    }

    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    return BVR_TRUE;
}

void bvr_framebuffer_enable(bvr_framebuffer_t* framebuffer){
    int viewport[4];

    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer->buffer);
    glGetIntegerv(GL_VIEWPORT, viewport);
    framebuffer->target_width = viewport[2];
    framebuffer->target_height = viewport[3];

    glViewport(0, 0, framebuffer->width, framebuffer->height);

    // update pipeline state
    BVR_INSTANCE()->graphics.state.framebuffer = framebuffer;
}

void bvr_framebuffer_disable(bvr_framebuffer_t* framebuffer){
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, framebuffer->target_width, framebuffer->target_height);

    // update pipeline state
    BVR_INSTANCE()->graphics.state.framebuffer = NULL;
}

void bvr_framebuffer_clear(bvr_framebuffer_t* framebuffer, vec3 const color){
    glClearColor(color[0], color[1], color[2], 0.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void bvr_framebuffer_blit(bvr_framebuffer_t* framebuffer){
    bvr_shader_t* shader = &BVR_INSTANCE()->predefs.c_shaders.c_framebuffer_shader;

    mat4x4 ortho;
    float half_width = framebuffer->width * 0.5f;
    float half_height = framebuffer->height * 0.5f;

    mat4_ortho(ortho,  
        -half_width, half_width,
        -half_height, half_height,
        0.0f, 0.1f
    );

    BVR_ASSERT(bvr_shader_set_uniform_raw(
        bvr_find_uniform_tag(shader, BVR_UNIFORM_PROJECTION), 
        BVR_CREATE_RAW_PHANDLE(&ortho[0][0])
    ));

    bvr_shader_enable(shader);

    glBindVertexArray(framebuffer->array_buffer);
    glBindBuffer(GL_ARRAY_BUFFER, framebuffer->vertex_buffer);

    glBindTexture(GL_TEXTURE_2D, framebuffer->color_buffer);

    // glEnableVertexAttribArray(0);
    // glEnableVertexAttribArray(1);

    glDrawArrays(GL_TRIANGLES, 0, 6);

    // glDisableVertexAttribArray(1);
    // glDisableVertexAttribArray(0);

    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);

    bvr_shader_disable();
}

void bvr_destroy_framebuffer(bvr_framebuffer_t* framebuffer){
    bvr_destroy_shader(&framebuffer->shader);

    glDeleteVertexArrays(1, &framebuffer->array_buffer);
    glDeleteBuffers(1, &framebuffer->vertex_buffer);
    glDeleteTextures(1, &framebuffer->color_buffer);
    glDeleteRenderbuffers(1, &framebuffer->depth_buffer);
    glDeleteFramebuffers(1, &framebuffer->buffer);
}


void bvr_create_predefs(struct bvr_predefs* predefs){
    BVR_ASSERT(predefs);

    predefs->is_available = true;

    char* vertex_shader;
    char* fragment_shader;
    char* shader_array[2];

    /* invalid shader */
    {
        vertex_shader = BVR_SHADER_VERSION
            "layout(location=0) in vec3 in_position;\n"
            "layout(location=1) in vec2 in_uvs;\n"
            "uniform mat4 bvr_transform;\n"
            "layout(std140) uniform bvr_camera {"
            "	mat4 bvr_projection;"
            "	mat4 bvr_view;"
            "};"
            "out V_DATA {\n"
            "	vec2 uvs;\n"
            "} vertex;\n"
            "void main() {\n"
            "	gl_Position = bvr_transform * vec4(in_position, 1.0);\n"
            "	vertex.uvs = in_uvs;\n"
            "}";
        
        fragment_shader = BVR_SHADER_VERSION
            "in V_DATA {\n"
            "vec2 uvs;\n"
            "} vertex;\n"
            "void main() {\n"
            	"gl_FragColor = vec4(0.0, 1.0, 1.0, 1.0);\n"
            "}";

        shader_array[0] = vertex_shader;
        shader_array[1] = fragment_shader;

        predefs->is_available &= bvr_create_shader_raw(&predefs->c_shaders.c_invalid_shader, 
            (const char**)shader_array, 
            BVR_VERTEX_SHADER | BVR_FRAGMENT_SHADER
        );
    }

    /* framebuffer shader */
    {
        vertex_shader = BVR_SHADER_VERSION
            "layout(location=0) in vec2 in_position;\n"
            "layout(location=1) in vec2 in_uvs;\n"
            "uniform mat4 bvr_projection;\n"
            "out V_DATA {\n"
            "	vec2 uvs;\n"
            "} vertex;\n"
            "void main() {\n"
            "	gl_Position = bvr_projection * vec4(in_position, 0.0, 1.0);\n"
            "	vertex.uvs = in_uvs;\n"
            "}";
        
        fragment_shader = BVR_SHADER_VERSION
            "in V_DATA {\n"
            "vec2 uvs;\n"
            "} vertex;\n"
            "uniform sampler2D bvr_texture;\n"
            "void main() {\n"
            	"gl_FragColor = vec4(texture(bvr_texture, vertex.uvs).rgb, 1.0);\n"
            "}";

        shader_array[0] = vertex_shader;
        shader_array[1] = fragment_shader;

        predefs->is_available &= bvr_create_shader_raw(&predefs->c_shaders.c_framebuffer_shader, 
            (const char**)shader_array, 
            BVR_VERTEX_SHADER | BVR_FRAGMENT_SHADER
        );

        predefs->is_available &= bvr_shader_register_uniform(
            &predefs->c_shaders.c_framebuffer_shader, 
            BVR_MAT4, 1, BVR_UNIFORM_PROJECTION, "bvr_projection"
        ) == NULL;
    }

    /* composite shader */
    {
        vertex_shader = BVR_SHADER_VERSION
            "layout(location=0) in vec2 in_position;\n"
            "layout(location=1) in vec2 in_uvs;\n"
            "uniform mat4 bvr_transform;\n"
            "layout(std140) uniform bvr_camera {"
            "	mat4 bvr_projection;"
            "	mat4 bvr_view;"
            "};"
            "out V_DATA {\n"
            "	vec2 uvs;\n"
            "} vertex;\n"
            "void main() {\n"
            "	gl_Position = bvr_projection * bvr_view * bvr_transform * vec4(in_position, 0.0, 1.0);\n"
            "	vertex.uvs = in_uvs;\n"
            "}";
        
        fragment_shader = BVR_SHADER_VERSION
            "in V_DATA {\n"
            "vec2 uvs;\n"
            "} vertex;\n"
            "uniform sampler2D bvr_texture;\n"
            "void main() {\n"
            	"gl_FragColor = vec4(texture(bvr_texture, vertex.uvs).rgb, 1.0);\n"
            "}";

        shader_array[0] = vertex_shader;
        shader_array[1] = fragment_shader;

        predefs->is_available &= bvr_create_shader_raw(&predefs->c_shaders.c_composite_shader, 
            (const char**)shader_array, 
            BVR_VERTEX_SHADER | BVR_FRAGMENT_SHADER
        );
    }
}

void bvr_destroy_predefs(struct bvr_predefs* predefs){
    BVR_ASSERT(predefs);

    bvr_destroy_shader(&predefs->c_shaders.c_invalid_shader);
    bvr_destroy_shader(&predefs->c_shaders.c_framebuffer_shader);
    bvr_destroy_shader(&predefs->c_shaders.c_composite_shader);

    predefs->is_available = false;
}

static void bvri_pipeline_restore_blending(struct bvr_pipeline_state_s* const state){
    BVR_ASSERT(state);

    if(state->blending){
        glEnable(GL_BLEND);
        
        switch(state->blending)
        {
        case BVR_BLEND_FUNC_ALPHA_ONE_MINUS:
            glBlendEquation(GL_FUNC_ADD);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            break;
        case BVR_BLEND_FUNC_ALPHA_ADD:
            glBlendEquation(GL_FUNC_ADD);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            break;
        case BVR_BLEND_FUNC_ALPHA_MULT:
            glBlendEquation(GL_FUNC_ADD);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            break;
            
        default:
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            break;
        }
    }
    else {
        glDisable(GL_BLEND);
    }
}

static void bvri_pipeline_restore_depth(struct bvr_pipeline_state_s* const state){
    if(state->depth){
        glEnable(GL_DEPTH_TEST);

        switch (state->depth)
        {
        case BVR_DEPTH_FUNC_NEVER:
            glDepthFunc(GL_NEVER);
            break;
        
        case BVR_DEPTH_FUNC_ALWAYS:
            glDepthFunc(GL_ALWAYS);
            break;
        
        case BVR_DEPTH_FUNC_LESS:
            glDepthFunc(GL_LESS);
            break;
    
        case BVR_DEPTH_FUNC_GREATER:
            glDepthFunc(GL_GREATER);
            break;

        case BVR_DEPTH_FUNC_LEQUAL:
            glDepthFunc(GL_LEQUAL);
            break;
        
        case BVR_DEPTH_FUNC_GEQUAL:
            glDepthFunc(GL_GEQUAL);
            break;

        case BVR_DEPTH_FUNC_NOTEQUAL:
            glDepthFunc(GL_NOTEQUAL);
            break;
        
        case BVR_DEPTH_FUNC_EQUAL:
            glDepthFunc(GL_EQUAL);
            break;

        default:
            glDepthFunc(GL_ALWAYS);
            break;
        }
    }
    else {
        glDisable(GL_DEPTH_TEST);
    }
}
