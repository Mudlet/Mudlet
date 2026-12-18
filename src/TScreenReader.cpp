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

#include "utils.h"

#include <algorithm>
#include <utility>

#if defined(Q_OS_WIN)
#include <QCoreApplication>
#include <QLibrary>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <oleauto.h>

#include <tuple>
#elif defined(QT_DBUS_LIB)
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#endif

namespace {
#if defined(Q_OS_WIN)
// Through nvdaControllerClient.dll, which Mudlet ships beside its executable
class NvdaBackend final : public TScreenReaderBackend
{
    using TestIfRunning = unsigned long(__stdcall*)();
    using SendText = unsigned long(__stdcall*)(const wchar_t*);

    QLibrary mLibrary{QCoreApplication::applicationDirPath() + qsl("/nvdaControllerClient.dll")};
    TestIfRunning mTestIfRunning = nullptr;
    SendText mSpeakText = nullptr;
    SendText mBrailleMessage = nullptr;

public:
    bool running() override
    {
        if (!mTestIfRunning && mLibrary.load()) {
            mSpeakText = reinterpret_cast<SendText>(mLibrary.resolve("nvdaController_speakText"));
            mBrailleMessage = reinterpret_cast<SendText>(mLibrary.resolve("nvdaController_brailleMessage"));
            if (mSpeakText && mBrailleMessage) {
                mTestIfRunning = reinterpret_cast<TestIfRunning>(mLibrary.resolve("nvdaController_testIfRunning"));
            }
        }
        return mTestIfRunning && mTestIfRunning() == ERROR_SUCCESS;
    }

    bool speak(const QString& text) override { return mSpeakText(reinterpret_cast<const wchar_t*>(text.utf16())) == ERROR_SUCCESS; }

    void braille(const QString& text) override { mBrailleMessage(reinterpret_cast<const wchar_t*>(text.utf16())); }
};

// Late bound through IDispatch, as the JAWS API is scriptable, which needs neither ATL nor Freedom Scientific's headers
class JawsBackend final : public TScreenReaderBackend
{
    IDispatch* mpJaws = nullptr;
    DISPID mSayString = DISPID_UNKNOWN;
    DISPID mRunFunction = DISPID_UNKNOWN;
    bool mComJoined = false;

    void release()
    {
        if (mpJaws) {
            mpJaws->Release();
            mpJaws = nullptr;
        }
    }

    // SayString's second argument, flush, is always false: an announcement never cuts the screen reader off
    bool call(DISPID method, const QString& text)
    {
        const bool sayString = method == mSayString;
        // DISPPARAMS lists the arguments last first
        VARIANTARG arguments[2];
        VariantInit(&arguments[0]);
        VariantInit(&arguments[1]);
        VARIANTARG& string = arguments[sayString ? 1 : 0];
        string.vt = VT_BSTR;
        string.bstrVal = SysAllocStringLen(reinterpret_cast<const OLECHAR*>(text.utf16()), static_cast<UINT>(text.size()));
        if (sayString) {
            arguments[0].vt = VT_BOOL;
            arguments[0].boolVal = VARIANT_FALSE;
        }
        DISPPARAMS parameters{arguments, nullptr, sayString ? 2u : 1u, 0};
        VARIANT result;
        VariantInit(&result);
        const bool done = string.bstrVal && SUCCEEDED(mpJaws->Invoke(method, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD, &parameters, &result, nullptr, nullptr)) && result.vt == VT_BOOL
                          && result.boolVal == VARIANT_TRUE;
        VariantClear(&result);
        VariantClear(&string);
        return done;
    }

public:
    ~JawsBackend() override { release(); }

    bool running() override
    {
        if (!FindWindowW(L"JFWUI2", nullptr)) {
            release();
            return false;
        }
        if (mpJaws) {
            return true;
        }
        // Never balanced: an apartment this started would end with it, taking down the WinRT objects Qt's locale code caches on this thread
        if (!mComJoined) {
            std::ignore = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            mComJoined = true;
        }
        CLSID jawsApi;
        if (FAILED(CLSIDFromProgID(L"FreedomSci.JawsApi", &jawsApi))
            || FAILED(CoCreateInstance(jawsApi, nullptr, CLSCTX_INPROC_SERVER | CLSCTX_LOCAL_SERVER, IID_IDispatch, reinterpret_cast<void**>(&mpJaws)))) {
            mpJaws = nullptr;
            return false;
        }
        LPOLESTR sayString = const_cast<LPOLESTR>(L"SayString");
        LPOLESTR runFunction = const_cast<LPOLESTR>(L"RunFunction");
        if (FAILED(mpJaws->GetIDsOfNames(IID_NULL, &sayString, 1, LOCALE_USER_DEFAULT, &mSayString)) || FAILED(mpJaws->GetIDsOfNames(IID_NULL, &runFunction, 1, LOCALE_USER_DEFAULT, &mRunFunction))) {
            release();
            return false;
        }
        return true;
    }

    bool speak(const QString& text) override
    {
        if (call(mSayString, text)) {
            return true;
        }
        // A JAWS that restarted leaves this object disconnected, so the next probe makes a new one
        release();
        return false;
    }

    void braille(const QString& text) override
    {
        // RunFunction takes a JAWS script call of at most 255 characters, in which a double quote would end the string
        const QString prefix = qsl("BrailleString(\"");
        const QString suffix = qsl("\")");
        QString body = text.left(255 - prefix.size() - suffix.size());
        if (!body.isEmpty() && body.back().isHighSurrogate()) {
            body.chop(1);
        }
        body.replace(QLatin1Char('"'), QLatin1Char('\''));
        std::ignore = call(mRunFunction, prefix + body + suffix);
    }
};
#elif defined(QT_DBUS_LIB)
class OrcaBackend final : public TScreenReaderBackend
{
    // Orca's current name, then the one before it; the interface is named as its service is
    static constexpr std::pair<const char*, const char*> scmServices[]{
            {"org.gnome.Orca1.Service", "/org/gnome/Orca1/Service"},
            {"org.gnome.Orca.Service", "/org/gnome/Orca/Service"},
    };

    QString mService;
    QString mPath;
    // Parents the calls still waiting on a reply, so none outlives this
    QObject mReplies;
    // A reply refused a line, so the next one probes for Orca again
    bool mLost = false;

public:
    bool running() override
    {
        QDBusConnection bus = QDBusConnection::sessionBus();
        if (!bus.isConnected()) {
            return false;
        }
        for (const auto& [service, path] : scmServices) {
            if (bus.interface()->isServiceRegistered(QString::fromLatin1(service))) {
                mService = QString::fromLatin1(service);
                mPath = QString::fromLatin1(path);
                mLost = false;
                return true;
            }
        }
        return false;
    }

    bool speak(const QString& text) override
    {
        if (mLost) {
            return false;
        }
        QDBusMessage message = QDBusMessage::createMethodCall(mService, mPath, mService, qsl("PresentMessage"));
        message << text;
        // Not waited on: Orca asks a window that has just appeared about its accessibility tree, which a main thread
        // blocked on this call cannot answer, so each would wait on the other until a timeout
        auto watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(message), &mReplies);
        QObject::connect(watcher, &QDBusPendingCallWatcher::finished, &mReplies, [this](QDBusPendingCallWatcher* call) {
            const QDBusPendingReply<bool> reply = *call;
            if (reply.isError() || !reply.value()) {
                mLost = true;
            }
            call->deleteLater();
        });
        return true;
    }

    // PresentMessage flashes the message on the braille display as well
    void braille(const QString&) override {}
};
#endif

std::vector<std::unique_ptr<TScreenReaderBackend>> platformBackends()
{
    std::vector<std::unique_ptr<TScreenReaderBackend>> backends;
#if defined(Q_OS_WIN)
    backends.push_back(std::make_unique<NvdaBackend>());
    backends.push_back(std::make_unique<JawsBackend>());
#elif defined(QT_DBUS_LIB)
    backends.push_back(std::make_unique<OrcaBackend>());
#endif
    return backends;
}
} // namespace

TScreenReader::TScreenReader(std::vector<std::unique_ptr<TScreenReaderBackend>> backends)
: mBackends(backends.empty() ? platformBackends() : std::move(backends))
{
    QAccessible::installActivationObserver(this);
    accessibilityActiveChanged(QAccessible::isActive());
}

TScreenReader::~TScreenReader()
{
    QAccessible::removeActivationObserver(this);
}

void TScreenReader::accessibilityActiveChanged(bool active)
{
    if (active == mActive) {
        return;
    }
    mActive = active;
    mpBackend = nullptr;
    mWait = scmFirstWait;
    mSinceTry.invalidate();
    if (active) {
        selectBackend();
    }
}

void TScreenReader::selectBackend()
{
    mpBackend = nullptr;
    for (const auto& backend : mBackends) {
        if (backend->running()) {
            mpBackend = backend.get();
            break;
        }
    }
    mBusy = false;
    if (mpBackend) {
        mWait = scmFirstWait;
        mSinceTry.start();
    } else {
        waitLonger();
    }
}

void TScreenReader::waitLonger()
{
    mWait = std::min(mWait * 2, scmLongestWait);
    // Timed from the end, as a hung screen reader can take seconds to answer
    mSinceTry.start();
}

bool TScreenReader::deliver(const QString& text)
{
    QElapsedTimer sending;
    sending.start();
    if (mpBackend->speak(text)) {
        // Spoken already, so a display that cannot show it must not make the caller announce it again
        mpBackend->braille(text);
        mBusy = false;
        mWait = scmFirstWait;
        return true;
    }
    if (sending.durationElapsed() < scmFirstWait) {
        mpBackend = nullptr;
        return false;
    }
    // A reply that timed out, rather than a refusal: the text is still queued with the screen reader, which is busy
    mBusy = true;
    waitLonger();
    return true;
}

bool TScreenReader::speak(const QString& text)
{
    if (!mActive) {
        return false;
    }
    // Each probe that finds no screen reader, and each line a busy one is slow to take, doubles the wait before the
    // next try, so one that is gone or hung does not hold up every line
    const bool waiting = mSinceTry.isValid() && mSinceTry.durationElapsed() < mWait;
    if (mpBackend && !(mBusy && waiting) && deliver(text)) {
        return true;
    }
    // The screen reader may have quit, or been swapped for another
    if (mpBackend || waiting) {
        return false;
    }
    selectBackend();
    return mpBackend && deliver(text);
}
