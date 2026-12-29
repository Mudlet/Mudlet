#ifndef MUDLET_TLABEL_H
#define MUDLET_TLABEL_H

/***************************************************************************
 *   Copyright (C) 2008-2011 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2016 by Ian Adkins - ieadkins@gmail.com                 *
 *   Copyright (C) 2017 by Chris Reid - WackyWormer@hotmail.com            *
 *   Copyright (C) 2020, 2022-2023 by Stephen Lyons - slysven1@pm.me       *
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

#include "TLabelModel.h"
#include "utils.h"

#include <QColor>
#include <QLabel>
#include <QMovie>
#include <QPixmap>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QVideoWidget>
#include <QImage>
#include <QPointF>
#include <optional>


#include <chrono>
#include <memory>

class Host;
class QContextMenuEvent;
class QMouseEvent;
class QSvgRenderer;
class QTimer;
class TMainConsole;
class TTextEdit;

class TLabel : public QLabel
{
    Q_OBJECT

    // Declared first: the references below are initialised from it.
    std::unique_ptr<TLabelModel> mpModel;

public:
    Q_DISABLE_COPY(TLabel)
    explicit TLabel(Host*, const QString&, QWidget* pW = nullptr);
    ~TLabel();

    void setText(const QString& text);
    // A screen reader's or the keyboard's activation, delivered as the left click a mouse would make
    void press();
    // Whether what it shows is an image - a raster, or an SVG with no text over it - which a screen reader
    // is told is a graphic unless the label is a button
    bool showsImage() const;
    // After its image or movie changes, which can make it a graphic, an animation or text
    void imageMayHaveChanged();
    // Whether the player can press it from the keyboard: a button, with the profile's accessibleLabels on
    bool keyboardOperable() const;
    // Whether Tab stops on it with accessibleLabels on: a button, or a label with links to step through
    bool keyboardReachable() const;
    void mousePressEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void leaveEvent(QEvent*) override;
    void enterEvent(TEnterEvent*) override;
    void resizeEvent(QResizeEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    bool focusNextPrevChild(bool next) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void changeEvent(QEvent* event) override;
    bool event(QEvent* event) override;
    QSize sizeHint() const override;
    void contextMenuEvent(QContextMenuEvent*) override;
    void setClickThrough(bool clickthrough);
    void endLinkHover();
    void setBackgroundColor(const QColor& color);
    bool restyle(const QString& sheet);
    void setLinkStyle(const QString& linkColor, const QString& linkVisitedColor, bool underline = true);
    void resetLinkStyle();
    void clearVisitedLinks();
    bool setBackgroundImage(const QString& path);
    void resetBackgroundImage();
    bool setSvgImage(const QString& path);
    void clearSvgImage();
    void setSvgTint(const QColor& color);
    void clearSvgTint();
    void setSvgRotation(double angle);
    void setSvgShear(double shearX, double shearY);
    void resetSvgTransform();
    bool setCanvas(int width, int height);
    bool setCanvasFromImage(const QString& path);
    void clearCanvas();
    bool hasCanvas() const { return !mCanvasImage.isNull(); }
    QSize canvasSize() const { return mCanvasImage.size(); }
    bool blitTile(int destX, int destY, const QImage& tileset, const QRect& srcRect);
    bool setCanvasView(double centerX, double centerY, double zoom = 1.0);
    void resetCanvasView();
    std::optional<QPointF> canvasCoordFromLabelPos(double labelX, double labelY) const;
    bool saveCanvas(const QString& filePath) const;
    TLabelModel& model() { return *mpModel; }

    // References aliasing the model above.
    QPointer<Host>& mpHost;
    QString& mName;
    int& mClickFunction;
    int& mDoubleClickFunction;
    int& mReleaseFunction;
    int& mMoveFunction;
    int& mWheelFunction;
    int& mEnterFunction;
    int& mLeaveFunction;
    QMovie* mpMovie = nullptr;
    QSvgRenderer* mpSvgRenderer = nullptr;
    QColor& mSvgTintColor;
    double& mSvgRotation;
    double& mSvgShearX;
    double& mSvgShearY;
    QVideoWidget* mpVideoWidget = nullptr;
    QString& mLinkColor;
    QString& mLinkVisitedColor;
    bool& mLinkUnderline;
    QSet<QString>& mVisitedLinks;

private:
    QPixmap renderSvgPixmap(const QSize& size) const;
    void refreshSvg();
    void stopMovie();
    // No selection flags: they would take the press the click callback needs. The keyboard flag puts
    // links in reach of Tab and Return via the focus policy QLabel derives from these flags.
    static constexpr Qt::TextInteractionFlags scmLinkInteraction = Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard;

    void accessibilityChanged(TLabelModel::AccessibilityChange change);
    // After QLabel::setText(), which has told a screen reader of the new text already
    void syncTextAnnouncedByQt();
    bool mTextAnnouncedByQt = false;
    // A screen reader's press is the label's, not one of a link that happens to sit under its centre
    bool mScreenReaderPress = false;
    // Whether QLabel has a link to step to past the focused one, or with none focused any link
    bool linkBeyondFocused(bool next) const;
    // Null for a label in a floating user window, which is a window of its own
    TMainConsole* mainWindowConsole() const;
    bool carriesLink() const;
    TTextEdit* consolePaneUnder(const QPoint& globalPosition, bool (*passesOn)(const TLabel&));
    bool forwardRightClickToConsole(QMouseEvent* event);
    bool forwardWheelToConsole(QWheelEvent* event);
    void applyBackgroundColor();
    void showLinkStyledText(const QString& text);
    void reapplyLinkStyle();
    // After every setTextInteractionFlags(), which resets the focus policy
    void updateKeyboardAccess();
    bool announcesTextChanges() const;
    void announceTextChange(const QString& spokenBefore);
    void announce(const QString& spoken);
    void announcePendingText();
    bool readAsName() const;
    // A screen reader queues a polite announcement and cuts an assertive one short, so a gauge redrawn faster than it is
    // read falls behind or is never heard out
    static constexpr std::chrono::milliseconds scmAnnouncementInterval{1000};
    QTimer* mpAnnouncementTimer = nullptr;
    bool mAnnouncementPending = false;
    QString mLastAnnounced;

    QColor& mBackgroundColor;
    QPixmap mSvgPixmapCache;
    QImage mCanvasImage;
    mutable QImage mCanvasOverview;
    bool mCanvasIsStaticImage = false;
    bool mHasCanvasView = false;
    double mCanvasCenterX = 0.0;
    double mCanvasCenterY = 0.0;
    double mCanvasZoom = 1.0;
    // set when the link styling replaces the palette the stylesheet gave the label
    bool mPaletteSetSinceStyled = false;
    // set once a stylesheet has been applied over an earlier one, see restyle()
    bool mRepolished = false;

private slots:
    void slot_linkActivated(const QString& link);

signals:
    void resized();
};

#endif // MUDLET_TLABEL_H
