#pragma once
/*-----------------------------------------------------------------
 Copyright (C) 2005 - 2013
	Michael "Chishm" Chisholm
	Dave "WinterMute" Murphy
	Claudio "sverx"

 This program is free software; you can redistribute it and/or
 modify it under the terms of the GNU General Public License
 as published by the Free Software Foundation; either version 2
 of the License, or (at your option) any later version.

 This program is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.

 You should have received a copy of the GNU General Public License
 along with this program; if not, write to the Free Software
 Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.

------------------------------------------------------------------*/
#include <stdint.h>

void iconTitleInit(bool messageOnly=false);
void startupConsole();
bool browserInit();
void browserPage(int count, const char *names[], const bool dirs[]);
void browserShow(int index, int total, const char *names[], uint32_t fileBytes,bool slide,const char *notice=nullptr);
bool browserFrame();
void browserClose();

#include "browser-state.h"
void browserSettings();
const char *browserSaves(const char *name);
bool browserLaunchReview(const char *name, bool *dsOnce=nullptr,bool graphics=true);
const char *browserLaunchMode(const char *name);
bool browserLibrary(browser::Path &choice, bool *gba=nullptr);
