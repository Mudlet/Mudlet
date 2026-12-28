/***************************************************************************
 *   Copyright (C) 2026 by Mudlet Developers                               *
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

#include "GroupedTest.h"
#include "MudletApp.h"

#include <QFile>
#include <QtTest/QtTest>

// The name becomes the Wayland app_id and X11 _GTK_APPLICATION_ID; by hand, `xprop _GTK_APPLICATION_ID`
// on a Mudlet window under Xvfb reads "mudlet" whatever the executable is called.
class DesktopFileNameTest : public QObject
{
    Q_OBJECT

private:
    static QString readSourceFile(const QString& relativePath)
    {
        QFile file(qsl(MUDLET_SRC_DIR "/../") + relativePath);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            return {};
        }
        return QString::fromUtf8(file.readAll());
    }

    QByteArray mSavedFlatpakId;
    bool mHadFlatpakId = false;

private slots:
    void initTestCase()
    {
        mHadFlatpakId = qEnvironmentVariableIsSet("FLATPAK_ID");
        mSavedFlatpakId = qgetenv("FLATPAK_ID");
    }

    void cleanupTestCase()
    {
        if (mHadFlatpakId) {
            qputenv("FLATPAK_ID", mSavedFlatpakId);
        } else {
            qunsetenv("FLATPAK_ID");
        }
    }

    void namesTheInstalledDesktopFile()
    {
        qunsetenv("FLATPAK_ID");
        const QString name = MudletApp::desktopFileName();
        QCOMPARE(name, qsl("mudlet"));

        const QString entry = readSourceFile(name + qsl(".desktop"));
        QVERIFY2(!entry.isEmpty(), qPrintable(qsl("no %1.desktop at the source root").arg(name)));
        // X11 taskbars that match on WM_CLASS compare its class, the release applicationName, with this
        QVERIFY(entry.split(QLatin1Char('\n')).contains(qsl("StartupWMClass=Mudlet")));
    }

    void namesTheFlatpakRenamedDesktopFile()
    {
        static const QRegularExpression idLine(qsl("^id:\\s*(\\S+)$"), QRegularExpression::MultilineOption);
        const QRegularExpressionMatch match = idLine.match(readSourceFile(qsl("CI/org.mudlet.mudlet.yml")));
        QVERIFY(match.hasMatch());
        const QString flatpakId = match.captured(1);

        qputenv("FLATPAK_ID", flatpakId.toUtf8());
        QCOMPARE(MudletApp::desktopFileName(), flatpakId);
    }
};

MUDLET_GROUPED_TEST_GUILESS_MAIN(DesktopFileNameTest)
#include "DesktopFileNameTest.moc"
