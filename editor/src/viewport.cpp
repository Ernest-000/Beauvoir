#include <bergson/viewport.hpp>
#include <bergson/hierarchy.hpp>
#include <bergson/window.hpp>
#include <bergson/inspector.hpp>

#include <bvr/actors.h>
#include <bvr/window.h>
#include <bvr/gl.h>

using namespace Bergson;

// define default stream size
#define BGS_DEFAULT_STREAM_SIZE (sizeof(struct bvr_actor_s) * 1024)

#define BGS_MAXPITCH_RAD 1.569051f

void static bgs_ViewportGLCallback(GLenum source, GLenum type, GLuint id,
   GLenum severity, GLsizei length, const GLchar* message, const void* userParam){
    
    if(severity == GL_DEBUG_SEVERITY_NOTIFICATION){
        return;
    }

    char src[25];
    char error[25];

    switch (source)
    {
        case GL_DEBUG_SOURCE_API:
            BVR_STRCPY(src, "API", 4);
            break;

        case GL_DEBUG_SOURCE_WINDOW_SYSTEM:
            BVR_STRCPY(src, "WINDOW SYSTEM", 14);
            break;

        case GL_DEBUG_SOURCE_SHADER_COMPILER:
            BVR_STRCPY(src, "SHADERS", 8);
            break;
        
        case GL_DEBUG_SOURCE_THIRD_PARTY:
            BVR_STRCPY(src, "THIRD PARTY", 12);
            break;
        
        case GL_DEBUG_SOURCE_APPLICATION:
            BVR_STRCPY(src, "APPLICATION", 12);
            break;
        
        case GL_DEBUG_SOURCE_OTHER:
            BVR_STRCPY(src, "OTHER", 6);
            break;
    };
    
    switch (severity)
    {
        case GL_DEBUG_SEVERITY_HIGH:
            BVR_STRCPY(error, "fatal error", 12);
            BVR_PRINTF("catch a new %s (%i) from OGL %s! '%s'", error, id, src, message);
            BVR_ASSERT(0);
            break;

        default:
            BVR_STRCPY(error, "unknown", 6);
            BVR_PRINTF("catch a new %s (%i) from OGL %s! '%s'", error, id, src, message);
            break;
        
    };

}

Viewport::Viewport(){
  mFocusedActor = nullptr;
  mPage = nullptr;

  BVR_IDENTITY_VEC3(mFreeCamera.euler);
  BVR_IDENTITY_VEC3(mFreeCamera.front);
  
  BVR_CREATE_VEC3(mFreeCamera.up, 0.0f, 1.0f, 0.0f);
  BVR_CREATE_VEC3(mFreeCamera.target, 1.0f, 0.0f, 0.0f);
  
  // gl version
  set_required_version(3, 2);
  set_has_depth_buffer(true);
  set_has_stencil_buffer(true);
  set_use_es(false);
  
  set_focusable(true);
  set_focus_on_click(true);

  // size
  set_hexpand(true);
  set_vexpand(true);

  set_halign(Gtk::Align::FILL);
  set_valign(Gtk::Align::FILL);
  
  // add the tick callback
  add_tick_callback(
    sigc::mem_fun(*this, &Viewport::OnTick)
  );

  signal_realize().connect(sigc::mem_fun(*this, &Viewport::OnCreateContext));
  signal_unrealize().connect(sigc::mem_fun(*this, &Viewport::OnDestroyContext));
  signal_render().connect(sigc::mem_fun(*this, &Viewport::OnDraw), false);
  signal_resize().connect(sigc::mem_fun(*this, &Viewport::OnResize));

  // register the key controller
  mKeyController = Gtk::EventControllerKey::create();
  mKeyController->signal_key_pressed().connect(
    sigc::mem_fun(*this, &Viewport::OnKey), false
  );

  mFocusController = Gtk::EventControllerFocus::create();
  mFocusController->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
  mFocusController->signal_enter().connect(
    sigc::mem_fun(*this, &Viewport::OnFocus), false
  );

  mClickController = Gtk::GestureClick::create();
  mClickController->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
  mClickController->signal_pressed().connect(
    sigc::mem_fun(*this, &Viewport::OnClick), false
  );
  
  add_controller(mKeyController);
  add_controller(mFocusController);
  add_controller(mClickController);

  // create a default book
  std::string name = std::string("default-editor");

  mBook = bvr_book_t();
  
  struct bvr_book_attributes_s config = {0};
  config.name = (char*)name.c_str();
  config.window_width = 500;
  config.window_height = 500;
  config.window_flags = BVR_WINDOW_NONE;

  bvr_create_book_attributes(&mBook, &config);

  mPage = bvr_enable_page(0);
  BVR_ASSERT(mPage);
}

Viewport::~Viewport(){
  
}
  
void Viewport::OnCreateContext(){
  make_current();

  if(has_error()){
    BVR_PRINT("failed to create a new gl context!");
    return;
  }

  if(!bvr_load_gl(bvr_load_proc)){
    BVR_PRINT("failed to load open gl functions!");
    return;
  }

  glEnable(GL_DEBUG_OUTPUT);
  glDebugMessageCallback(bgs_ViewportGLCallback, NULL);

  LoadScene("scene.json");
}

void Viewport::OnDestroyContext(){
  make_current();
}

bool Viewport::OnDraw(const Glib::RefPtr<Gdk::GLContext> &context){
  glViewport(0, 0, GetWidth(), GetHeight());

  glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

  // flush and enable the render pipeline state
  // the render pipeline state is set to overwrite
  // possibles issues missing here (without gtk, swaping is done is the window/framebuffer process)
  bvr_pipeline_state_enable(&mBook.graphics.rendering_pass);
  bvr_flush();

  // idk why but without reset cmd count, this is not reset :/
  mBook.graphics.command_count = 0;
  
  return true;
}

void Viewport::OnResize(int width, int height){
  glViewport(0, 0, width, height);
  bvr_camera_resize(BVR_CAMERA(), width, height);
}

bool Viewport::OnTick(const Glib::RefPtr<Gdk::FrameClock> &clock){
  queue_render();

  // bvr_update_camera(BVR_CAMERA());
  bvr_camera_lookat(BVR_CAMERA(), this->mFreeCamera.target, this->mFreeCamera.up);

  // raw pointer reference
  void* _actor;
  BVR_TABLE_FOR_EACH(&mPage->actors, _actor){
    struct bvr_actor_s* actor = *(struct bvr_actor_s**)_actor;
    if(actor->active){
      BVR_ACTOR_DRAW((bvr_static_mesh_t*)actor, BVR_DRAWMODE_TRIANGLES);
    }
  }

  // G_SOURCE_CONTINUE
  return true;
}

bool Viewport::OnKey(uint32 keyval, uint32 keycode, Gdk::ModifierType modifier){
  if(!has_focus()){
    // no op when user does not focus the window
    return false;
  }
  
  vec2 axis;
  vec2 look;
  vec3 movement;

  const vec3 up = {0.0f, 1.0f, 0.0};

  BVR_IDENTITY_VEC2(axis);
  BVR_IDENTITY_VEC2(look);

  switch (keyval) {
    // movements
    case GDK_KEY_Up: axis[1] = -1.0f; break;
    case GDK_KEY_Down: axis[1] = 1.0f; break;
    case GDK_KEY_Right: axis[0] = 1.0f; break;
    case GDK_KEY_Left: axis[0] = -1.0f; break;

    // diretion
    case GDK_KEY_z:
    case GDK_KEY_Z: look[1] = 1.0f; break; 
    case GDK_KEY_s:
    case GDK_KEY_S: look[1] = -1.0f; break; 
    case GDK_KEY_q:
    case GDK_KEY_Q: look[0] = -1.0f; break; 
    case GDK_KEY_d:
    case GDK_KEY_D: look[0] = 1.0f; break;
      
    default: return false; // no-op when invalid key
  }

  float speed = GetCameraSpeed();
  
  if(look[0] != 0.0f || look[1] != 0.0f){
    this->mFreeCamera.euler[1] += deg_to_rad(look[0] * speed); // yaw
    this->mFreeCamera.euler[2] += deg_to_rad(look[1] * speed); // pitch

    // normalize this maxmimum pitch
    this->mFreeCamera.euler[2] = clamp(this->mFreeCamera.euler[2], -BGS_MAXPITCH_RAD, BGS_MAXPITCH_RAD);

    // calculate the front direction
    // CF: learnopengl :3
    this->mFreeCamera.front[0] = cosf(this->mFreeCamera.euler[1]) * cosf(this->mFreeCamera.euler[2]);
    this->mFreeCamera.front[1] = sinf(this->mFreeCamera.euler[2]);
    this->mFreeCamera.front[2] = sinf(this->mFreeCamera.euler[1]) * cosf(this->mFreeCamera.euler[2]);
    vec3_norm(this->mFreeCamera.front, this->mFreeCamera.front);
  }

  if(axis[0] != 0.0f || axis[1] != 0.0f){
    if(axis[1] != 0.0f){
      // front & back
      vec3_scale(movement, this->mFreeCamera.front, axis[1]);
    }
    else {
      // strife left & right
      vec3_mul_cross(movement, this->mFreeCamera.front, up);
      vec3_norm(movement, movement);
      vec3_scale(movement, movement, axis[0]);
    }
    
    vec3_scale(movement, movement, speed);

    vec3_add(
      BVR_CAMERA()->perspective.transform.position,
      BVR_CAMERA()->perspective.transform.position,
      movement
    );
    
  }

  // create the target vector
  vec3_add(this->mFreeCamera.target,
    BVR_CAMERA()->perspective.transform.position,
    this->mFreeCamera.front
  );
  
  // copy over the up vector (might change later)
  vec3_copy(this->mFreeCamera.up, up);

  BVR_PRINTF("movement(%f %f %f), front(%f %f %f)", movement[0], movement[1], movement[2],
             this->mFreeCamera.front[0], this->mFreeCamera.front[1], this->mFreeCamera.front[2]);
  
  return true;
}

void Viewport::OnFocus(){
  
}

void Viewport::OnClick(int npress, double x, double y){
  grab_focus();
}

void Viewport::SetFocusedActor(struct bvr_actor_s *actor){
  Inspector* inspector = (Inspector*)Window::GetInstance()->GetInspector(); 
  inspector->SetSelectedActor(actor);

  mFocusedActor = actor;
}

float Viewport::GetCameraSpeed() const noexcept {
  const Gtk::Box* viewportMenu = Window::GetInstance()->GetViewportMenu();

  // when the value is asked before the end
  // of the window initialization
  if(viewportMenu == NULL){
    // return a default value
    return 0.0f;
  }

  const Gtk::SpinButton* spin = (Gtk::SpinButton*)(viewportMenu->get_children().at(0));
  if(spin == NULL){
    return 0.0f;
  }

  return spin->get_value();
}

void Viewport::LoadScene(const char *path){
  BVR_FILE_EXISTS(path);

  if(mPage->actors.count){
    // destroy previous page
    bvr_destroy_page(mPage);
  }

  bvr_create_page(mPage, path);

  // camera must be overwritten for controls
  bvr_create_persp_camera(
    &mPage->camera,
    GetWidth(),
    GetHeight(),
    0.001f,
    1000.0f,
    90.0f
  );

  Hierarchy* hierarchy = (Hierarchy*)Window::GetInstance()->GetHierarchy();
  if(hierarchy){
    hierarchy->SyncWithScene(mPage);
  }
}

void Viewport::SaveScene(const char *path){
  BVR_ASSERT(0 || "Not implemented");
}

