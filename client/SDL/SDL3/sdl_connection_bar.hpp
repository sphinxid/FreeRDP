/**
 * FreeRDP: A Remote Desktop Protocol Implementation
 * SDL Client connection bar
 *
 * Copyright 2026 sphinxid
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#pragma once

#include <string>

#include <SDL3/SDL.h>

class SdlContext;
class SdlWindow;

namespace sdl::ui
{
	class Painter;
} // namespace sdl::ui

/** The bar at the top of a full screen session: the name of the PC and buttons to keep the
 * bar in place, to minimize the session, to leave full screen and to disconnect.
 *
 * It slides in when the session starts and when the mouse rests on the top edge of the
 * screen, and slides out when the mouse leaves it, unless it is pinned. It is drawn over the
 * picture, never into it, and the mouse input on it stays here: the remote PC does not see it.
 *
 * On by default in full screen. SDL_ConnectionBar in the configuration file switches it off,
 * /floatbar says where and when it shows. All of it runs on SDL's thread. */
class SdlConnectionBar
{
  public:
	explicit SdlConnectionBar(SdlContext* sdl);
	SdlConnectionBar(const SdlConnectionBar& other) = delete;
	SdlConnectionBar(SdlConnectionBar&& other) = delete;
	~SdlConnectionBar();
	SdlConnectionBar& operator=(const SdlConnectionBar& other) = delete;
	SdlConnectionBar& operator=(SdlConnectionBar&& other) = delete;

	/** Take what the bar needs to know from the session's state.
	 * @param window the window the bar is in, nullptr when there is none for it */
	void sync(const SdlWindow* window);

	/** Whether there is anything to draw */
	[[nodiscard]] bool drawn() const;

	/** Draw onto the renderer's current target of width x height pixels. */
	void draw(sdl::ui::Painter& painter, int width, int height, float scale) const;

	/** Mouse input for the session's windows.
	 * @return true when the bar took it: it is not for the remote PC */
	[[nodiscard]] bool handleEvent(const SDL_Event& ev);

	/** On SDL_EVENT_USER_CONNECTION_BAR: move what moves */
	void tick();

	/** @return true once after the bar changed: present the window again */
	[[nodiscard]] bool takeDirty();

  private:
	enum Button
	{
		NONE,
		PIN,
		MINIMIZE,
		RESTORE,
		CLOSE
	};

	enum Position
	{
		CENTER,
		LEFT,
		RIGHT
	};

	void configure();
	void reset();
	void show(Uint64 hideAfterMs);
	void leave();
	void activate(Button button);
	void arm();
	[[nodiscard]] SDL_FRect rect(float widthDp) const;
	[[nodiscard]] SDL_FRect buttonRect(const SDL_FRect& bar, Button button) const;
	[[nodiscard]] Button hit(const SDL_FRect& bar, SDL_FPoint pos) const;
	[[nodiscard]] bool toDp(float x, float y, SDL_FPoint& pos, float& widthDp) const;
	[[nodiscard]] static Uint32 SDLCALL onTimer(void* userdata, SDL_TimerID id, Uint32 interval);

	SdlContext* _sdl;
	SDL_Window* _window = nullptr;

	/* what the user asked for */
	bool _configured = false;
	bool _enabled = true;
	bool _startVisible = true;
	bool _inFullscreen = true;
	bool _inWindow = false;
	Position _position = CENTER;
	std::string _title;

	bool _active = false;
	bool _fullscreen = false;
	bool _pinned = false;
	/* 0 is out of sight, 1 is all of it */
	float _reveal = 0.0f;
	bool _target = false;
	Uint64 _last = 0;
	Uint64 _hideAt = 0;
	Uint64 _revealAt = 0;

	bool _over = false;
	bool _captured = false;
	Button _hover = NONE;
	Button _pressed = NONE;

	bool _dirty = false;
	SDL_TimerID _timer = 0;
};
