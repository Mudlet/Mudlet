/***************************************************************************
 *   Copyright (C) 2026 by Vadim Peretokin - vadim.peretokin@mudlet.org     *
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

#include "../src/updater/Feed.h"
#include "../src/updater/UpdateDialog.h"

#include <QtTest/QtTest>

#include <QApplication>
#include <QSettings>
#include <QTemporaryDir>

#include <memory>

/*
 * The changelog shown after an upgrade, and from the About menu, is something to
 * read while playing, so it must not block the Mudlet window (#3577). An update
 * offer is a decision the user is asked to make, and stays modal.
 */
class ChangelogDialogModalityTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mSettingsDir;
    std::unique_ptr<QSettings> mpSettings;

private slots:
    void initTestCase()
    {
        QVERIFY(mSettingsDir.isValid());
        mpSettings = std::make_unique<QSettings>(mSettingsDir.filePath(QStringLiteral("updater-test.ini")), QSettings::IniFormat);
    }

    void changelogLeavesTheMainWindowUsable()
    {
        dblsqd::Feed feed;
        dblsqd::UpdateDialog dialog(&feed, dblsqd::UpdateDialog::ManualChangelog, mpSettings.get());

        QCOMPARE(dialog.windowModality(), Qt::NonModal);
        dialog.show();
        QVERIFY2(!QApplication::activeModalWidget(), "an open changelog must not block input to the Mudlet window - see #3577");
    }

    void updateOfferStaysModal()
    {
        dblsqd::Feed feed;
        dblsqd::UpdateDialog dialog(&feed, dblsqd::UpdateDialog::Manual, mpSettings.get());

        QCOMPARE(dialog.windowModality(), Qt::ApplicationModal);
    }
};

QTEST_MAIN(ChangelogDialogModalityTest)
#include "ChangelogDialogModalityTest.moc"
