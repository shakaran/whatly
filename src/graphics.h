#ifndef GRAPHICS_H
#define GRAPHICS_H

// Whether Qt can draw with OpenGL on this system, and what to do when it
// cannot. Without a usable driver (a Flatpak without its OpenGL extension, a
// driver updated without a restart, a driver that crashes) Qt either aborts or
// shows an empty window, and the user only sees that Whatly does not open
// (issue #138). Qt Quick and WebEngine can both draw without OpenGL, so Whatly
// tries OpenGL in a separate process first and draws in software if it fails.
namespace Graphics {

// Call before QApplication, once the start-up recovery level is known. Does
// nothing outside Linux.
void prepare(int argc, char *argv[]);

// Call right after QApplication exists: programs started from Whatly must not
// inherit what prepare() put in the environment.
void cleanEnvironment();

// True when prepare() chose to draw without OpenGL.
bool isSoftware();

// What to try when the window turns out blank all the same.
enum class Fallback { None, Xcb, Software };

struct FallbackInput {
  bool userChosePlatform = false; // QT_QPA_PLATFORM was set
  bool userChoseRenderer = false; // a Qt Quick renderer was set
  bool waylandSession = false;
  bool hasX11 = false; // a Flatpak on Wayland has no X server to go to
  bool triedXcb = false;
  bool software = false; // already drawing in software
};
Fallback nextFallback(const FallbackInput &in);
Fallback nextFallback(); // for this process

// Run Whatly again in this same process once main() has returned. Not a new
// process: a Flatpak ends, with everything in it, when its first process does.
void restartAtExit(int argc, char *argv[], Fallback how);

// Whether this command line opens the window, and so is worth the check.
bool opensWindow(int argc, char *argv[]);

} // namespace Graphics

#endif // GRAPHICS_H
