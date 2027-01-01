#pragma once

#include "WallpaperEngine/Input/InputContext.h"
#include "WallpaperEngine/Input/MouseInput.h"
#include "WallpaperEngine/Render/Drivers/Output/Output.h"
#include <glm/vec2.hpp>
#include <glm/vec4.hpp>
#include <map>
#include <string>
#include <vector>

namespace WallpaperEngine::Application {
class WallpaperApplication;
}

namespace WallpaperEngine::Input {
class InputContext;
class CWaylandMouseInput;
}

namespace WallpaperEngine::Render::Drivers {
namespace Detectors {
    class FullScreenDetector;
}

class VideoDriver {
public:
    explicit VideoDriver (WallpaperApplication& app, Input::MouseInput& mouseInput);
    virtual ~VideoDriver () = default;

    /**
     * @return The current output in use
     */
    [[nodiscard]] virtual Output::Output& getOutput () = 0;
    /**
     * @return The time that has passed since the driver started
     */
    [[nodiscard]] virtual float getRenderTime () const = 0;
    /**
     * @return If a close was requested by the OS
     */
    virtual bool closeRequested () = 0;
    /**
     * @param size The new size for the window
     */
    virtual void resizeWindow (glm::ivec2 size) = 0;
    /**
     * @param positionAndSize The new size and position of the window
     */
    virtual void resizeWindow (glm::ivec4 positionAndSize) = 0;
    /**
     * Shows the window created by the driver
     */
    virtual void showWindow () = 0;
    /**
     * Hides the window created by the driver
     */
    virtual void hideWindow () = 0;
    /**
     * @return The size of the framebuffer available for the driver
     */
    [[nodiscard]] virtual glm::ivec2 getFramebufferSize () const = 0;
    /**
     * @return The number of rendered frames since the start of the driver
     */
    [[nodiscard]] virtual uint32_t getFrameCounter () const = 0;
    /**
     * @param name
     * @return GetProcAddress for this video driver
     */
    [[nodiscard]] virtual void* getProcAddress (const char* name) const = 0;
    /**
     * Process events on the driver and renders a frame
     */
    virtual void dispatchEventQueue () = 0;
    /**
     * @return The app that owns this driver
     */
    [[nodiscard]] WallpaperApplication& getApp () const;

    /**
     * @return The input context in use by this driver
     */
    [[nodiscard]] Input::InputContext& getInputContext ();

    /**
     * Moves the pointer of a screen, for desktops that don't send the pointer to the wallpaper themselves
     *
     * @param screen the name of the screen
     * @param position 0 to 1 from the top left corner
     * @param left if the left button is pressed
     * @param right if the right button is pressed
     * @return if the driver could do it
     */
    virtual bool setPointer (const std::string& screen, glm::dvec2 position, bool left, bool right) { return false; }
    /**
     * @return The screens that can show a wallpaper right now
     */
    [[nodiscard]] virtual std::vector<std::string> getActiveScreens ();
    /**
     * Stops asking for frames, or starts again and draws one right away. Only matters for drivers that are told when to
     * draw, the others just don't get dispatchEventQueue called
     */
    virtual void setPaused (bool paused) { }
    /**
     * Handles events without drawing. Waits a moment for them, or until the wake descriptor has something to read
     */
    virtual void dispatchWhilePaused ();
    /**
     * For the moments in which nothing else is drawn for long: handles events without waiting, and only draws on
     * screens that have another size now
     */
    virtual void showNewSizes () { }
    /**
     * @return Position and size of every connected screen by name, whether it shows a wallpaper or not. Empty if the
     * driver doesn't know
     */
    [[nodiscard]] virtual std::map<std::string, glm::ivec4> getConnectedScreens () { return {}; }
    /**
     * @param fd stop waiting for the next frame when this file descriptor has something to read, -1 for none
     */
    void setWakeDescriptor (int fd);

protected:
    int m_wakeDescriptor = -1;

private:
    /** App that owns this driver */
    WallpaperApplication& m_app;
    Input::InputContext m_inputContext;
};
} // namespace WallpaperEngine::Render::Drivers