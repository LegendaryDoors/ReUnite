#pragma once

// Modified by ReUnite (2026-11-26): setAspectAtNextImage, the aspect from the first new image drawn after the call.
// The aspect ratio of the picture while the game runs (PCSX2's GS only; nothing with the built-in GS).
// Its own header so that changing it does not rebuild the generated code.
namespace ps2x::gs
{
    enum class Aspect
    {
        R4_3,
        R16_9,
        Stretch, // fill the window
    };

    // At once, for the next field presented.
    void setAspect(Aspect aspect);

    // From the first field, among those queued for the GS from now on, that shows a new image (the game moved its display
    // buffer): the image the game draws after this call is shown with the new aspect and the one on screen keeps the
    // current one, also while the GS thread is still presenting fields queued earlier. At the latest from the 8th field
    // queued from now on (a game whose display buffer never moves). setAspect cancels it.
    void setAspectAtNextImage(Aspect aspect);
}
