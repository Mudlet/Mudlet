#ifndef MUDLET_MACARROWKEY_H
#define MUDLET_MACARROWKEY_H

// Copyright (C) 2026 by Mudlet Developers
// SPDX-License-Identifier: GPL-2.0-or-later

#include <QKeyEvent>

namespace MacArrowKey {

inline bool isArrow(int key)
{
    return key >= Qt::Key_Left && key <= Qt::Key_Down;
}

inline bool canAddKeypadModifier([[maybe_unused]] const QKeyEvent& event)
{
#if defined(Q_OS_MACOS)
    if (event.modifiers().testFlag(Qt::KeypadModifier)) {
        return false;
    }

    // Cocoa passes through the kVK_*Arrow codes from HIToolbox's Events.h.
    // A Qt arrow alone may be a keypad digit in navigation mode or lack a native code.
    switch (event.key()) {
    case Qt::Key_Left:
        return event.nativeVirtualKey() == 0x7b;
    case Qt::Key_Right:
        return event.nativeVirtualKey() == 0x7c;
    case Qt::Key_Down:
        return event.nativeVirtualKey() == 0x7d;
    case Qt::Key_Up:
        return event.nativeVirtualKey() == 0x7e;
    }
#endif
    return false;
}

} // namespace MacArrowKey

#endif // MUDLET_MACARROWKEY_H
