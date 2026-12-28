#pragma once

#include <bvr/config.h>
#include <bvr/common.h>

#include <bvr/window.h>
#include <bvr/book.h>
#include <bvr/graphics.h>

#include <gtkmm.h>

namespace Bergson {
    struct sFreeCamera {
        vec3 euler;  
        vec3 front;
        
        vec3 up;
        vec3 target;
    };
    
    class Viewport : public Gtk::GLArea {
    private:
        // book holder
        bvr_book_t mBook;
        
        struct bvr_actor_s* mFocusedActor;
        struct bvr_page_s* mPage;

        struct sFreeCamera mFreeCamera;

        Glib::RefPtr<Gtk::EventControllerFocus> mFocusController;
        Glib::RefPtr<Gtk::GestureClick> mClickController;
        Glib::RefPtr<Gtk::EventControllerKey> mKeyController;

        bool OnTick(const Glib::RefPtr<Gdk::FrameClock>& clock);
        void OnCreateContext();
        void OnDestroyContext();
        bool OnDraw(const Glib::RefPtr<Gdk::GLContext>& context);
        void OnResize(int width, int height);

        void OnClick(int npress, double x, double y);
        void OnFocus();
        bool OnKey(uint32 keyval, uint32 keycode, Gdk::ModifierType modifier);

    public:
        Viewport();
        ~Viewport();  

        void LoadScene(const char* path);
        void SaveScene(const char* path);

        void SetFocusedActor(struct bvr_actor_s* actor);

        float GetCameraSpeed() const noexcept;

        inline float GetWidth() const { return get_width() * get_scale_factor(); }
        inline float GetHeight() const { return get_height() * get_scale_factor(); }
        
        inline bvr_page_t* GetCurrentPage() const { return mPage; }
    };
}
