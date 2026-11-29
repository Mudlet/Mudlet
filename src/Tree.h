#ifndef MUDLET_TREE_H
#define MUDLET_TREE_H

/***************************************************************************
 *   Copyright (C) 2008-2012 by Heiko Koehn - KoehnHeiko@googlemail.com    *
 *   Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            *
 *   Copyright (C) 2019, 2022-2023 by Stephen Lyons                        *
 *                                               - slysven@virginmedia.com *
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


#include <QString>

#include <algorithm>
#include <iostream>
#include <list>

#include "utils.h"

template <class T>
class Tree
{
public:
    Tree();
    explicit Tree(T* parent);
    virtual ~Tree();

    T* getParent() const { return mpParent; }
    std::list<Tree<T>*>* getChildrenList() const;
    std::list<T*> getAncestorList() const;
    const T* getRoot() const;
    bool hasChildren() const { return (!mpMyChildrenList->empty()); }
    int getChildCount() const { return mpMyChildrenList->size(); }
    int getID() const { return mID; }
    virtual void setID(const int id) { mID = id; }
    // Enum-based API for clear insertion mode specification
    void addChild(Tree<T>* newChild, TreeItemInsertMode mode, int position = 0);
    // Legacy integer-based position API - delegates to enum-based version
    void addChild(Tree<T>* newChild, int parentPostion = -1, int parentPosition = -1);
    bool popChild(Tree<T>* removeChild);
    void setParent(T* parent);
    void enableFamily();
    void disableFamily();
    bool isActive() const;
    bool activate();
    void deactivate();
    bool setIsActive(bool);
    bool shouldBeActive() const;
    void setShouldBeActive(bool b);
    bool isTemporary() const;
    void setTemporary(bool state);
    // Returns true if all the ancestors of this node are active. If there are no ancestors it also returns true.
    bool ancestorsActive() const;
    // For the editor to show: an emergency stop switches items off without changing what the user switched on
    bool shownActive(bool emergencyStop) const;
    bool ancestorsShownActive(bool emergencyStop) const;
    QString& getError();
    void setError(QString);
    inline bool state() const;
    bool scriptCompiled() const { return mOK_code; }
    /* No longer used - most cases were accessing the member directly
    QString getPackageName() const { return mPackageName; }
    void setPackageName(const QString& n) { mPackageName = n; }
*/
    /* Not used, the member was not either
    void setModuleName(const QString& n) { mModuleName = n; }
    QString getModuleName() const { return mModuleName; }
*/
    bool isFolder() const { return mFolder; }
    void setIsFolder(bool b)
    {
        mFolder = b;
        // Allow the folder to be enabled
        if (b) {
            mOK_init = true;
        }
    }

    T* mpParent;
    // Not T*: a node adds itself to its parent's list from Tree's constructor, before its T
    // subobject exists, so downcasting there is undefined behaviour.
    std::list<Tree<T>*>* mpMyChildrenList;
    int mID;
    QString mPackageName;
    // Not used:    QString mModuleName;

protected:
    inline virtual bool canBeActivated() const;
    // Every T destructor calls this once it has unregistered itself. Left to ~Tree(), a child would
    // be torn down after its parent's T part has been destroyed, yet it still reaches that parent
    // through T* (getParent(), popChild()), which is undefined behaviour.
    void deleteChildren();

    bool mOK_init;
    bool mOK_code;

private:
    bool mActive;
    bool mUserActiveState;
    QString mErrorMessage;
    bool mTemporary;
    bool mFolder;
};

template <class T>
Tree<T>::Tree()
: mpParent(nullptr)
, mpMyChildrenList(new std::list<Tree<T>*>)
, mID(0)
, mOK_init(true)
, mOK_code(true)
, mActive(false)
, mUserActiveState(false)
, mTemporary(false)
, mFolder(false)
{
}

template <class T>
Tree<T>::Tree(T* pParent)
: mpParent(pParent)
, mpMyChildrenList(new std::list<Tree<T>*>)
, mID(0)
, mOK_init(true)
, mOK_code(true)
, mActive(false)
, mUserActiveState(false)
, mTemporary(false)
, mFolder(false)
{
    if (pParent) {
        pParent->addChild(this);
    } else {
        mpParent = nullptr;
    }
}

template <class T>
Tree<T>::~Tree()
{
    // Each T destructor has already emptied it, so this is only a safety net
    Q_ASSERT(mpMyChildrenList->empty());
    deleteChildren();
    delete mpMyChildrenList;
    mpMyChildrenList = nullptr;
    if (mpParent) {
        mpParent->popChild(this);
        if (std::uncaught_exceptions()) {
            std::cout << "ERROR: Hook destructed during stack rewind because of an uncaught exception." << std::endl;
        }
    }
}

template <class T>
void Tree<T>::deleteChildren()
{
    // Each child's destructor pops it from this list
    while (!mpMyChildrenList->empty()) {
        delete mpMyChildrenList->front();
    }
}

template <class T>
void Tree<T>::setTemporary(const bool state)
{
    mTemporary = state;
}

template <class T>
bool Tree<T>::isTemporary() const
{
    return mTemporary;
}

template <class T>
bool Tree<T>::ancestorsActive() const
{
    Tree<T>* node(mpParent);
    while (node) {
        if (!node->isActive()) {
            return false;
        }
        node = node->mpParent;
    }
    return true;
}

template <class T>
bool Tree<T>::ancestorsShownActive(bool emergencyStop) const
{
    Tree<T>* node(mpParent);
    while (node) {
        if (!node->shownActive(emergencyStop)) {
            return false;
        }
        node = node->mpParent;
    }
    return true;
}

template <class T>
bool Tree<T>::shouldBeActive() const
{
    return mUserActiveState;
}

template <class T>
void Tree<T>::setShouldBeActive(bool b)
{
    mUserActiveState = b;
}

template <class T>
bool Tree<T>::setIsActive(bool b)
{
    setShouldBeActive(b);
    if (b) {
        return activate();
    }
    mActive = false;
    return false;
}

template <class T>
bool Tree<T>::state() const
{
    return (mOK_init && mOK_code);
}

template <class T>
bool Tree<T>::canBeActivated() const
{
    return (shouldBeActive() && state());
}

template <class T>
bool Tree<T>::activate()
{
    if (canBeActivated()) {
        mActive = true;
        return true;
    }
    mActive = false;
    return false;
}

template <class T>
void Tree<T>::deactivate()
{
    mActive = false;
}

template <class T>
bool Tree<T>::isActive() const
{
    // Check if object is in a valid state (not being destroyed)
    if (!mpMyChildrenList) {
        return false;
    }
    return (mActive && canBeActivated());
}

template <class T>
bool Tree<T>::shownActive(bool emergencyStop) const
{
    if (!emergencyStop) {
        return isActive();
    }
    return mpMyChildrenList && canBeActivated();
}

template <class T>
void Tree<T>::enableFamily()
{
    activate();
    for (auto it = mpMyChildrenList->begin(); it != mpMyChildrenList->end(); it++) {
        (*it)->enableFamily();
    }
}

template <class T>
void Tree<T>::disableFamily()
{
    deactivate();
    for (auto it = mpMyChildrenList->begin(); it != mpMyChildrenList->end(); it++) {
        (*it)->disableFamily();
    }
}

// Enum-based addChild implementation
template <class T>
void Tree<T>::addChild(Tree<T>* newChild, TreeItemInsertMode mode, int position)
{
    if (mode == TreeItemInsertMode::Append || position >= static_cast<int>(mpMyChildrenList->size())) {
        mpMyChildrenList->push_back(newChild);
    } else {
        // insert item at proper position
        int cnt = 0;
        for (auto it = mpMyChildrenList->begin(); it != mpMyChildrenList->end(); it++) {
            if (cnt >= position) {
                mpMyChildrenList->insert(it, newChild);
                break;
            }
            cnt++;
        }
    }
}

// Legacy integer-based addChild - delegates to enum-based version
template <class T>
void Tree<T>::addChild(Tree<T>* newChild, int parentPosition, int childPosition)
{
    if (parentPosition == -1 || childPosition == -1) {
        addChild(newChild, TreeItemInsertMode::Append, 0);
    } else {
        addChild(newChild, TreeItemInsertMode::AtPosition, childPosition);
    }
}

template <class T>
void Tree<T>::setParent(T* pParent)
{
    mpParent = pParent;
}

template <class T>
bool Tree<T>::popChild(Tree<T>* pChild)
{
    // erase(), not remove(): remove() rescans the whole list, and a folder pops every child as it is torn down
    if (const auto it = std::find(mpMyChildrenList->begin(), mpMyChildrenList->end(), pChild); it != mpMyChildrenList->end()) {
        mpMyChildrenList->erase(it);
        return true;
    }
    return false;
}

template <class T>
std::list<Tree<T>*>* Tree<T>::getChildrenList() const
{
    return mpMyChildrenList;
}

template <class T>
std::list<T*> Tree<T>::getAncestorList() const
{
    std::list<T*> ancestorList;
    auto node = mpParent;
    while (node) {
        ancestorList.push_back(node);
        node = node->mpParent;
    }
    return ancestorList;
}

template <class T>
const T* Tree<T>::getRoot() const
{
    const T* pRoot = static_cast<const T*>(this);
    while (pRoot->mpParent) {
        pRoot = pRoot->mpParent;
    }
    return pRoot;
}

template <class T>
QString& Tree<T>::getError()
{
    return mErrorMessage;
}

template <class T>
void Tree<T>::setError(QString error)
{
    mErrorMessage = error;
}

#endif // MUDLET_TREE_H
