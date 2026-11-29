#include "EditorUpdates/EditorUpdatesMac.h"

#import <AppKit/AppKit.h>
#import <Sparkle/Sparkle.h>

namespace GameEngine::Editor
{
void EditorUpdatesMac::AddMenuItem()
{
    NSMenu* applicationMenu = [[[NSApp mainMenu] itemAtIndex:0] submenu];
    if ([applicationMenu numberOfItems] == 0)
        return;

    // Keep the updater alive across native menu rebuilds.
    static SPUStandardUpdaterController* updater =
        [[SPUStandardUpdaterController alloc] initWithUpdaterDelegate:nil userDriverDelegate:nil];
    NSMenuItem* item = [[NSMenuItem alloc] initWithTitle:@"Check for Updates…"
                                                action:@selector(checkForUpdates:)
                                         keyEquivalent:@""];
    [item setTarget:updater];
    [applicationMenu insertItem:item atIndex:1];
    [item release];
}
}
