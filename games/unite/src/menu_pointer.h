// The mouse in Nicktoons Unite!'s menus, the way PC menus work (ReUnite enhancement):
// moving the mouse over an entry highlights it, a left click on an entry picks it and a click anywhere else does
// nothing, the right button and the wheel keep their controls.ini roles (back; up and down), and the OS cursor shows
// only in menus and only while the mouse is the device in use (any key or controller input hides it until the mouse
// moves again). The keyboard and controller paths are untouched.
#pragma once

class PS2Runtime;

namespace reunite::menus
{
    // A frame hook (every vblank, on the EE thread) that reads the game's menus from RAM and drives them from the
    // mouse (runtime/ps2_pointer.h; the parts every game shares: src/menu_mouse.h, src/gui_widget.h).
    // REUNITE_MENU_POINTER=0 turns it off (the mouse is then only the button bindings); REUNITE_MENU_POINTER_LOG=1
    // logs what it does to stderr. Install before the runtime runs. Scripted tests: the pad FIFO's "!mouse".
    void installPointer(PS2Runtime &runtime);
}
