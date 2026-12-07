/***************************************************************************
 *   Copyright (C) 2026 by Vadim Peretokin - vadim.peretokin@mudlet.org    *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 *   This program is distributed in the hope that it will be useful,       *
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         *
 *   GNU General Public License for more details.                          *
 *                                                                         *
 *   You should have received a copy of the GNU General Public License     *
 *   along with this program; if not, write to the                         *
 *   Free Software Foundation, Inc.,                                       *
 *   59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.             *
 ***************************************************************************/

#include "TScreenReader.h"

#include <prism.h>

#include <chrono>

namespace {
void PRISM_CALL reselectLater(void* userdata)
{
    // Prism calls this on its poll thread, which must neither block nor touch the backend
    QMetaObject::invokeMethod(static_cast<QObject*>(userdata), "selectBackend", Qt::QueuedConnection);
}

void PRISM_CALL availabilityChanged(void* userdata, PrismBackendId, const char*, bool)
{
    reselectLater(userdata);
}
} // namespace

TScreenReader::TScreenReader(QObject* parent, PrismRegistry* registry)
: QObject(parent)
, mpRegistry(registry)
{
    QAccessible::installActivationObserver(this);
    if (QAccessible::isActive()) {
        start();
    }
}

TScreenReader::~TScreenReader()
{
    QAccessible::removeActivationObserver(this);
    stop();
}

void TScreenReader::accessibilityActiveChanged(bool active)
{
    if (active) {
        start();
    } else {
        stop();
    }
}

void TScreenReader::start()
{
    if (mpContext) {
        return;
    }
    PrismConfig config = prism_config_init();
    config.registry = mpRegistry;
    config.availability_callback = availabilityChanged;
    config.availability_baseline_callback = reselectLater;
    config.availability_userdata = this;
    mpContext = prism_init(&config);
    if (mpContext) {
        selectBackend();
    }
}

void TScreenReader::stop()
{
    freeBackend();
    if (mpContext) {
        // Joins the poll thread, so no callback can reach this object afterwards
        prism_shutdown(mpContext);
        mpContext = nullptr;
    }
}

void TScreenReader::freeBackend()
{
    if (mpBackend) {
        prism_backend_free(mpBackend);
        mpBackend = nullptr;
    }
}

void TScreenReader::selectBackend()
{
    freeBackend();
    mSinceSelection.start();
    if (!mpContext) {
        return;
    }
    // The registry is ordered by priority, highest first
    const size_t count = prism_registry_count(mpContext);
    for (size_t i = 0; i < count; ++i) {
        PrismBackend* backend = prism_registry_create(mpContext, prism_registry_id_at(mpContext, i));
        if (!backend) {
            continue;
        }
        if (prism_backend_initialize(backend) == PRISM_OK) {
            const uint64_t features = prism_backend_get_features(backend);
            if ((features & PRISM_BACKEND_IS_SCREEN_READER) && (features & PRISM_BACKEND_SUPPORTS_SPEAK)) {
                mpBackend = backend;
                mBraille = features & PRISM_BACKEND_SUPPORTS_BRAILLE;
                return;
            }
        }
        prism_backend_free(backend);
    }
}

bool TScreenReader::speak(const QString& text)
{
    const QByteArray utf8 = text.toUtf8();
    if (mpBackend && send(utf8)) {
        return true;
    }
    // The screen reader may have quit, been swapped for another or come back since Prism last polled; the
    // wait keeps a reader that is gone, or hung, from costing a full probe on every line
    using namespace std::chrono_literals;
    if (!mpContext || (mSinceSelection.isValid() && mSinceSelection.durationElapsed() < 1s)) {
        return false;
    }
    selectBackend();
    return mpBackend && send(utf8);
}

bool TScreenReader::send(const QByteArray& utf8)
{
    if (prism_backend_speak(mpBackend, utf8.constData(), false) != PRISM_OK) {
        return false;
    }
    // Spoken already, so a display that cannot show it must not make the caller announce it again
    if (mBraille) {
        prism_backend_braille(mpBackend, utf8.constData());
    }
    return true;
}
