#pragma once

#include <cstdint>
#include <string>

@class NSImage;
@class NSMenuItem;

namespace GameEngine::Platform
{
/// Loads a menu-sized image and returns a retained object. Zero tint preserves the source colors.
NSImage* CreateMenuIconImage(const std::string& imagePath, uint32_t tint);

/// Assigns the image and keeps it visible in AppKit's macOS 27 menus.
void SetMenuItemImage(NSMenuItem* item, NSImage* image);
}
