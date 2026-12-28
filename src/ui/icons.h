#pragma once
#include "platform/gfx.h"

enum class Icon {
    Terminal,
    Server,
    Key,
    Shield,
    ShieldCheck,
    Search,
    Plus,
    Minus,
    Lock,
    Sun,
    Moon,
    PanelLeft,
    PanelRight,
    X,
    Star,
    StarFill,
    Folder,
    File,
    FileText,
    FileScript,
    Archive,
    ImageFile,
    Upload,
    Download,
    Refresh,
    Trash,
    Pencil,
    Copy,
    Check,
    ChevronRight,
    ChevronDown,
    ChevronLeft,
    ArrowRight,
    Sliders,
    Snippets,
    Forward,
    Transfer,
    Warning,
    Info,
    Eye,
    EyeOff,
    Bolt,
    Globe,
    Wifi
};

// Draws a 24-viewBox vector icon inside `target` (usually a square).
void drawIcon(Gfx& g, Icon kind, Rect target, Color color);
void drawBrandMark(Gfx& g, Rect target, Color loopColor, Color accentColor);
