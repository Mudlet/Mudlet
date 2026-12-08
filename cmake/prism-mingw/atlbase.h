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

// Minimal CComPtr/CComHeapPtr for MinGW, which ships no ATL; covers what Prism uses.
#pragma once
#include <memory>
#include <objbase.h>

template <typename T> class CComPtr {
public:
  T *p = nullptr;
  CComPtr() noexcept = default;
  CComPtr(decltype(nullptr)) noexcept {} // NOLINT(runtime/explicit)
  CComPtr(T *other) noexcept : p(other) { // NOLINT(runtime/explicit)
    if (p)
      p->AddRef();
  }
  CComPtr(const CComPtr &other) noexcept : CComPtr(other.p) {}
  CComPtr(CComPtr &&other) noexcept : p(other.p) { other.p = nullptr; }
  ~CComPtr() { Release(); }
  CComPtr &operator=(const CComPtr &other) noexcept {
    if (other.p)
      other.p->AddRef();
    Release();
    p = other.p;
    return *this;
  }
  CComPtr &operator=(CComPtr &&other) noexcept {
    if (this != std::addressof(other)) {
      Release();
      p = other.p;
      other.p = nullptr;
    }
    return *this;
  }
  CComPtr &operator=(decltype(nullptr)) noexcept {
    Release();
    return *this;
  }
  void Release() noexcept {
    if (T *old = p) {
      p = nullptr;
      old->Release();
    }
  }
  void Attach(T *other) noexcept {
    Release();
    p = other;
  }
  T *Detach() noexcept {
    T *old = p;
    p = nullptr;
    return old;
  }
  operator T *() const noexcept { return p; }
  T *operator->() const noexcept { return p; }
  T **operator&() noexcept { return &p; } // NOLINT(runtime/operator)
  bool operator==(decltype(nullptr)) const noexcept { return p == nullptr; }
  bool operator!=(decltype(nullptr)) const noexcept { return p != nullptr; }
  HRESULT CoCreateInstance(REFCLSID clsid, LPUNKNOWN outer = nullptr,
                           DWORD context = CLSCTX_ALL) noexcept {
    Release();
    return ::CoCreateInstance(clsid, outer, context, __uuidof(T),
                              reinterpret_cast<void **>(&p));
  }
};

template <typename T> class CComHeapPtr {
public:
  T *p = nullptr;
  CComHeapPtr() noexcept = default;
  CComHeapPtr(const CComHeapPtr &) = delete;
  CComHeapPtr &operator=(const CComHeapPtr &) = delete;
  ~CComHeapPtr() { CoTaskMemFree(p); }
  operator T *() const noexcept { return p; }
  T **operator&() noexcept { return &p; } // NOLINT(runtime/operator)
};
