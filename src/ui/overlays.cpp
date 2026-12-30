#include "app/app.h"

void paintOverlays(App& app, Ui& ui, const Palette& t, float w, float h) {
    float a = std::clamp(ui.overlayAnim, 0.0f, 1.0f);
    bool layer = a < 0.999f;
    // Fade the whole overlay stack (scrim + dialog) together; the scrim stays full-bleed.
    if (layer)
        ui.g->pushLayer(a);
    switch (app.overlay) {
        case Overlay::HostEditor:
            paintHostEditor(app, ui, t, w, h);
            break;
        case Overlay::Keychain:
            paintKeychain(app, ui, t, w, h);
            break;
        case Overlay::KnownHosts:
            paintKnownHosts(app, ui, t, w, h);
            break;
        case Overlay::HostKey:
            paintHostKey(app, ui, t, w, h);
            break;
        case Overlay::Snippets:
            paintSnippets(app, ui, t, w, h);
            break;
        case Overlay::Forwarding:
            paintForwarding(app, ui, t, w, h);
            break;
        case Overlay::ImportExport:
            paintImportExport(app, ui, t, w, h);
            break;
        case Overlay::Settings:
            paintSettings(app, ui, t, w, h);
            break;
        case Overlay::Palette:
            paintPalette(app, ui, t, w, h);
            break;
        case Overlay::SplitMenu:
            paintSplitMenu(app, ui, t, w, h, 0, 0);
            break;
        case Overlay::TabMenu:
            paintTabMenu(app, ui, t, w, h);
            break;
        case Overlay::None:
            break;
    }
    if (layer)
        ui.g->popLayer();
}
