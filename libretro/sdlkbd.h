/**
 *	@file	sdlkbd.h
 *	@brief	Interface of the keyboard
 */

#pragma once

void sdlkbd_keydown(int code);
void sdlkbd_keyup(int code);
void sdlkbd_set_sticky(int enabled);
void sdlkbd_sticky_release(void);
void sdlkbd_sticky_reset(void);
