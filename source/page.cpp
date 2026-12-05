/*
 Copyright (C) 2007-2009 Ray Haleblian
 
 This program is free software; you can redistribute it and/or modify
 it under the terms of the GNU General Public License as published by
 the Free Software Foundation; either version 2 of the License, or
 (at your option) any later version.
 
 This program is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 GNU General Public License for more details.
 
 You should have received a copy of the GNU General Public License
 along with this program; if not, write to the Free Software
 Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA 02111-1307 USA
 
 To contact the copyright holder: rayh23@sourceforge.net
 */

#include "utf8.h"

#include "page.h"
#ifdef DSL_DOCUMENTS
#include "document.h"
#include <memory>
#include <new>
#endif

#include <string.h>
#include <list>

Page::Page(Book *b)
{
	book = b;
	buf = NULL;
	length = 0;
	start = 0;
}

Page::~Page()
{
	delete[] buf;
}

u8 Page::SetBuffer(u8 *src, u16 len)
{
	//! Write to offscreen buffer. NYI
	delete[] buf;
	buf = new u8[len];
	memcpy(buf, src, len);
	length = len;
	return 0;
}

void Page::Cache(FILE *fp)
{
	if(!buf) return;
	fwrite((const char*)buf, 1, length, fp);
}

#if 0
void Page::Draw()
{
	Text *ts = book->app->ts;
	if(ts) Draw(ts);
}
#endif

void Page::Draw(Text *ts)
{
	//! Write to offscreen buffer, then blit to video memory, for both screens.
#ifdef DSL_DOCUMENTS
    ts->SetStyle(TEXT_STYLE_REGULAR);
    const bool dsi = isDSiMode();
    epub_image::Archive artwork(dsi);
    auto close_file = [](FILE *file) { fclose(file); };
    std::unique_ptr<FILE, decltype(close_file)> image_file(nullptr, close_file);
    std::string current_image_file;
#ifndef OFFSCREEN
    // Keep the current spread visible while the next illustration decodes.
    const size_t screen_pixels = size_t(ts->display.height) * ts->display.height;
    u16 *const vram_left = ts->screenleft;
    u16 *const vram_right = ts->screenright;
    std::unique_ptr<u16[]> staging;
    if (dsi && length && memchr(buf, document::ImageMarker, length)) {
        staging.reset(new (std::nothrow) u16[screen_pixels * 2]);
        if (staging) {
            ts->screenleft = staging.get();
            ts->screenright = staging.get() + screen_pixels;
        }
    }
#endif
#endif
	ts->InitPen();
	ts->linebegan = false;
	ts->italic = false;
	ts->bold = false;

#ifdef OFFSCREEN
	// Draw offscreen.
	auto pushscreen = ts->screen;
	ts->SetScreen(ts->offscreen);
#else
	ts->SetScreen(ts->screenleft);
#endif
	ts->SetScreen(ts->screenright);
	ts->ClearScreen();
	ts->SetScreen(ts->screenleft);
	ts->ClearScreen();

	u16 i=0;
	while (i<length)
	{
		u32 c = buf[i];
#ifdef DSL_DOCUMENTS
        if (c == document::ImageMarker) {
            if (length - i < 3) break;
            unsigned index = buf[i + 1] | (unsigned(buf[i + 2]) << 8);
            i += 3;
            if (index < book->Illustrations().size()) {
                const auto &image = book->Illustrations()[index];
                const int x = (ts->display.width - image.width + ts->margin.left - ts->margin.right) / 2;
                const int y = ts->GetPenY() - ts->GetHeight();
                bool drawn = false;
                if (image.file_bytes) {
                    std::string path = std::string(book->GetFolderName()) + "/" +
                                       (image.member.empty() ? book->GetFileName() : image.member.c_str());
                    if (current_image_file != path) {
                        current_image_file = path;
                        image_file.reset(fopen(path.c_str(), "rb"));
                    }
                    drawn = epub_image::draw_file(image_file.get(), image, dsi, ts->GetScreen(), ts->display.height,
                                                  ts->display.width, ts->display.height, x, y);
                } else {
                    if (!artwork.opened()) {
                        std::string path = std::string(book->GetFolderName()) + "/" + book->GetFileName();
                        artwork.open(path.c_str());
                    }
                    drawn = artwork.draw(image, ts->GetScreen(), ts->display.height,
                                         ts->display.width, ts->display.height, x, y);
                }
                if (!drawn) ts->PrintString("[Image unavailable]");
            }
            continue;
        }
#endif
		if (c == '\n')
		{
			// line break, page breaking if necessary
			i++;
			
			if (ts->GetPenY() + ts->GetHeight() * ts->linespacing
				> ts->display.height - ts->margin.bottom)
			{
				// Move to right page
				if(ts->GetScreen() == ts->screenleft) {
#ifdef OFFSCREEN
					ts->SetScreen(ts->screenleft);
					ts->CopyScreen(ts->offscreen, ts->screen);
					ts->SetScreen(ts->offscreen);
#else
					ts->SetScreen(ts->screenright);
#endif
					ts->ClearScreen();
					ts->InitPen();
					ts->linebegan = false;
				}
				else
					break;
			}
			else {
				ts->PrintNewLine();
			}
		} else if (c == TEXT_BOLD_ON) {
			i++;
			ts->bold = true;
		} else if (c == TEXT_BOLD_OFF) {
			i++;
			ts->bold = false;
		} else if (c == TEXT_ITALIC_ON) {
			i++;
			ts->italic = true;
		} else if (c == TEXT_ITALIC_OFF) {
			i++;
			ts->italic = false;
		} else {
			if (c > 127)
				i += utf8_decode((char*)buf + i, length - i, &c);
			else
				i++;
			
			if (ts->bold && ts->italic)
				ts->PrintChar(c, TEXT_STYLE_BOLDITALIC);
			else if (ts->italic)
				ts->PrintChar(c, TEXT_STYLE_ITALIC);
			else if (ts->bold)
				ts->PrintChar(c, TEXT_STYLE_BOLD);
			else
				ts->PrintChar(c, TEXT_STYLE_REGULAR);
			
			ts->linebegan = true;
		}
	}

	DrawNumber(ts);
#if defined(DSL_DOCUMENTS) && !defined(OFFSCREEN)
    if (staging) {
        memcpy(vram_left, ts->screenleft, screen_pixels * sizeof(u16));
        memcpy(vram_right, ts->screenright, screen_pixels * sizeof(u16));
        ts->screenleft = vram_left;
        ts->screenright = vram_right;
        ts->SetScreen(vram_right);
    }
#endif
#ifdef OFFSCREEN
	ts->SetScreen(ts->screenright);
	ts->CopyScreen(ts->offscreen, ts->screen);
	ts->SetScreen(pushscreen);
#endif
}

void Page::DrawNumber(Text *ts)
{
	//! Draw page number on current screen.
	char msg[128];
	
	// Find out if the page is bookmarked or not
	bool isBookmark = false;
	u16 pagecurrent = book->GetPosition();
	u16 pagecount = book->GetPageCount();
	std::list<u16>* bookmarks = book->GetBookmarks();
	for (std::list<u16>::iterator i = bookmarks->begin(); 
		 i != bookmarks->end(); i++) {
		if (*i == pagecurrent)
		{
			isBookmark = true;
			break;
		}
	}
	if (isBookmark) {
		if(pagecount == 1)
			sprintf((char*)msg,"[ %d* ]",pagecurrent+1);
		else if(pagecurrent == 0) 
			sprintf((char*)msg,"[ %d* >",pagecurrent+1);
		else if(pagecurrent == pagecount-1)
			sprintf((char*)msg,"< %d* ]",pagecurrent+1);
		else
			sprintf((char*)msg,"< %d* >",pagecurrent+1);
	} else {
		if(pagecount == 1)
			sprintf((char*)msg,"[ %d ]",pagecurrent+1);
		else if(pagecurrent == 0) 
			sprintf((char*)msg,"[ %d >",pagecurrent+1);
		else if(pagecurrent == pagecount-1)
			sprintf((char*)msg,"< %d ]",pagecurrent+1);
		else
			sprintf((char*)msg,"< %d >",pagecurrent+1);
	}

	// Position page number in horizontal proportion
	// to our current progress in the book.
	int stringwidth = ts->GetStringAdvance(msg);
	int region = ts->display.width - ts->margin.left - ts->margin.right - stringwidth;
	int location;
	if(pagecount == 1)
		location = (ts->display.width/2) - (stringwidth/2);
	else
		location = ts->margin.left
			+ (int)((float)region * (float)pagecurrent / (float)(pagecount-1));

	ts->SetScreen(ts->screenright);
	ts->SetPen((u8)location,250);
	ts->PrintString(msg);
}
