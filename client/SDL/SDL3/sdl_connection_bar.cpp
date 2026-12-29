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

#include <algorithm>
#include <cmath>

#include <freerdp/settings.h>

#include <sdl_prefs.hpp>

#include "dialogs/sdl_ui_painter.hpp"
#include "dialogs/sdl_ui_theme.hpp"
#include "sdl_connection_bar.hpp"
#include "sdl_context.hpp"
#include "sdl_utils.hpp"
#include "sdl_window.hpp"

using sdl::ui::Icon;

namespace
{
	/* device independent pixels */
	constexpr float barHeight = 34.0f;
	constexpr float barRadius = 10.0f;
	constexpr float barMaxWidth = 460.0f;
	constexpr float barMinWidth = 260.0f;
	constexpr float barMargin = 24.0f;
	constexpr float buttonWidth = 34.0f;
	constexpr float buttonHeight = 26.0f;
	constexpr float shadowReach = 20.0f;
	/* how far the bar goes on above the edge of the screen, its upper corners and the upper
	 * end of its shadow are up there */
	constexpr float barOverhang = 48.0f;

	constexpr Uint64 slideMs = 160;
	/* how long the bar stays when the session starts, and after the mouse left it */
	constexpr Uint64 introMs = 3500;
	constexpr Uint64 lingerMs = 900;
	/* how long the mouse rests on the top edge before the bar comes: the edge is also where
	 * the remote PC has its window titles and tabs */
	constexpr Uint64 dwellMs = 280;

	/* the /floatbar bits */
	constexpr UINT32 flagEnabled = 0x01;
	constexpr UINT32 flagSticky = 0x02;
	constexpr UINT32 flagVisible = 0x04;
	constexpr UINT32 flagFullscreen = 0x10;
	constexpr UINT32 flagWindow = 0x20;
	constexpr UINT32 flagLeft = 0x40;
	constexpr UINT32 flagRight = 0x80;
} // namespace

static bool inside(const SDL_FRect& r, SDL_FPoint p)
{
	return (p.x >= r.x) && (p.x < r.x + r.w) && (p.y >= r.y) && (p.y < r.y + r.h);
}

/* fast at first, slow into place */
static float eased(float t)
{
	const float u = 1.0f - std::clamp(t, 0.0f, 1.0f);
	return 1.0f - u * u * u;
}

SdlConnectionBar::SdlConnectionBar(SdlContext* sdl) : _sdl(sdl)
{
}

SdlConnectionBar::~SdlConnectionBar()
{
	if (_timer != 0)
		SDL_RemoveTimer(_timer);
}

void SdlConnectionBar::configure()
{
	_configured = true;
	_enabled = SdlPref::instance()->get_bool("SDL_ConnectionBar", true);

	auto settings = _sdl->context()->settings;
	const UINT32 flags = freerdp_settings_get_uint32(settings, FreeRDP_Floatbar);
	if ((flags & flagEnabled) != 0)
	{
		_pinned = (flags & flagSticky) != 0;
		_startVisible = (flags & flagVisible) != 0;
		_inFullscreen = (flags & flagFullscreen) != 0;
		_inWindow = (flags & flagWindow) != 0;
		_position =
		    ((flags & flagLeft) != 0) ? LEFT : (((flags & flagRight) != 0) ? RIGHT : CENTER);
	}

	/* the name the session was given, the address of the PC without one */
	const char* title = freerdp_settings_get_string(settings, FreeRDP_WindowTitle);
	if (title && (title[0] != '\0'))
		_title = title;
	else
	{
		const char* host = freerdp_settings_get_string(settings, FreeRDP_ServerHostname);
		_title = host ? host : "";
		const UINT32 port = freerdp_settings_get_uint32(settings, FreeRDP_ServerPort);
		if (!_title.empty() && (port != 0) && (port != 3389))
			_title += ":" + std::to_string(port);
	}
}

void SdlConnectionBar::reset()
{
	const bool was = drawn();
	if (_over || _captured)
		std::ignore = _sdl->restoreCursor();
	_active = false;
	_reveal = 0.0f;
	_target = false;
	_hideAt = 0;
	_revealAt = 0;
	_over = false;
	_captured = false;
	_hover = NONE;
	_pressed = NONE;
	if (was)
		_dirty = true;
}

void SdlConnectionBar::sync(const SdlWindow* window)
{
	SDL_Window* handle = window ? window->window() : nullptr;
	if (handle && !_configured)
		configure();

	const bool fullscreen = _sdl->fullscreen();
	const bool active =
	    handle && _enabled && _sdl->isConnected() && (fullscreen ? _inFullscreen : _inWindow);
	if ((active == _active) && (handle == _window) && (fullscreen == _fullscreen))
		return;

	const bool start = active && (!_active || (handle != _window) || (fullscreen != _fullscreen));
	_window = handle;
	_fullscreen = fullscreen;
	if (!active)
	{
		reset();
		return;
	}
	_active = true;
	if (!start)
		return;

	_last = SDL_GetTicks();
	if (_pinned)
	{
		_reveal = 1.0f;
		_target = true;
		_dirty = true;
	}
	else if (_startVisible)
		show(introMs);
}

void SdlConnectionBar::show(Uint64 hideAfterMs)
{
	const Uint64 now = SDL_GetTicks();
	if (!_target)
	{
		_target = true;
		_last = now;
	}
	_revealAt = 0;
	_hideAt = (hideAfterMs > 0) ? now + hideAfterMs : 0;
	arm();
}

void SdlConnectionBar::leave()
{
	if (!_over && (_hover == NONE))
		return;
	_over = false;
	_hover = NONE;
	_dirty = true;
	std::ignore = _sdl->restoreCursor();
	if (!_pinned && _target)
	{
		_hideAt = SDL_GetTicks() + lingerMs;
		arm();
	}
}

bool SdlConnectionBar::drawn() const
{
	return _active && (_reveal > 0.0f);
}

bool SdlConnectionBar::takeDirty()
{
	const bool dirty = _dirty;
	_dirty = false;
	return dirty;
}

Uint32 SDLCALL SdlConnectionBar::onTimer([[maybe_unused]] void* userdata,
                                         [[maybe_unused]] SDL_TimerID id,
                                         [[maybe_unused]] Uint32 interval)
{
	/* SDL's timer thread: the bar is touched on SDL's thread only */
	std::ignore = sdl_push_user_event(SDL_EVENT_USER_CONNECTION_BAR);
	return 0;
}

void SdlConnectionBar::arm()
{
	if (_timer != 0)
	{
		SDL_RemoveTimer(_timer);
		_timer = 0;
	}
	if (!_active)
		return;

	const Uint64 now = SDL_GetTicks();
	const bool moving = _target ? (_reveal < 1.0f) : (_reveal > 0.0f);
	Uint64 wait = 0;
	if (moving)
		wait = 16;
	else
	{
		Uint64 at = 0;
		if (_hideAt != 0)
			at = _hideAt;
		if ((_revealAt != 0) && ((at == 0) || (_revealAt < at)))
			at = _revealAt;
		if (at == 0)
			return;
		wait = (at > now) ? (at - now) : 1;
	}
	_timer = SDL_AddTimer(static_cast<Uint32>(std::max<Uint64>(wait, 1)), onTimer, this);
}

void SdlConnectionBar::tick()
{
	_timer = 0;
	if (!_active)
		return;

	const Uint64 now = SDL_GetTicks();
	if ((_revealAt != 0) && (now >= _revealAt))
	{
		_revealAt = 0;
		if (!_target)
		{
			_target = true;
			_last = now;
		}
		/* it leaves again when the mouse moves on without touching it */
		_hideAt = now + introMs;
	}
	if ((_hideAt != 0) && (now >= _hideAt))
	{
		_hideAt = 0;
		if (!_pinned && !_over && !_captured && _target)
		{
			_target = false;
			_last = now;
		}
	}

	const float step = static_cast<float>(now - _last) / static_cast<float>(slideMs);
	_last = now;
	const float before = _reveal;
	if (_target)
		_reveal = std::min(_reveal + step, 1.0f);
	else
		_reveal = std::max(_reveal - step, 0.0f);
	if (std::fabs(before - _reveal) > 0.0f)
		_dirty = true;
	arm();
}

SDL_FRect SdlConnectionBar::rect(float widthDp) const
{
	const float w =
	    std::clamp(widthDp - 2.0f * barMargin, std::min(barMinWidth, widthDp), barMaxWidth);
	float x = (widthDp - w) / 2.0f;
	if (_position == LEFT)
		x = std::min(barMargin, (widthDp - w) / 2.0f);
	else if (_position == RIGHT)
		x = widthDp - w - std::min(barMargin, (widthDp - w) / 2.0f);
	const float y = -(barHeight + shadowReach) * (1.0f - eased(_reveal));
	return { std::round(x), y, std::round(w), barHeight };
}

SDL_FRect SdlConnectionBar::buttonRect(const SDL_FRect& bar, Button button) const
{
	const float y = bar.y + (bar.h - buttonHeight) / 2.0f;
	const float right = bar.x + bar.w - 6.0f;
	switch (button)
	{
		case PIN:
			return { bar.x + 6.0f, y, buttonWidth, buttonHeight };
		case MINIMIZE:
			return { right - 3.0f * buttonWidth - 4.0f, y, buttonWidth, buttonHeight };
		case RESTORE:
			return { right - 2.0f * buttonWidth - 2.0f, y, buttonWidth, buttonHeight };
		case CLOSE:
			return { right - buttonWidth, y, buttonWidth, buttonHeight };
		case NONE:
		default:
			return {};
	}
}

SdlConnectionBar::Button SdlConnectionBar::hit(const SDL_FRect& bar, SDL_FPoint pos) const
{
	for (const auto button : { PIN, MINIMIZE, RESTORE, CLOSE })
	{
		/* up to the edge of the screen: the easiest place to reach is where a button is */
		auto r = buttonRect(bar, button);
		r.h += r.y - bar.y;
		r.y = bar.y;
		if (inside(r, pos))
			return button;
	}
	return NONE;
}

bool SdlConnectionBar::toDp(float x, float y, SDL_FPoint& pos, float& widthDp) const
{
	if (!_window)
		return false;
	float scale = SDL_GetWindowDisplayScale(_window);
	float density = SDL_GetWindowPixelDensity(_window);
	if (scale <= 0.0f)
		scale = 1.0f;
	if (density <= 0.0f)
		density = 1.0f;
	int w = 0;
	int h = 0;
	if (!SDL_GetWindowSizeInPixels(_window, &w, &h))
		return false;
	const float f = density / scale;
	pos = { x * f, y * f };
	widthDp = static_cast<float>(w) / scale;
	return true;
}

void SdlConnectionBar::activate(Button button)
{
	switch (button)
	{
		case PIN:
			_pinned = !_pinned;
			_hideAt = 0;
			break;
		case MINIMIZE:
			std::ignore = _sdl->setMinimized();
			break;
		case RESTORE:
			std::ignore = _sdl->toggleFullscreen();
			break;
		case CLOSE:
			std::ignore = _sdl->abortConnect();
			break;
		case NONE:
		default:
			break;
	}
}

bool SdlConnectionBar::handleEvent(const SDL_Event& ev)
{
	if (!_active || !_window)
		return false;

	const auto id = SDL_GetWindowID(_window);
	switch (ev.type)
	{
		case SDL_EVENT_WINDOW_MOUSE_LEAVE:
		case SDL_EVENT_WINDOW_FOCUS_LOST:
			if (ev.window.windowID == id)
			{
				_revealAt = 0;
				if (_captured)
				{
					_captured = false;
					_pressed = NONE;
					_dirty = true;
				}
				leave();
			}
			return false;
		case SDL_EVENT_MOUSE_MOTION:
		{
			if (ev.motion.windowID != id)
				return false;
			/* a mouse that steers the remote PC without a pointer has no edge to rest on */
			if (SDL_GetWindowRelativeMouseMode(_window))
				return false;
			SDL_FPoint pos{};
			float width = 0.0f;
			if (!toDp(ev.motion.x, ev.motion.y, pos, width))
				return false;

			const auto bar = rect(width);
			const bool over = (_reveal > 0.0f) && inside(bar, pos);
			if (over || _captured)
			{
				const auto hover = over ? hit(bar, pos) : NONE;
				if (!_over)
				{
					/* the pointer of the remote PC does not belong on the bar */
					std::ignore = SDL_SetCursor(SDL_GetDefaultCursor());
					std::ignore = SDL_ShowCursor();
					_over = true;
					_dirty = true;
				}
				if (hover != _hover)
				{
					_hover = hover;
					_dirty = true;
				}
				_hideAt = 0;
				_revealAt = 0;
				if (!_target)
					show(0);
				return true;
			}

			if (_over)
				leave();
			if (!_target && (pos.y <= 1.0f) && (pos.x >= bar.x) && (pos.x < bar.x + bar.w))
			{
				if (_revealAt == 0)
				{
					_revealAt = SDL_GetTicks() + dwellMs;
					arm();
				}
			}
			else
				_revealAt = 0;
			return false;
		}
		case SDL_EVENT_MOUSE_BUTTON_DOWN:
		{
			if ((ev.button.windowID != id) || !_over)
				return false;
			SDL_FPoint pos{};
			float width = 0.0f;
			if (!toDp(ev.button.x, ev.button.y, pos, width))
				return false;
			const auto bar = rect(width);
			if (!inside(bar, pos))
				return false;
			if (ev.button.button == SDL_BUTTON_LEFT)
			{
				_captured = true;
				_pressed = hit(bar, pos);
				_dirty = true;
			}
			return true;
		}
		case SDL_EVENT_MOUSE_BUTTON_UP:
		{
			if (ev.button.windowID != id)
				return false;
			if (!_captured)
				return _over;
			if (ev.button.button != SDL_BUTTON_LEFT)
				return true;

			SDL_FPoint pos{};
			float width = 0.0f;
			const auto pressed = _pressed;
			_captured = false;
			_pressed = NONE;
			_dirty = true;
			if (!toDp(ev.button.x, ev.button.y, pos, width))
				return true;
			const auto bar = rect(width);
			const bool over = inside(bar, pos);
			if (over && (pressed != NONE) && (hit(bar, pos) == pressed))
				activate(pressed);
			if (!over)
				leave();
			return true;
		}
		case SDL_EVENT_MOUSE_WHEEL:
			return (ev.wheel.windowID == id) && _over;
		default:
			return false;
	}
}

void SdlConnectionBar::draw(sdl::ui::Painter& p, int width, [[maybe_unused]] int height,
                            float scale) const
{
	if (!drawn() || (scale <= 0.0f) || (width <= 0))
		return;
	p.setScale(scale);

	/* over a picture of any color: the bar is dark whatever the theme is */
	const auto& t = sdl::ui::darkTheme();
	const SDL_Color fill = { 0x1f, 0x20, 0x24, 0xf4 };
	const SDL_Color ink = { 0xff, 0xff, 0xff, 0xff };
	const SDL_Color dim = { 0xff, 0xff, 0xff, 0xb4 };
	const SDL_Color hoverFill = { 0xff, 0xff, 0xff, 0x24 };
	const SDL_Color pressFill = { 0xff, 0xff, 0xff, 0x14 };
	const SDL_Color closeFill = { 0xd1, 0x34, 0x38, 0xff };

	const auto bar = rect(static_cast<float>(width) / scale);
	/* hangs from the edge of the screen: its upper corners are above it */
	const SDL_FRect body = { bar.x, bar.y - barOverhang, bar.w, bar.h + barOverhang };
	p.shadow(body, barRadius, 14.0f, 3.0f, { 0, 0, 0, 0x8c });
	p.fillRoundRect(body, barRadius, fill);
	p.strokeRoundRect(body, barRadius, 1.0f, { 0xff, 0xff, 0xff, 0x26 });

	auto button = [&](Button which, Icon icon)
	{
		const auto r = buttonRect(bar, which);
		const bool hot = (_hover == which) && (!_captured || (_pressed == which));
		const bool down = hot && _captured && (_pressed == which);
		SDL_Color color = dim;
		if (which == CLOSE)
		{
			if (hot)
			{
				p.fillRoundRect(r, 6.0f, down ? sdl::ui::mix(closeFill, fill, 0.8f) : closeFill);
				color = ink;
			}
		}
		else if ((which == PIN) && _pinned)
		{
			p.fillRoundRect(r, 6.0f, hot ? t.accentHover : t.accent);
			color = t.onAccent;
		}
		else if (hot)
		{
			p.fillRoundRect(r, 6.0f, down ? pressFill : hoverFill);
			color = ink;
		}
		p.icon(icon, { r.x + (r.w - 16.0f) / 2.0f, r.y + (r.h - 16.0f) / 2.0f, 16.0f, 16.0f },
		       color);
	};
	button(PIN, Icon::Pin);
	button(MINIMIZE, Icon::Minimize);
	button(RESTORE, _fullscreen ? Icon::FullscreenExit : Icon::Fullscreen);
	button(CLOSE, Icon::Close);

	/* the name in the middle of the bar when there is room, of what the buttons leave if not */
	const auto pin = buttonRect(bar, PIN);
	const auto first = buttonRect(bar, MINIMIZE);
	const float left = pin.x + pin.w + 10.0f;
	const float right = first.x - 10.0f;
	const float iconSize = 16.0f;
	const float gap = 8.0f;
	const float room = right - left - iconSize - gap;
	if (room > 24.0f)
	{
		const auto style = sdl::ui::TextStyle::BodyStrong;
		const auto label = p.elide(_title, style, room);
		const float textWidth = p.textWidth(label, style);
		const float group = iconSize + gap + textWidth;
		float x = bar.x + (bar.w - group) / 2.0f;
		x = std::clamp(x, left, std::max(left, right - group));
		p.icon(Icon::Monitor, { x, bar.y + (bar.h - iconSize) / 2.0f, iconSize, iconSize }, dim);
		std::ignore =
		    p.textInRect(label, { x + iconSize + gap, bar.y, textWidth + 2.0f, bar.h }, style, ink);
	}
}
