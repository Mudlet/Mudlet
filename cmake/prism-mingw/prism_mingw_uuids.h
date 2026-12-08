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

// mingw's __uuidof is a template that ignores __declspec(uuid), so the vendor headers' GUIDs are restated here.
#pragma once
#include <guiddef.h>

struct IJawsApi;
struct IZoomText2;
struct IXVApplication;
struct SenseReaderApplication;
__CRT_UUID_DECL(IJawsApi, 0x123dedb4, 0x2cf6, 0x429c, 0xa2, 0xab, 0xcc, 0x80, 0x9e, 0x55, 0x16, 0xce)
__CRT_UUID_DECL(IZoomText2, 0xc954470b, 0x98e8, 0x4214, 0xa0, 0x11, 0xb5, 0x56, 0xdb, 0xdf, 0x26, 0xa6)
__CRT_UUID_DECL(IXVApplication, 0x7087a040, 0xc069, 0x4784, 0x96, 0xfc, 0xfc, 0x2e, 0x7f, 0x16, 0x67, 0x37)
__CRT_UUID_DECL(SenseReaderApplication, 0x8c94f442, 0xb088, 0x412c, 0x9d, 0xbb, 0x04, 0x2c, 0xd8, 0xc0, 0x4a, 0x78)
