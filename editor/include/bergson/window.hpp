#pragma once

#include <bvr/common.h>
#include <bvr/config.h>
#include <bvr/collections/string.h>

#include <gtkmm.h>

namespace Bergson
{
    typedef enum eWindowFlags {
        BGS_WINDOW_FLAG_NONE = 0x0,
        BGS_WINDOW_FLAG_FULLSCREEN = 0x1
    } WindowFlags;
    
    class Window : public Gtk::Window
    {
    private:
        static inline Window* sInstance;
        
        uint16 mWidth;
        uint16 mHeight;
        bvr_string_t mTitle;

        Glib::RefPtr<Gtk::Builder> mBuilder;
        Glib::RefPtr<Gtk::CssProvider> mCss;
        Glib::RefPtr<Gtk::Widget> mLayout;
        
        Gtk::FlowBox* mMenuList;
        Gtk::GLArea* mViewport;
        Gtk::Box* mViewportMenu;
        Gtk::ScrolledWindow* mHierarchy;
        Gtk::ScrolledWindow* mInspector;
        
        bool BuilderAddNewFile(const char* file);
    public:
        static inline Window* GetInstance() noexcept {
            return sInstance;
        }

        // default constructor (so that the factory could create it)
        Window() : Window("Bergson", 1000, 800, BGS_WINDOW_FLAG_NONE) {}
        Window(const char* title, const uint16 width, const uint16 height, WindowFlags flags);
        ~Window();

        inline Gtk::FlowBox* GetMenuList() const { return mMenuList; }
        inline Gtk::GLArea* GetViewport() const { return mViewport; }
        inline Gtk::Box* GetViewportMenu() const { return mViewportMenu; }
        inline Gtk::ScrolledWindow* GetHierarchy() const { return mHierarchy; }
        inline Gtk::ScrolledWindow* GetInspector() const { return mInspector; }
    };
} 
