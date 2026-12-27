#include "VideoDriver.h"

#include <poll.h>

#define PAUSED_WAIT_MS 100

using namespace WallpaperEngine::Input;
using namespace WallpaperEngine::Render::Drivers;

VideoDriver::VideoDriver (WallpaperApplication& app, MouseInput& mouseInput) :
    m_app (app), m_inputContext (mouseInput) { }

WallpaperApplication& VideoDriver::getApp () const { return this->m_app; }

InputContext& VideoDriver::getInputContext () { return this->m_inputContext; }

std::vector<std::string> VideoDriver::getActiveScreens () {
    std::vector<std::string> result;

    for (const auto& [name, viewport] : this->getOutput ().getViewports ()) {
	result.push_back (name);
    }

    return result;
}

void VideoDriver::setWakeDescriptor (const int fd) { this->m_wakeDescriptor = fd; }

void VideoDriver::dispatchWhilePaused () {
    pollfd descriptor = { .fd = this->m_wakeDescriptor, .events = POLLIN, .revents = 0 };

    ::poll (&descriptor, 1, PAUSED_WAIT_MS);
}
