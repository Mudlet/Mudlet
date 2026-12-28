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

// NEW_ENVIRON (RFC 1572) and its MNES profile
// (https://tintin.mudhalla.net/protocols/mnes/) are the out-of-band protocol
// where nearly all the behaviour is in what Mudlet *sends*: a game asks for variables
// and every answer, every "I do not maintain that one", and every later INFO
// update goes out on the wire, where nothing inside the client can see it. So
// these tests read the bytes off a recording server rather than off Mudlet, and
// assert on the reply a game would actually parse.
//
// Requests arrive by loopback so they are processed before the call returns; the
// replies are real socket writes, waited out by asking for a DO TIMING_MARK
// afterwards. Mudlet always answers that with WONT TIMING_MARK, so a test that
// expects no reply at all has a deterministic marker to wait for rather than a
// fixed sleep that would pass on a slow runner by accident.

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <chrono>
#include <optional>

#include "Host.h"
#include "TConsoleModel.h"
#include "TMarkdown.h"
#include "MudletInstanceCoordinator.h"
#include "MudletApp.h"
#include "ProfileTestHelper.h"
#include "RecordingTelnetServer.h"
#include "ctelnet.h"
#include "dlgConnectionProfiles.h"
#include "mudlet.h"
#include "utils.h"

#include "GroupedTest.h"

using namespace std::chrono_literals;

// One NEW_ENVIRON variable as it appears in an IS or INFO reply. RFC 1572 makes
// "defined but empty" and "not defined at all" different things - a VAL byte
// with nothing after it against no VAL byte - so hasValue is not the same
// question as value.isEmpty().
struct EnvironVariable
{
    char type = NEW_ENVIRON_VAR;
    QByteArray name;
    bool hasValue = false;
    QByteArray value;
};

// The variables in an IS or INFO payload, the leading command byte already
// dropped by the caller. NEW_ENVIRON_ESC quotes the byte that follows it, which
// is how a name or value gets to carry one of the protocol's own delimiters.
static QList<EnvironVariable> variablesIn(const QByteArray& payload)
{
    QList<EnvironVariable> found;
    int i = 0;
    while (i < payload.size()) {
        const char type = payload.at(i);
        if (type != NEW_ENVIRON_VAR && type != NEW_ENVIRON_USERVAR) {
            ++i;
            continue;
        }
        EnvironVariable variable;
        variable.type = type;
        ++i;
        bool readingValue = false;
        while (i < payload.size()) {
            const char byte = payload.at(i);
            if (byte == NEW_ENVIRON_ESC && i + 1 < payload.size()) {
                (readingValue ? variable.value : variable.name).append(payload.at(i + 1));
                i += 2;
                continue;
            }
            if (byte == NEW_ENVIRON_VAR || byte == NEW_ENVIRON_USERVAR) {
                break;
            }
            if (byte == NEW_ENVIRON_VAL && !readingValue) {
                readingValue = true;
                variable.hasValue = true;
                ++i;
                continue;
            }
            (readingValue ? variable.value : variable.name).append(byte);
            ++i;
        }
        found.append(variable);
    }
    return found;
}

class TelnetNewEnvironTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mConfigDir;
    QByteArray mSavedXdg;
    RecordingTelnetServer* mpServer = nullptr;
    Host* mpHost = nullptr;
    const QString mHostname = qsl("Test-Telnet-New-Environ");
    const QString mLocalhost = qsl("localhost");

    // setupConfig() consults portable.txt before the XDG logic
    static bool portableMarkerPresent()
    {
        return QFileInfo::exists(qsl("%1/portable.txt").arg(QCoreApplication::applicationDirPath())) || QFileInfo::exists(qsl("%1/.config/mudlet/portable.txt").arg(QDir::homePath()));
    }

    static QByteArray subnegotiation(const char option, const QByteArray& payload)
    {
        QByteArray data;
        data.append(TN_IAC).append(TN_SB).append(option).append(payload).append(TN_IAC).append(TN_SE);
        return data;
    }

    void feed(const QByteArray& data)
    {
        QByteArray copy = data;
        mpHost->mTelnet.loopbackTest(copy);
    }

    void announce(const char command, const char option)
    {
        QByteArray data;
        data.append(TN_IAC).append(command).append(option);
        feed(data);
    }

    // Waits out whatever the request under test produced. Mudlet answers a DO
    // TIMING_MARK with WONT TIMING_MARK whatever else is going on (RFC 860), so
    // that answer arriving means every earlier reply is already recorded -
    // including a reply of nothing at all, which is why no test here sleeps.
    QByteArray sentBytes()
    {
        announce(TN_DO, OPT_TIMING_MARK);
        QByteArray marker;
        marker.append(TN_IAC).append(TN_WONT).append(OPT_TIMING_MARK);
        const bool arrived = QTest::qWaitFor(
                [this, &marker]() {
                    return mpServer->received().contains(marker);
                },
                10s);
        if (!arrived) {
            // Mudlet answers a DO TIMING_MARK whatever else is going on, so this
            // is never a slow reply - the connection is gone and every "nothing
            // was sent" below would pass for the wrong reason.
            QTest::qFail("the telnet marker never came back, so the capture is worthless", __FILE__, __LINE__);
            return {};
        }
        const QByteArray stream = mpServer->received();
        // Cleared here rather than by the caller: a second call would otherwise
        // match the first call's marker, skip its wait and hand back the earlier
        // request's bytes.
        mpServer->forgetReceived();
        // The marker belongs to the wait, not to the request under test.
        const int markerAt = stream.indexOf(marker);
        return markerAt >= 0 ? stream.left(markerAt) : stream;
    }

    // The NEW_ENVIRON replies in what Mudlet has sent since the last clear.
    QList<Subnegotiation> newEnvironReplies() { return subnegotiationsFor(sentBytes(), static_cast<unsigned char>(OPT_NEW_ENVIRON)); }


    // Turns the protocol on the way a game does, and clears the recorder. The DO
    // that answers it can still land afterwards, which is why the assertions
    // below filter to NEW_ENVIRON subnegotiations rather than reading the raw
    // stream.
    void enableNewEnviron()
    {
        announce(TN_WILL, OPT_NEW_ENVIRON);
        QVERIFY2(mpHost->mTelnet.isNewEnvironEnabled(), "NEW_ENVIRON did not turn on, so nothing below would be answered");
        mpServer->forgetReceived();
    }

    void requestSend(const QByteArray& body) { feed(subnegotiation(OPT_NEW_ENVIRON, QByteArray(1, NEW_ENVIRON_SEND) + body)); }

    // A fresh connection, which is the one thing that clears the record of what
    // this game has asked for so far - it outlives a test method otherwise.
    void reconnect()
    {
        QSignalSpy connected(&mpHost->mTelnet, &cTelnet::signal_connected);
        mpHost->mTelnet.disconnectIt();
        mpHost->mTelnet.reconnect();
        QVERIFY2(connected.wait(15s), "the profile did not come back after a reconnect");
        mpServer->forgetReceived();
    }

    static QByteArray named(const char type, const QByteArray& name) { return QByteArray(1, type) + name; }

    // The variables of the one reply a test expects, or an empty list and a
    // description of what was captured instead - QCOMPARE cannot be used in a
    // helper that returns a value, so the caller checks 'problem' first and gets
    // a failure message that says what went wrong rather than "size 0 != 1".
    QList<EnvironVariable> soleReplyVariables(const char expectedCommand, QString& problem)
    {
        problem.clear();
        const QList<Subnegotiation> replies = newEnvironReplies();
        if (replies.size() != 1) {
            problem = qsl("expected exactly one NEW_ENVIRON reply, captured %1").arg(replies.size());
            return {};
        }
        const QByteArray payload = replies.first().payload;
        if (payload.isEmpty()) {
            problem = qsl("the reply carried no command byte at all");
            return {};
        }
        if (payload.at(0) != expectedCommand) {
            problem = qsl("the reply's command byte was %1, expected %2").arg(QString::number(payload.at(0)), QString::number(expectedCommand));
            return {};
        }
        return variablesIn(payload.mid(1));
    }

    // How many hyperlink capabilities are on offer, counted off the advertised
    // set rather than hard-coded, so one added later does not need this updating.
    int advertisedHyperlinkVariables() const
    {
        const QMap<QString, QPair<bool, QString>> newEnvironDataMap = mpHost->mTelnet.getNewEnvironDataMap();
        int advertised = 0;
        for (auto it = newEnvironDataMap.cbegin(); it != newEnvironDataMap.cend(); ++it) {
            if (it.key().startsWith(qsl("OSC_HYPERLINKS"))) {
                ++advertised;
            }
        }
        return advertised;
    }

    static EnvironVariable variableNamed(const QList<EnvironVariable>& variables, const QByteArray& name)
    {
        for (const EnvironVariable& variable : variables) {
            if (variable.name == name) {
                return variable;
            }
        }
        return EnvironVariable{};
    }

    // The named variable out of every INFO captured since the last clear. One
    // preference can stand behind several variables - the screen reader one is
    // also a bit in MTTS - so each gets its own INFO and this looks across them
    // rather than insisting on a single reply the way soleReplyVariables does.
    EnvironVariable infoVariableNamed(const QByteArray& name, QString& problem)
    {
        problem.clear();
        QList<EnvironVariable> updates;
        const QList<Subnegotiation> replies = newEnvironReplies();
        for (const Subnegotiation& reply : replies) {
            if (reply.payload.isEmpty() || reply.payload.at(0) != NEW_ENVIRON_INFO) {
                problem = qsl("a captured NEW_ENVIRON reply was not an INFO");
                return {};
            }
            updates.append(variablesIn(reply.payload.mid(1)));
        }
        const EnvironVariable found = variableNamed(updates, name);
        if (found.name.isEmpty()) {
            problem = qsl("no INFO carried %1, out of %2 variable(s) in %3 reply(s)").arg(QString::fromUtf8(name), QString::number(updates.size()), QString::number(replies.size()));
        }
        return found;
    }

private slots:
    void initTestCase()
    {
        if (portableMarkerPresent()) {
            QSKIP("portable.txt present - it takes precedence over XDG_CONFIG_HOME, so the config dir cannot be redirected");
        }

        // A config root of this process's own. Sharing the developer's
        // ~/.config/mudlet means sharing a profile list, so a second copy of
        // this test running at the same time is told the name it types is
        // already in use and never gets an enabled Connect button. Since #9712
        // the opt-in that makes setupConfig() adopt a directory is
        // $XDG_CONFIG_HOME/mudlet/profiles, not the mudlet directory alone.
        QVERIFY(mConfigDir.isValid());
        QVERIFY(QDir().mkpath(qsl("%1/mudlet/profiles").arg(mConfigDir.path())));
        mSavedXdg = qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", mConfigDir.path().toUtf8());

        mpServer = new RecordingTelnetServer(qApp);
        QVERIFY2(mpServer->start(), "RecordingTelnetServer failed to bind a loopback port");

        mudlet::start();
        mudlet::self()->setupConfig();
        QCOMPARE(MudletApp::getMudletPath(enums::mainPath), qsl("%1/mudlet").arg(mConfigDir.path()));
        mudlet::self()->takeOwnershipOfInstanceCoordinator(std::make_unique<MudletInstanceCoordinator>("MudletInstanceCoordinator"));
        mudlet::self()->init();
        mudlet::self()->setStorePasswordsSecurely(false);
        QDir(MudletApp::getMudletPath(enums::profileHomePath, mHostname)).removeRecursively();

        mpHost = TestProfile::create(mHostname, mLocalhost, QString::number(mpServer->serverPort()));
        QVERIFY2(mpHost, "Could not create the test profile - see the warning above for the step that timed out.");

        QSignalSpy connected(&mpHost->mTelnet, &cTelnet::signal_connected);
        if (connected.isEmpty()) {
            QVERIFY2(connected.wait(15s), "The test profile never connected to the recording server.");
        }
    }

    void cleanupTestCase()
    {
        mpHost = nullptr;
        delete mpServer;
        mpServer = nullptr;
        // Null when initTestCase skipped or failed ahead of mudlet::start()
        if (mudlet::self()) {
            QDir(MudletApp::getMudletPath(enums::profileHomePath, mHostname)).removeRecursively();
            delete mudlet::self();
        }
        mSavedXdg.isNull() ? qunsetenv("XDG_CONFIG_HOME") : qputenv("XDG_CONFIG_HOME", mSavedXdg);
    }

    // Every test starts from the preferences a fresh profile has, so one that
    // turns MNES (or the protocol itself) off cannot decide what the next sees.
    void init()
    {
        QVERIFY(mpHost);
        mpHost->mEnableNEWENVIRON = true;
        mpHost->mEnableMNES = false;
        mpHost->mAdvertiseScreenReader = false;
        mpHost->mEnableOSC8Hyperlinks = true;
        mpHost->mEnableMarkdown = true;
        mpServer->forgetReceived();
    }

    // The negotiation itself: an offer is taken up, and taken up only if the
    // player left the protocol on.
    void test_serverOfferIsAnsweredAccordingToThePreference()
    {
        announce(TN_WILL, OPT_NEW_ENVIRON);
        QVERIFY2(mpHost->mTelnet.isNewEnvironEnabled(), "an offered NEW_ENVIRON was not turned on");
        QByteArray expected;
        expected.append(TN_IAC).append(TN_DO).append(OPT_NEW_ENVIRON);
        QVERIFY2(sentBytes().contains(expected), "Mudlet did not answer WILL NEW-ENVIRON with DO");

        mpServer->forgetReceived();
        mpHost->mEnableNEWENVIRON = false;
        announce(TN_WILL, OPT_NEW_ENVIRON);
        QVERIFY2(!mpHost->mTelnet.isNewEnvironEnabled(), "NEW_ENVIRON stayed on after the player turned it off");
        expected.clear();
        expected.append(TN_IAC).append(TN_DONT).append(OPT_NEW_ENVIRON);
        QVERIFY2(sentBytes().contains(expected), "Mudlet did not refuse NEW-ENVIRON with DONT when the preference was off");
    }

    // A bare SEND asks for everything Mudlet is prepared to say. All of it is
    // sent as USERVAR, because the two RFC 1572 well-known names (USER and
    // SYSTEMTYPE) are deliberately not advertised without an opt-in.
    void test_bareSendReturnsEveryVariable()
    {
        enableNewEnviron();
        requestSend({});

        const QList<Subnegotiation> replies = newEnvironReplies();
        QCOMPARE(replies.size(), 1);
        QCOMPARE(replies.first().payload.at(0), NEW_ENVIRON_IS);

        const QList<EnvironVariable> variables = variablesIn(replies.first().payload.mid(1));
        // Exactly the advertised set, so a variable dropped from the reply is a
        // failure rather than a number that still clears a loose floor.
        QCOMPARE(variables.size(), mpHost->mTelnet.getNewEnvironDataMap().size());
        QVERIFY2(variables.size() > 20, qPrintable(qsl("only %1 variables are advertised at all, so the comparison above proves little").arg(variables.size())));

        for (const EnvironVariable& variable : variables) {
            QVERIFY2(variable.type == NEW_ENVIRON_USERVAR, qPrintable(qsl("%1 was sent as a well-known VAR, which needs an opt-in").arg(QString::fromLatin1(variable.name))));
        }

        QCOMPARE(variableNamed(variables, "CLIENT_NAME").value, QByteArray("MUDLET"));
        QCOMPARE(variableNamed(variables, "CHARSET").value, QByteArray("UTF-8"));
        QCOMPARE(variableNamed(variables, "TERMINAL_TYPE").value, QByteArray("ANSI-TRUECOLOR"));
        QCOMPARE(variableNamed(variables, "ANSI").value, QByteArray("1"));
        QCOMPARE(variableNamed(variables, "VT100").value, QByteArray("0"));
        QCOMPARE(variableNamed(variables, "WORD_WRAP").value, QByteArray::number(mpHost->mWrapAt));
        QVERIFY2(!variableNamed(variables, "CLIENT_VERSION").value.isEmpty(), "CLIENT_VERSION came back without a version");
    }

    // Naming one variable gets that one and nothing else, which is what a game
    // polling a single value relies on.
    void test_namedUservarIsAnsweredOnItsOwn()
    {
        enableNewEnviron();
        requestSend(named(NEW_ENVIRON_USERVAR, "CHARSET"));

        QString problem;
        const QList<EnvironVariable> variables = soleReplyVariables(NEW_ENVIRON_IS, problem);
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        QCOMPARE(variables.size(), 1);
        const EnvironVariable variable = variables.first();
        QCOMPARE(variable.type, NEW_ENVIRON_USERVAR);
        QCOMPARE(variable.name, QByteArray("CHARSET"));
        QVERIFY(variable.hasValue);
        QCOMPARE(variable.value, QByteArray("UTF-8"));
    }

    // RFC 1572 keeps the two namespaces apart: asked for a value Mudlet keeps as
    // a USERVAR under the well-known VAR type, the answer has to be "not defined
    // there" - a name with no VALUE after it - rather than the value.
    void test_uservarAskedForAsAWellKnownVariableComesBackUndefined()
    {
        enableNewEnviron();
        requestSend(named(NEW_ENVIRON_VAR, "CHARSET"));

        QString problem;
        const QList<EnvironVariable> variables = soleReplyVariables(NEW_ENVIRON_IS, problem);
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        QCOMPARE(variables.size(), 1);
        const EnvironVariable variable = variables.first();
        QCOMPARE(variable.type, NEW_ENVIRON_VAR);
        QCOMPARE(variable.name, QByteArray("CHARSET"));
        QVERIFY2(!variable.hasValue, "a USERVAR was answered under the VAR type instead of being reported undefined there");
    }

    // A name Mudlet has never heard of is answered, not ignored: RFC 1572 wants
    // the variable echoed with no VALUE so the game stops waiting on it.
    void test_unknownVariableComesBackUndefined()
    {
        enableNewEnviron();
        requestSend(named(NEW_ENVIRON_USERVAR, "NOT_A_MUDLET_VARIABLE"));

        QString problem;
        const QList<EnvironVariable> variables = soleReplyVariables(NEW_ENVIRON_IS, problem);
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        QCOMPARE(variables.size(), 1);
        const EnvironVariable variable = variables.first();
        QCOMPARE(variable.type, NEW_ENVIRON_USERVAR);
        QCOMPARE(variable.name, QByteArray("NOT_A_MUDLET_VARIABLE"));
        QVERIFY2(!variable.hasValue, "a variable Mudlet does not maintain was answered with a value");
    }

    // A type byte with no name after it means "everything of this type", so the
    // two types select different halves of the advertised set - and Mudlet's
    // well-known half is deliberately empty.
    void test_bareTypeByteSelectsThatTypeOnly()
    {
        enableNewEnviron();
        requestSend(QByteArray(1, NEW_ENVIRON_USERVAR));
        const QList<Subnegotiation> uservarReplies = newEnvironReplies();
        QCOMPARE(uservarReplies.size(), 1);
        const QList<EnvironVariable> uservars = variablesIn(uservarReplies.first().payload.mid(1));
        QCOMPARE(uservars.size(), mpHost->mTelnet.getNewEnvironDataMap().size());

        mpServer->forgetReceived();
        requestSend(QByteArray(1, NEW_ENVIRON_VAR));
        const QList<Subnegotiation> varReplies = newEnvironReplies();
        QCOMPARE(varReplies.size(), 1);
        QCOMPARE(varReplies.first().payload.at(0), NEW_ENVIRON_IS);
        QVERIFY2(variablesIn(varReplies.first().payload.mid(1)).isEmpty(), "well-known variables were advertised even though none are opted in to");
    }

    // A game may put any byte in a variable name, the protocol's own delimiters
    // included, as long as it quotes them - and the echo has to quote them right
    // back or the reply reads as several variables at the far end.
    //
    // The quoting is asserted on the raw capture rather than on the decoded name:
    // an IAC that lost its doubling decodes to the same name, so only the bytes
    // themselves can say whether it was quoted. NEW_ENVIRON_ESC quoting is not
    // undone on the receive side, so the name that comes back carries the ESC
    // bytes the game sent - that is Mudlet's behaviour today rather than what
    // RFC 1572 asks for, and this pins it so a conformance fix is a deliberate
    // change to this test and not a surprise.
    void test_specialBytesInARequestedNameAreQuotedInTheReply()
    {
        enableNewEnviron();

        // IAC arrives doubled and is un-doubled by the telnet reader, so what
        // reaches NEW_ENVIRON is one 0xFF; VAL and ESC are not telnet-special
        // and arrive as themselves.
        QByteArray rawName;
        rawName.append('A').append(static_cast<char>(TN_IAC)).append(static_cast<char>(TN_IAC)).append('B').append(NEW_ENVIRON_ESC).append('C').append(NEW_ENVIRON_VAL).append('D');
        requestSend(named(NEW_ENVIRON_USERVAR, rawName));

        const QByteArray wire = sentBytes();

        // What a game reads off the socket: IAC doubled again for telnet, ESC
        // and VAL each quoted with an ESC for NEW_ENVIRON.
        QByteArray expectedOnTheWire;
        expectedOnTheWire.append('A')
                .append(static_cast<char>(TN_IAC))
                .append(static_cast<char>(TN_IAC))
                .append('B')
                .append(NEW_ENVIRON_ESC)
                .append(NEW_ENVIRON_ESC)
                .append('C')
                .append(NEW_ENVIRON_ESC)
                .append(NEW_ENVIRON_VAL)
                .append('D');
        QVERIFY2(wire.contains(expectedOnTheWire), qPrintable(qsl("the reply did not quote the name it echoed; it reads %1").arg(QString::fromLatin1(wire.toHex(' ')))));

        const QList<Subnegotiation> replies = subnegotiationsFor(wire, static_cast<unsigned char>(OPT_NEW_ENVIRON));
        QCOMPARE(replies.size(), 1);
        const QList<EnvironVariable> variables = variablesIn(replies.first().payload.mid(1));
        QCOMPARE(variables.size(), 1);

        QByteArray expectedName;
        expectedName.append('A').append(static_cast<char>(TN_IAC)).append('B').append(NEW_ENVIRON_ESC).append('C').append(NEW_ENVIRON_VAL).append('D');
        QCOMPARE(variables.first().name, expectedName);
        QVERIFY2(!variables.first().hasValue, "a name full of delimiters was matched against a variable Mudlet maintains");
    }

    // A game asks for several variables in one SEND far more often than for one,
    // and the parser carries state between them - the name it has collected is
    // only flushed when the next type byte arrives. Asking for one name at a time
    // never runs that flush.
    void test_severalNamesInOneRequestAreAllAnswered()
    {
        enableNewEnviron();
        requestSend(named(NEW_ENVIRON_USERVAR, "CHARSET") + named(NEW_ENVIRON_USERVAR, "ANSI") + named(NEW_ENVIRON_USERVAR, "TRUECOLOR"));

        QString problem;
        const QList<EnvironVariable> variables = soleReplyVariables(NEW_ENVIRON_IS, problem);
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        QCOMPARE(variables.size(), 3);
        QCOMPARE(variableNamed(variables, "CHARSET").value, QByteArray("UTF-8"));
        QCOMPARE(variableNamed(variables, "ANSI").value, QByteArray("1"));
        QCOMPARE(variableNamed(variables, "TRUECOLOR").value, QByteArray("1"));
    }

    // The two namespaces in one request, which is where the parser has to keep
    // track of which type the name it is collecting belongs to. The USERVAR comes
    // first so the name before the switch is flushed by the well-known arm - the
    // mirror of the arm the all-USERVAR request above runs.
    void test_aRequestMixingBothNamespacesKeepsThemApart()
    {
        enableNewEnviron();
        requestSend(named(NEW_ENVIRON_USERVAR, "ANSI") + named(NEW_ENVIRON_VAR, "CHARSET"));

        QString problem;
        const QList<EnvironVariable> variables = soleReplyVariables(NEW_ENVIRON_IS, problem);
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        QCOMPARE(variables.size(), 2);

        const EnvironVariable wellKnown = variableNamed(variables, "CHARSET");
        QCOMPARE(wellKnown.type, NEW_ENVIRON_VAR);
        QVERIFY2(!wellKnown.hasValue, "a name asked for under the well-known type came back with the USERVAR value");

        const EnvironVariable userVar = variableNamed(variables, "ANSI");
        QCOMPARE(userVar.type, NEW_ENVIRON_USERVAR);
        QCOMPARE(userVar.value, QByteArray("1"));
    }

    // The other half of negotiation: a game that asks Mudlet to turn NEW_ENVIRON
    // on, rather than offering to, and then withdraws its request.
    void test_aRequestToEnableIsAnsweredAndCanBeWithdrawn()
    {
        announce(TN_DO, OPT_NEW_ENVIRON);
        QVERIFY2(mpHost->mTelnet.isNewEnvironEnabled(), "a DO NEW-ENVIRON did not turn the protocol on");
        QByteArray expected;
        expected.append(TN_IAC).append(TN_WILL).append(OPT_NEW_ENVIRON);
        QVERIFY2(sentBytes().contains(expected), "Mudlet did not answer DO NEW-ENVIRON with WILL");

        mpServer->forgetReceived();
        announce(TN_DONT, OPT_NEW_ENVIRON);
        QVERIFY2(!mpHost->mTelnet.isNewEnvironEnabled(), "a DONT NEW-ENVIRON left the protocol on");

        mpServer->forgetReceived();
        requestSend({});
        QVERIFY2(newEnvironReplies().isEmpty(), "Mudlet kept answering NEW_ENVIRON after the game withdrew its request");
    }

    // Two malformed requests that must produce nothing rather than a reply built
    // from whatever the bytes happened to say: one too short to hold a command,
    // and one whose command is not SEND.
    void test_malformedRequestsAreIgnored()
    {
        enableNewEnviron();

        feed(subnegotiation(OPT_NEW_ENVIRON, {}));
        QVERIFY2(newEnvironReplies().isEmpty(), "a NEW_ENVIRON subnegotiation with no command byte was answered");

        mpServer->forgetReceived();
        feed(subnegotiation(OPT_NEW_ENVIRON, QByteArray(1, NEW_ENVIRON_IS) + named(NEW_ENVIRON_VAR, "CHARSET")));
        QVERIFY2(newEnvironReplies().isEmpty(), "a NEW_ENVIRON request that was not a SEND was answered");

        // The control: a well-formed request over the same connection is still
        // answered, so neither silence above can be the capture having died.
        mpServer->forgetReceived();
        requestSend(named(NEW_ENVIRON_USERVAR, "CHARSET"));
        QCOMPARE(newEnvironReplies().size(), 1);
    }

    // Nothing at all goes out once the game has withdrawn the option, neither an
    // answer to a request nor an unsolicited update.
    void test_nothingIsSentOnceTheGameWithdrawsTheOption()
    {
        enableNewEnviron();
        requestSend({});
        QCOMPARE(newEnvironReplies().size(), 1);

        announce(TN_WONT, OPT_NEW_ENVIRON);
        QVERIFY2(!mpHost->mTelnet.isNewEnvironEnabled(), "a withdrawn NEW_ENVIRON was still marked enabled");

        mpServer->forgetReceived();
        requestSend({});
        mpHost->mTelnet.sendInfoNewEnvironValue(qsl("CHARSET"));
        QVERIFY2(newEnvironReplies().isEmpty(), "Mudlet kept answering NEW_ENVIRON after the game withdrew it");
    }

    // Turning the protocol off mid-session is the player withdrawing it rather
    // than the game: nothing renegotiates, so the option stays negotiated and
    // only the preference says no. The INFO half already stops on that pair of
    // flags and the answer to a SEND has to stop with it.
    void test_nothingIsAnsweredOncePlayerTurnsTheProtocolOff()
    {
        enableNewEnviron();
        requestSend({});
        QCOMPARE(newEnvironReplies().size(), 1);

        mpHost->mEnableNEWENVIRON = false;
        QVERIFY2(mpHost->mTelnet.isNewEnvironEnabled(), "the option renegotiated itself, so this is no longer the mid-session case");

        mpServer->forgetReceived();
        requestSend({});
        QVERIFY2(newEnvironReplies().isEmpty(), "a bare SEND was answered after the player turned NEW-ENVIRON off");

        mpServer->forgetReceived();
        requestSend(named(NEW_ENVIRON_USERVAR, "CHARSET"));
        QVERIFY2(newEnvironReplies().isEmpty(), "a named SEND was answered after the player turned NEW-ENVIRON off");

        mpServer->forgetReceived();
        mpHost->mAdvertiseScreenReader = true;
        mpHost->mTelnet.sendInfoNewEnvironValue(qsl("SCREEN_READER"));
        QVERIFY2(newEnvironReplies().isEmpty(), "an INFO went out after the player turned NEW-ENVIRON off");

        // MNES rides on the same telnet option through the same request handler,
        // so it falls silent on the same preference.
        mpServer->forgetReceived();
        mpHost->mEnableMNES = true;
        requestSend(named(NEW_ENVIRON_VAR, "CLIENT_NAME"));
        QVERIFY2(newEnvironReplies().isEmpty(), "MNES answered a SEND after the player turned NEW-ENVIRON off");

        // The control: the same request over the same connection is answered once
        // the preference is back, so none of the silence above is a capture that
        // quietly died.
        mpServer->forgetReceived();
        mpHost->mEnableNEWENVIRON = true;
        requestSend(named(NEW_ENVIRON_VAR, "CLIENT_NAME"));
        QCOMPARE(newEnvironReplies().size(), 1);
    }

    // A preference the game has already been told about is worth an INFO when it
    // changes, carrying the new value under the same type the original answer
    // used - anything else and the game files the update under a second name.
    void test_infoUpdateCarriesTheNewValue()
    {
        enableNewEnviron();
        requestSend({});
        QCOMPARE(newEnvironReplies().size(), 1);

        mpServer->forgetReceived();
        mpHost->mAdvertiseScreenReader = true;
        mpHost->mTelnet.sendInfoNewEnvironValue(qsl("SCREEN_READER"));

        QString problem;
        const QList<EnvironVariable> updates = soleReplyVariables(NEW_ENVIRON_INFO, problem);
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        QCOMPARE(updates.size(), 1);
        const EnvironVariable updated = updates.first();
        QCOMPARE(updated.type, NEW_ENVIRON_USERVAR);
        QCOMPARE(updated.name, QByteArray("SCREEN_READER"));
        QCOMPARE(updated.value, QByteArray("1"));
    }

    // Telling the game is the setter's job, not each caller's: the preferences
    // dialog, setConfig() from a script and anything added later all inform the
    // game by storing the value, with no send of their own.
    void test_theScreenReaderSetterInformsTheGameOnItsOwn()
    {
        enableNewEnviron();
        requestSend({});
        QCOMPARE(newEnvironReplies().size(), 1);

        mpServer->forgetReceived();
        mpHost->setAdvertiseScreenReader(true);

        QString problem;
        EnvironVariable screenReader = infoVariableNamed("SCREEN_READER", problem);
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        QCOMPARE(screenReader.value, QByteArray("1"));

        // Written the value it already holds, the setter has nothing to report,
        // so the game is not handed an update that says nothing changed.
        mpServer->forgetReceived();
        mpHost->setAdvertiseScreenReader(true);
        QVERIFY2(newEnvironReplies().isEmpty(), "an INFO went out for a value the setting already held");

        mpServer->forgetReceived();
        mpHost->setAdvertiseScreenReader(false);
        screenReader = infoVariableNamed("SCREEN_READER", problem);
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        QCOMPARE(screenReader.value, QByteArray("0"));
    }

    // An INFO is only owed to a game that asked for the variable in the first
    // place: one it never requested arrives as a name it has no idea what to do
    // with. The reconnect is what makes that testable, since the record of what
    // has been asked for is only cleared by a fresh connection.
    void test_noInfoIsSentForAVariableTheGameNeverAskedFor()
    {
        reconnect();
        enableNewEnviron();
        requestSend(named(NEW_ENVIRON_USERVAR, "CHARSET"));
        QCOMPARE(newEnvironReplies().size(), 1);

        // In the advertised set, and its value has changed, but this game has
        // only ever asked about CHARSET.
        mpServer->forgetReceived();
        mpHost->mAdvertiseScreenReader = true;
        mpHost->mTelnet.sendInfoNewEnvironValue(qsl("SCREEN_READER"));
        QVERIFY2(newEnvironReplies().isEmpty(), "an INFO went out for a variable the game never asked for");

        // The control: the one variable it did ask about is still updated.
        mpServer->forgetReceived();
        mpHost->mTelnet.sendInfoNewEnvironValue(qsl("CHARSET"));
        QString problem;
        const QList<EnvironVariable> updates = soleReplyVariables(NEW_ENVIRON_INFO, problem);
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        QCOMPARE(updates.size(), 1);
        QCOMPARE(updates.first().name, QByteArray("CHARSET"));
    }

    // The hyperlink capabilities change together, so they are announced together
    // - one subnegotiation the game sees as a single consistent state, not a run
    // of partial ones.
    void test_hyperlinkCapabilitiesAreAnnouncedInOneUpdate()
    {
        enableNewEnviron();
        requestSend({});
        QCOMPARE(newEnvironReplies().size(), 1);

        mpServer->forgetReceived();
        mpHost->mEnableOSC8Hyperlinks = false;
        mpHost->mTelnet.sendInfoNewEnvironOSCHyperlinks();

        const QList<Subnegotiation> replies = newEnvironReplies();
        QCOMPARE(replies.size(), 1);
        QCOMPARE(replies.first().payload.at(0), NEW_ENVIRON_INFO);

        const QList<EnvironVariable> variables = variablesIn(replies.first().payload.mid(1));
        QCOMPARE(variables.size(), advertisedHyperlinkVariables());
        QVERIFY2(advertisedHyperlinkVariables() > 10, "too few hyperlink capabilities are advertised for the comparison above to prove anything");
        for (const EnvironVariable& variable : variables) {
            QVERIFY2(variable.name.startsWith("OSC_HYPERLINKS"), qPrintable(qsl("%1 rode along with the hyperlink update").arg(QString::fromLatin1(variable.name))));
            QCOMPARE(variable.value, QByteArray("0"));
        }
    }

    void test_aScriptTurningHyperlinksOffTellsTheGameOnce()
    {
        enableNewEnviron();
        requestSend({});
        QCOMPARE(newEnvironReplies().size(), 1);

        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("setConfig('enableOSC8Hyperlinks', false)")));
        QVERIFY(!mpHost->mEnableOSC8Hyperlinks);
        QString problem;
        const EnvironVariable sent = infoVariableNamed("OSC_HYPERLINKS", problem);
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        QCOMPARE(sent.value, QByteArray("0"));

        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("setConfig('enableOSC8Hyperlinks', false)")));
        QVERIFY2(newEnvironReplies().isEmpty(), "setting the preference to what it already was sent the game an update");
    }

    void test_restoringTheServerEncodingItAlreadyHasTellsTheGameNothing_data()
    {
        QTest::addColumn<QByteArray>("encoding");
        QTest::newRow("ASCII") << QByteArray("ASCII");
        QTest::newRow("UTF-8") << QByteArray("UTF-8");
    }

    void test_restoringTheServerEncodingItAlreadyHasTellsTheGameNothing()
    {
        QFETCH(QByteArray, encoding);
        const QByteArray original = mpHost->mTelnet.getEncoding();
        // Drained so the update the restore sends cannot land in the next test's capture
        auto restore = qScopeGuard([this, original] {
            mpHost->mTelnet.setEncoding(original, false);
            sentBytes();
        });
        enableNewEnviron();
        QVERIFY(mpHost->mTelnet.setEncoding(encoding, false).first);
        requestSend({});
        QVERIFY(!newEnvironReplies().isEmpty());

        QVERIFY(mpHost->getLuaInterpreter()->compileAndExecuteScript(qsl("setConfig('serverEncoding', getConfig('serverEncoding'))")));
        QVERIFY2(newEnvironReplies().isEmpty(), "restoring the encoding the profile already had sent the game an update");
    }

    // A server must see these before it sends the scheme, even in a menu, where an older client types it at the game
    void test_gmcpAndLocalLinksAreAdvertisedWithTheOtherHyperlinkFeatures_data()
    {
        QTest::addColumn<QString>("variable");
        QTest::newRow("gmcp") << qsl("OSC_HYPERLINKS_GMCP");
        QTest::newRow("local") << qsl("OSC_HYPERLINKS_LOCAL");
    }

    void test_gmcpAndLocalLinksAreAdvertisedWithTheOtherHyperlinkFeatures()
    {
        QFETCH(QString, variable);
        QCOMPARE(mpHost->mTelnet.getNewEnvironDataMap().value(variable).second, qsl("1"));
        mpHost->mEnableOSC8Hyperlinks = false;
        QCOMPARE(mpHost->mTelnet.getNewEnvironDataMap().value(variable).second, qsl("0"));
    }

    // MNES narrows the advertised set to five names and moves them into the
    // well-known namespace.
    void test_mnesAnswersItsFiveVariablesAsWellKnownOnes()
    {
        mpHost->mEnableMNES = true;
        enableNewEnviron();
        requestSend({});

        const QList<Subnegotiation> replies = newEnvironReplies();
        QCOMPARE(replies.size(), 1);
        QCOMPARE(replies.first().payload.at(0), NEW_ENVIRON_IS);

        const QList<EnvironVariable> variables = variablesIn(replies.first().payload.mid(1));
        QCOMPARE(variables.size(), 5);
        QStringList names;
        for (const EnvironVariable& variable : variables) {
            QCOMPARE(variable.type, NEW_ENVIRON_VAR);
            names << QString::fromLatin1(variable.name);
        }
        names.sort();
        QCOMPARE(names, QStringList({qsl("CHARSET"), qsl("CLIENT_NAME"), qsl("CLIENT_VERSION"), qsl("MTTS"), qsl("TERMINAL_TYPE")}));
    }

    // Under MNES a name outside that set is not Mudlet's to answer at all, while
    // one inside it that Mudlet does not maintain comes back undefined. RFC 1572
    // spells the two apart: a name with no VAL after it is undefined, while a VAL
    // with nothing after it says the variable exists and is merely empty.
    // IPADDRESS reaches the second path by being in the MNES name list and absent
    // from the data map.
    void test_mnesAnswersOnlyMnesNames()
    {
        mpHost->mEnableMNES = true;
        enableNewEnviron();

        requestSend(named(NEW_ENVIRON_VAR, "ANSI"));
        QVERIFY2(newEnvironReplies().isEmpty(), "MNES answered a variable that is not part of MNES");

        mpServer->forgetReceived();
        requestSend(named(NEW_ENVIRON_VAR, "IPADDRESS"));
        QString addressProblem;
        const QList<EnvironVariable> addressReply = soleReplyVariables(NEW_ENVIRON_IS, addressProblem);
        QVERIFY2(addressProblem.isEmpty(), qPrintable(addressProblem));
        QCOMPARE(addressReply.size(), 1);
        const EnvironVariable address = addressReply.first();
        QCOMPARE(address.name, QByteArray("IPADDRESS"));
        QVERIFY2(!address.hasValue, "IPADDRESS came back with a VAL, which tells the game Mudlet maintains the variable and it happens to be empty");
        QVERIFY2(address.value.isEmpty(), "Mudlet supplied an IP address, which it deliberately does not do");

        mpServer->forgetReceived();
        requestSend(named(NEW_ENVIRON_VAR, "CLIENT_NAME"));
        QString clientNameProblem;
        const QList<EnvironVariable> clientNameReply = soleReplyVariables(NEW_ENVIRON_IS, clientNameProblem);
        QVERIFY2(clientNameProblem.isEmpty(), qPrintable(clientNameProblem));
        QCOMPARE(clientNameReply.size(), 1);
        const EnvironVariable clientName = clientNameReply.first();
        QCOMPARE(clientName.name, QByteArray("CLIENT_NAME"));
        QCOMPARE(clientName.value, QByteArray("MUDLET"));
    }

    // MNES has its own request parser, with the same flush-on-the-next-name shape
    // and the same hole if only one name is ever asked for.
    void test_severalMnesNamesInOneRequestAreAllAnswered()
    {
        mpHost->mEnableMNES = true;
        enableNewEnviron();
        requestSend(named(NEW_ENVIRON_VAR, "CLIENT_NAME") + named(NEW_ENVIRON_VAR, "CHARSET") + named(NEW_ENVIRON_VAR, "TERMINAL_TYPE"));

        // MNES answers a name at a time rather than gathering them into one IS.
        const QList<Subnegotiation> replies = newEnvironReplies();
        QCOMPARE(replies.size(), 3);

        QList<EnvironVariable> answered;
        for (const Subnegotiation& reply : replies) {
            QCOMPARE(reply.payload.at(0), NEW_ENVIRON_IS);
            answered.append(variablesIn(reply.payload.mid(1)));
        }
        QCOMPARE(answered.size(), 3);
        QCOMPARE(variableNamed(answered, "CLIENT_NAME").value, QByteArray("MUDLET"));
        QCOMPARE(variableNamed(answered, "CHARSET").value, QByteArray("UTF-8"));
        QCOMPARE(variableNamed(answered, "TERMINAL_TYPE").value, QByteArray("ANSI-TRUECOLOR"));
    }

    // The MTTS bitvector is how a game learns MNES is on offer before it asks
    // for anything, so the bit has to follow the preference.
    void test_mnesIsAdvertisedInTheMttsBitvector()
    {
        QVERIFY2(!(mpHost->mTelnet.getNewEnvironDataMap().value(qsl("MTTS")).second.toInt() & MTTS_STD_MNES), "MNES was advertised in MTTS while it was turned off");

        mpHost->mEnableMNES = true;
        QVERIFY2(mpHost->mTelnet.getNewEnvironDataMap().value(qsl("MTTS")).second.toInt() & MTTS_STD_MNES, "MNES was not advertised in MTTS while it was turned on");

        // MNES rides on NEW_ENVIRON, so it cannot be advertised without it.
        mpHost->mEnableNEWENVIRON = false;
        QVERIFY2(!(mpHost->mTelnet.getNewEnvironDataMap().value(qsl("MTTS")).second.toInt() & MTTS_STD_MNES), "MNES was advertised in MTTS with NEW_ENVIRON turned off");
    }

    // A game sends Markdown only to a client that says it renders it
    void test_markdownIsAdvertisedByThePreference()
    {
        QCOMPARE(mpHost->mTelnet.getNewEnvironDataMap().value(qsl("MARKDOWN")).second, qsl("1"));
        mpHost->mEnableMarkdown = false;
        QCOMPARE(mpHost->mTelnet.getNewEnvironDataMap().value(qsl("MARKDOWN")).second, qsl("0"));
        mpHost->mEnableMNES = true;
        QVERIFY2(!mpHost->mTelnet.getNewEnvironDataMap().contains(qsl("MARKDOWN")), "MARKDOWN was offered under MNES, which allows only its own variables");
    }

    void test_aMarkdownChangeIsAnnouncedOnItsOwn()
    {
        enableNewEnviron();
        requestSend({});
        QCOMPARE(newEnvironReplies().size(), 1);

        mpServer->forgetReceived();
        mpHost->setEnableMarkdown(false);

        QString problem;
        const QList<EnvironVariable> updates = soleReplyVariables(NEW_ENVIRON_INFO, problem);
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        QCOMPARE(updates.size(), 1);
        QCOMPARE(updates.first().type, NEW_ENVIRON_USERVAR);
        QCOMPARE(updates.first().name, QByteArray("MARKDOWN"));
        QCOMPARE(updates.first().value, QByteArray("0"));
    }

    // The packages a GMCP message such as Core.Supports.Set names, read as JSON, or nothing when none was sent
    static std::optional<QStringList> gmcpPackages(const QList<Subnegotiation>& sent, const QByteArray& message)
    {
        for (const Subnegotiation& subnegotiation : sent) {
            if (!subnegotiation.payload.startsWith(message + ' ')) {
                continue;
            }
            const QJsonDocument document = QJsonDocument::fromJson(subnegotiation.payload.mid(message.size() + 1));
            if (!document.isArray()) {
                return std::nullopt;
            }
            QStringList packages;
            for (const QJsonValue& package : document.array()) {
                if (!package.isString()) {
                    return std::nullopt;
                }
                packages.append(package.toString());
            }
            return packages;
        }
        return std::nullopt;
    }

    QList<Subnegotiation> sentGmcp() { return subnegotiationsFor(sentBytes(), static_cast<unsigned char>(OPT_GMCP)); }

    // The GMCP half of the same capability, for a game that reads Core.Supports instead
    void test_gmcpSupportsListMarkdownWhileItIsOn()
    {
        announce(TN_WILL, OPT_GMCP);
        const std::optional<QStringList> supported = gmcpPackages(sentGmcp(), "Core.Supports.Set");
        QVERIFY2(supported, "no Core.Supports.Set was sent");
        QVERIFY2(supported->contains(qsl("Client.Markdown 1")), qPrintable(qsl("Core.Supports.Set left Markdown out: %1").arg(supported->join(qsl(", ")))));

        mpHost->setEnableMarkdown(false);
        QCOMPARE(gmcpPackages(sentGmcp(), "Core.Supports.Remove"), std::optional<QStringList>(QStringList{qsl("Client.Markdown")}));

        mpHost->setEnableMarkdown(true);
        QCOMPARE(gmcpPackages(sentGmcp(), "Core.Supports.Add"), std::optional<QStringList>(QStringList{qsl("Client.Markdown 1")}));
    }

    void test_gmcpSupportsLeaveMarkdownOutWhileItIsOff()
    {
        reconnect();
        mpHost->mEnableMarkdown = false;
        announce(TN_WILL, OPT_GMCP);
        const std::optional<QStringList> supported = gmcpPackages(sentGmcp(), "Core.Supports.Set");
        QVERIFY2(supported, "no Core.Supports.Set was sent");
        QVERIFY2(supported->filter(QRegularExpression(qsl("^Client\\.Markdown( |$)"))).isEmpty(),
                 qPrintable(qsl("Core.Supports.Set offered Markdown with it turned off: %1").arg(supported->join(qsl(", ")))));
    }

    TBuffer& mainBuffer() { return mpHost->mainConsoleModelOrNull()->buffer; }
    // The last line committed, as the one after it is the line still to come
    int lastCommittedLine() { return static_cast<int>(mainBuffer().lineBuffer.size()) - 2; }

    void test_markdownSequencesAreIgnoredWhileThePreferenceIsOff()
    {
        mpHost->mEnableMarkdown = false;
        feed("\x1b]67;1\x1b\\# SpecIgnoredHeading\n\x1b]67;0\x1b\\");
        QCOMPARE(mainBuffer().lineBuffer.at(lastCommittedLine()), qsl("# SpecIgnoredHeading"));
        QVERIFY2(!mainBuffer().markdownBlock(lastCommittedLine()), "a line was read as Markdown with the preference off");
    }

    // Turned back on, it waits for the game to turn Markdown on again rather than resuming the old message
    void test_turningThePreferenceOffEndsMarkdownUntilTheGameTurnsItOnAgain()
    {
        feed("\x1b]67;1\x1b\\SpecMarkdownOn\n");
        QVERIFY2(mainBuffer().markdownBlock(lastCommittedLine()), "the line after an on sequence was not Markdown");
        mpHost->mEnableMarkdown = false;
        feed("# SpecWhileOff\n");
        QCOMPARE(mainBuffer().lineBuffer.at(lastCommittedLine()), qsl("# SpecWhileOff"));
        QVERIFY(!mainBuffer().markdownBlock(lastCommittedLine()));
        mpHost->mEnableMarkdown = true;
        feed("# SpecBackOn\n");
        QVERIFY2(!mainBuffer().markdownBlock(lastCommittedLine()), "Markdown came back on with no on sequence");
        feed("\x1b]67;1\x1b\\SpecOnAgain\n\x1b]67;0\x1b\\");
        QVERIFY(mainBuffer().markdownBlock(lastCommittedLine()));
    }

    // What was held is committed as it stands, and what follows is ordinary text
    void test_turningThePreferenceOffMidTableCommitsTheHeldRows()
    {
        feed("\x1b]67;1\x1b\\| SpecHeldHead |\n|---|\n| SpecHeldRow |\n");
        mpHost->setEnableMarkdown(false);
        const TMarkdownBlock* pRow = mainBuffer().markdownBlock(lastCommittedLine());
        QVERIFY2(pRow && pRow->kind == TMarkdownBlock::Kind::TableRow, "turning the preference off did not commit the held row");
        QVERIFY(mainBuffer().lineBuffer.at(lastCommittedLine()).startsWith(qsl("SpecHeldRow")));
        feed("SpecAfterTable\n");
        QCOMPARE(mainBuffer().lineBuffer.at(lastCommittedLine()), qsl("SpecAfterTable"));
        QVERIFY(!mainBuffer().markdownBlock(lastCommittedLine()));
    }

    void test_turningThePreferenceBackOnDoesNotResumeTheOldMessage()
    {
        feed("\x1b]67;1\x1b\\```\n");
        mpHost->setEnableMarkdown(false);
        mpHost->setEnableMarkdown(true);
        feed("SpecAfterReenabling\n");
        QCOMPARE(mainBuffer().lineBuffer.at(lastCommittedLine()), qsl("SpecAfterReenabling"));
        QVERIFY2(!mainBuffer().markdownBlock(lastCommittedLine()), "the code block from before the preference was turned off carried on");
    }

    // Deleting the first row of a wrapped paragraph hands its tag on, with offsets in the text that is left
    void test_aTagHandedToASurvivingRowKeepsItsOffsets()
    {
        TConsoleModel* pModel = mpHost->mainConsoleModelOrNull();
        pModel->setWrapAt(30);
        const auto restoreWrap = qScopeGuard([this, pModel] {
            pModel->setWrapAt(mpHost->mWrapAt);
        });
        feed("\x1b]67;1\x1b\\SpecRebase one two three four five six seven eight nine ten [the link](send:x) end\n\x1b]67;0\x1b\\");
        int head = lastCommittedLine();
        while (head > 0 && mainBuffer().markdownBuffer.at(head) == 0 && mainBuffer().wrapsFromPreviousLine(head)) {
            --head;
        }
        QVERIFY2(head < lastCommittedLine(), "the paragraph was not wrapped, so this proves nothing");
        QVERIFY(mainBuffer().deleteLines(head, head));
        const TMarkdownBlock* pBlock = mainBuffer().markdownBlock(head);
        QVERIFY2(pBlock, "the paragraph's remaining rows lost its tag");
        QCOMPARE(pBlock->links.size(), 1);
        const QString text = mainBuffer().markdownParagraphText(head);
        QCOMPARE(text.mid(pBlock->links.first().start, pBlock->links.first().length), qsl("the link"));
    }

    // A screen reader hears a row with its column names, and the lines that only draw the table not at all
    void test_aTableRowIsSpokenWithItsColumnNames()
    {
        feed("\x1b]67;1\x1b\\| Item | Qty |\n|---|---|\n| sword | 1 |\n\x1b]67;0\x1b\\");
        feed("SpecAfterSpokenTable\n");
        const int row = lastCommittedLine() - 1;
        QCOMPARE(mainBuffer().spokenLine(row), qsl("Item: sword, Qty: 1"));
        QCOMPARE(mainBuffer().spokenLine(row - 1), QString());
        QCOMPARE(mainBuffer().spokenLine(row - 2), QString());
        QCOMPARE(mainBuffer().spokenLine(row + 1), qsl("SpecAfterSpokenTable"));
    }

    // Text a script silenced is left out of a table row as out of any line, and a cell silenced whole with its name
    void test_aTableRowLeavesOutWhatWasSilenced()
    {
        feed("\x1b]67;1\x1b\\| Item | Qty | Note |\n|---|---|---|\n| sword | 1 | rusty blade |\n\x1b]67;0\x1b\\");
        feed("SpecAfterSilencedTable\n");
        const int row = lastCommittedLine() - 1;
        QCOMPARE(mainBuffer().spokenLine(row), qsl("Item: sword, Qty: 1, Note: rusty blade"));
        mainBuffer().silenceText(row, qsl("rusty "));
        QCOMPARE(mainBuffer().spokenLine(row), qsl("Item: sword, Qty: 1, Note: blade"));
        mainBuffer().silenceText(row, qsl("sword"));
        QCOMPARE(mainBuffer().spokenLine(row), qsl("Qty: 1, Note: blade"));
        QVERIFY(mainBuffer().silenceLine(row + 1));
        QCOMPARE(mainBuffer().spokenLine(row + 1), QString());
    }

    // A column name a script silenced on the header is left out of every row, and the cell is heard on its own
    void test_aTableRowLeavesOutAColumnNameSilencedOnTheHeader()
    {
        feed("\x1b]67;1\x1b\\| Item | Qty | Note |\n|---|---|---|\n| sword | 1 | rusty blade |\n\x1b]67;0\x1b\\");
        feed("SpecAfterSilencedHeader\n");
        const int row = lastCommittedLine() - 1;
        mainBuffer().silenceText(row - 2, qsl("Qty"));
        QCOMPARE(mainBuffer().spokenLine(row), qsl("Item: sword, 1, Note: rusty blade"));
    }

    // However far a row is from its header, it is heard with the column names
    void test_aTableRowFarBelowItsHeaderKeepsItsColumnNames()
    {
        const int savedLimit = mainBuffer().mLinesLimit;
        mainBuffer().mLinesLimit = 20000;
        const auto restore = qScopeGuard([this, savedLimit] {
            mainBuffer().mLinesLimit = savedLimit;
        });
        QByteArray table = "\x1b]67;1\x1b\\| Item | Qty |\n|---|---|\n";
        for (int i = 0; i <= 2000; ++i) {
            table += QByteArray("| x") + QByteArray::number(i) + " | 1 |\n";
        }
        feed(table + "\x1b]67;0\x1b\\");
        feed("SpecAfterLongTable\n");
        const int row = lastCommittedLine() - 1;
        QVERIFY2(mainBuffer().lineBuffer.at(row).contains(qsl("x2000")), "the last row is not where the test expects it");
        QCOMPARE(mainBuffer().spokenLine(row), qsl("Item: x2000, Qty: 1"));
    }

    // Trimming the first row of a wrapped paragraph off the top hands its tag to the rows left
    void test_trimmingTheTopOffAWrappedParagraphKeepsItsTag()
    {
        TConsoleModel* pModel = mpHost->mainConsoleModelOrNull();
        const int savedLimit = mainBuffer().mLinesLimit;
        const int savedBatch = mainBuffer().mBatchDeleteSize;
        pModel->setWrapAt(30);
        const auto restore = qScopeGuard([this, pModel, savedLimit, savedBatch] {
            pModel->setWrapAt(mpHost->mWrapAt);
            mainBuffer().mLinesLimit = savedLimit;
            mainBuffer().mBatchDeleteSize = savedBatch;
        });
        feed("\x1b]67;1\x1b\\SpecTrim one two three four five six seven eight nine ten [the link](send:x) end\n\x1b]67;0\x1b\\");
        int head = lastCommittedLine();
        while (head > 0 && mainBuffer().markdownBuffer.at(head) == 0 && mainBuffer().wrapsFromPreviousLine(head)) {
            --head;
        }
        QVERIFY2(head < lastCommittedLine(), "the paragraph was not wrapped, so this proves nothing");
        // Trims every row above the paragraph's second at the next line committed
        mainBuffer().mBatchDeleteSize = head + 1;
        mainBuffer().mLinesLimit = static_cast<int>(mainBuffer().lineBuffer.size());
        feed("SpecTrimmer\n");
        QVERIFY2(!mainBuffer().lineBuffer.at(0).startsWith(qsl("SpecTrim one")), "the trim did not take the paragraph's first row");
        const TMarkdownBlock* pBlock = mainBuffer().markdownBlock(0);
        QVERIFY2(pBlock, "the rows left of the paragraph lost its tag");
        QCOMPARE(pBlock->links.size(), 1);
        QCOMPARE(mainBuffer().markdownParagraphText(0).mid(pBlock->links.first().start, pBlock->links.first().length), qsl("the link"));
    }

    // A link left open on a Markdown line carries on, but not into the next connection
    void test_aLinkLeftOpenInMarkdownEndsWithItsConnection()
    {
        feed("\x1b]67;1\x1b\\\x1b]8;;send:look\x1b\\SpecOpenLink\n");
        QVERIFY2(mainBuffer().getLinkIndexAt(lastCommittedLine(), 0) > 0, "the link was not made");
        reconnect();
        feed("SpecNextConnection\n");
        QCOMPARE(mainBuffer().getLinkIndexAt(lastCommittedLine(), 0), 0);
    }

    // A screen reader hears a wrapped table row once, at its first row
    void test_aWrappedTableRowIsSpokenOnce()
    {
        TConsoleModel* pModel = mpHost->mainConsoleModelOrNull();
        pModel->setWrapAt(20);
        const auto restoreWrap = qScopeGuard([this, pModel] {
            pModel->setWrapAt(mpHost->mWrapAt);
        });
        feed("\x1b]67;1\x1b\\| Item | Note |\n|---|---|\n| sword | a long note that wraps |\n\x1b]67;0\x1b\\");
        feed("SpecEnd\n");
        int row = lastCommittedLine() - 1;
        QVERIFY2(mainBuffer().wrapsFromPreviousLine(row), "the row did not wrap, so this proves nothing");
        QCOMPARE(mainBuffer().spokenLine(row), QString());
        while (mainBuffer().wrapsFromPreviousLine(row)) {
            --row;
        }
        QCOMPARE(mainBuffer().spokenLine(row), qsl("Item: sword, Note: a long note that wraps"));
    }

    // A row a script edited keeps no tag, and the rows below it still find their table's header
    void test_aRowBelowAnEditedOneIsStillSpokenWithItsColumnNames()
    {
        feed("\x1b]67;1\x1b\\| Item | Qty |\n|---|---|\n| sword | 1 |\n| bow | 2 |\n\x1b]67;0\x1b\\");
        feed("SpecAfterEditedTable\n");
        const int bow = lastCommittedLine() - 1;
        QPoint from(0, bow - 1);
        QPoint to(1, bow - 1);
        TChar format = mainBuffer().buffer.at(bow - 1).at(0);
        QVERIFY(mainBuffer().replaceInLine(from, to, qsl("S"), format));
        QVERIFY2(!mainBuffer().markdownBlock(bow - 1), "the edited row kept its tag");
        QCOMPARE(mainBuffer().spokenLine(bow), qsl("Item: bow, Qty: 2"));
    }

    void test_markdownRowHeadersAreSpokenFirstAndAlone()
    {
        feed("\x1b]67;1;rowheaders=1\x1b\\| Item | Qty | Price |\n|---|---|---|\n| rusty sword | 1 | 12 |\n\x1b]67;0\x1b\\");
        feed("SpecAfterRowHeaders\n");
        QCOMPARE(mainBuffer().spokenLine(lastCommittedLine() - 1), qsl("rusty sword, Qty: 1, Price: 12"));
    }

    void test_markdownTableWithNoHeaderIsSpokenWithoutLabels()
    {
        feed("\x1b]67;1\x1b\\| | |\n|:--|--:|\n| Strength | 18 |\n\x1b]67;0\x1b\\");
        feed("SpecAfterNoHeader\n");
        const int row = lastCommittedLine() - 1;
        QCOMPARE(mainBuffer().spokenLine(row), qsl("Strength, 18"));
        QCOMPARE(mainBuffer().spokenLine(row - 2), QString());
    }

    void test_markdownColumnWithNoHeaderTextIsSpokenAlone()
    {
        feed("\x1b]67;1\x1b\\| Item | |\n|---|---|\n| sword | rusty |\n\x1b]67;0\x1b\\");
        feed("SpecAfterHalfHeader\n");
        QCOMPARE(mainBuffer().spokenLine(lastCommittedLine() - 1), qsl("Item: sword, rusty"));
    }

    void test_markdownEmptyUnlabelledCellIsNotSpoken()
    {
        feed("\x1b]67;1;rowheaders=1\x1b\\| Item | Qty |\n|---|---|\n| | 3 |\n\x1b]67;0\x1b\\");
        feed("SpecAfterEmptyRowHeader\n");
        QCOMPARE(mainBuffer().spokenLine(lastCommittedLine() - 1), qsl("Qty: 3"));
    }

    // A deletion from one wrapped paragraph's middle into another's keeps the second's tag on the rows it leaves
    void test_aDeletionAcrossTwoParagraphsKeepsTheSecondsTag()
    {
        TConsoleModel* pModel = mpHost->mainConsoleModelOrNull();
        pModel->setWrapAt(20);
        const auto restoreWrap = qScopeGuard([this, pModel] {
            pModel->setWrapAt(mpHost->mWrapAt);
        });
        feed("\x1b]67;1\x1b\\SpecParaA one two three four five six\nSpecParaB one two three four [the link](send:x) five\n\x1b]67;0\x1b\\");
        int headB = lastCommittedLine();
        while (mainBuffer().markdownBuffer.at(headB) == 0 && mainBuffer().wrapsFromPreviousLine(headB)) {
            --headB;
        }
        int headA = headB - 1;
        while (mainBuffer().markdownBuffer.at(headA) == 0 && mainBuffer().wrapsFromPreviousLine(headA)) {
            --headA;
        }
        QVERIFY2(headB - headA > 1 && lastCommittedLine() > headB, "the paragraphs did not wrap, so this proves nothing");
        QVERIFY(mainBuffer().deleteLines(headA + 1, headB));
        QVERIFY2(mainBuffer().markdownBlock(headA), "the first paragraph lost its tag");
        const TMarkdownBlock* pBlock = mainBuffer().markdownBlock(headA + 1);
        QVERIFY2(pBlock && pBlock->links.size() == 1, "the second paragraph's rows lost its tag");
        QCOMPARE(mainBuffer().markdownParagraphText(headA + 1).mid(pBlock->links.first().start, pBlock->links.first().length), qsl("the link"));
    }

    // A game sending on sequences part way through one line makes messages no line belongs to, which keep nothing
    void test_onSequencesPartWayThroughALineLeaveNoRecords()
    {
        QByteArray burst("\x1b]67;1\x1b\\SpecBurst");
        for (int index = 0; index < 50; ++index) {
            burst.append("\x1b]67;1;mark=ok\x07");
        }
        burst.append("\n\x1b]67;0\x1b\\");
        // Earlier tests' messages with ids are kept, so only what this burst adds is counted
        const int before = mainBuffer().markdown() ? mainBuffer().markdown()->mMessages.recordCount() : 0;
        feed(burst);
        const int added = mainBuffer().markdown()->mMessages.recordCount() - before;
        QVERIFY2(added <= 2, qPrintable(qsl("%1 records were kept").arg(added)));
    }

    // Trimming hands a wrapped paragraph's tag to its next row with offsets that count from that row's own text, past
    // the hanging indent wrapping put in front of it
    void test_trimmingAParagraphWithAHangingIndentKeepsItsOffsets()
    {
        TConsoleModel* pModel = mpHost->mainConsoleModelOrNull();
        const int savedLimit = mainBuffer().mLinesLimit;
        const int savedBatch = mainBuffer().mBatchDeleteSize;
        pModel->setWrapAt(30);
        pModel->setHangingIndentCount(2);
        const auto restore = qScopeGuard([this, pModel, savedLimit, savedBatch] {
            pModel->setWrapAt(mpHost->mWrapAt);
            pModel->setHangingIndentCount(mpHost->mWrapHangingIndentCount);
            mainBuffer().mLinesLimit = savedLimit;
            mainBuffer().mBatchDeleteSize = savedBatch;
        });
        feed("\x1b]67;1\x1b\\SpecHang one two three four five six seven eight nine ten [the link](send:x) end\n\x1b]67;0\x1b\\");
        int head = lastCommittedLine();
        while (head > 0 && mainBuffer().markdownBuffer.at(head) == 0 && mainBuffer().wrapsFromPreviousLine(head)) {
            --head;
        }
        QVERIFY2(head < lastCommittedLine() && mainBuffer().wrapIndentWidth(head + 1) > 0, "the paragraph did not wrap with an indent, so this proves nothing");
        mainBuffer().mBatchDeleteSize = head + 1;
        mainBuffer().mLinesLimit = static_cast<int>(mainBuffer().lineBuffer.size());
        feed("SpecTrimmer\n");
        const TMarkdownBlock* pBlock = mainBuffer().markdownBlock(0);
        QVERIFY2(pBlock && pBlock->links.size() == 1, "the rows left of the paragraph lost its tag");
        QCOMPARE(mainBuffer().markdownParagraphText(0).mid(pBlock->links.first().start, pBlock->links.first().length), qsl("the link"));
    }

    // The game's last text ends its message when the connection closes, so it is shown before anything else happens
    void test_aClosedConnectionShowsWhatMarkdownHeld()
    {
        feed("\x1b]67;1\x1b\\| SpecFarewell |\n");
        // Looked at as the disconnection is announced, which is when scripts and the disconnection event act on it
        bool shown = false;
        const auto watch = connect(&mpHost->mTelnet, &cTelnet::signal_disconnected, this, [this, &shown]() {
            shown = mainBuffer().lineBuffer.contains(qsl("| SpecFarewell |"));
        });
        // A failed check returns early, and the connection must not outlive the flag it writes to
        const auto forget = qScopeGuard([watch] {
            disconnect(watch);
        });
        QSignalSpy disconnected(&mpHost->mTelnet, &cTelnet::signal_disconnected);
        mpHost->mTelnet.disconnectIt();
        if (disconnected.isEmpty()) {
            QVERIFY2(disconnected.wait(15s), "the connection did not close");
        }
        disconnect(watch);
        QSignalSpy connected(&mpHost->mTelnet, &cTelnet::signal_connected);
        mpHost->mTelnet.reconnect();
        QVERIFY2(connected.wait(15s), "the profile did not come back after a reconnect");
        mpServer->forgetReceived();
        QVERIFY2(shown, "the row the game sent last was not shown by the time the disconnection was announced");
    }

    void test_aNewConnectionStartsWithMarkdownOffAndForgetsItsIds()
    {
        feed("\x1b]67;1;id=specReconnect:mark=busy\x1b\\SpecBeforeReconnect\n");
        const TMarkdownBlock* pBlock = mainBuffer().markdownBlock(lastCommittedLine());
        QVERIFY2(pBlock, "the line after an on sequence was not Markdown");
        const quint32 message = pBlock->message;
        reconnect();
        feed("SpecAfterReconnect\n");
        QVERIFY2(!mainBuffer().markdownBlock(lastCommittedLine()), "Markdown stayed on across a new connection");
        feed("\x1b]67;2;id=specReconnect:mark=ok\x1b\\");
        QCOMPARE(mainBuffer().markdown()->mMessages.mark(message).name(), qsl("busy"));
    }
};

#include "TelnetNewEnvironTest.moc"
MUDLET_GROUPED_TEST_MAIN(TelnetNewEnvironTest)
