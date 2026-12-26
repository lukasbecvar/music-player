#include "app/App.h"
#include "core/Log.h"
#include "core/Tasks.h"
#include "core/Util.h"
#ifdef __ANDROID__
#include "platform/Android.h"
#endif
#include "ui/Gfx.h"
#include "ui/Ui.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <stb_image_write.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <map>
extern "C"
{
#include <libavutil/log.h>
}

using namespace mp;

namespace
{
	const char *kHelp = "Music Player - offline music player\n\n"
						"  --data-dir DIR      keep library, settings and covers in DIR\n"
						"  --music DIR         use this music folder\n"
						"  --size WxH          window size\n"
						"  --phone             layout and touch control of a phone, for trying it out\n"
						"  --automate FILE     run the steps in FILE, for tests (see README)\n"
						"  --version           print the version\n"
						"  MP_DEBUG=1          verbose log\n";

	struct Options
	{
		std::string dataDir, music, automate;
		int width = 0, height = 0;
		bool help = false, version = false;
#ifdef __ANDROID__
		bool touch = true;
#else
		bool touch = false;
#endif
	};

	Options parseArgs(int argc, char **argv)
	{
		Options o;
		for (int i = 1; i < argc; ++i)
		{
			const std::string a = argv[i];
			auto next = [&]() -> std::string
			{
				return i + 1 < argc ? argv[++i] : std::string();
			};
			if (a == "--data-dir")
			{
				o.dataDir = next();
			}
			else if (a == "--music")
			{
				o.music = next();
			}
			else if (a == "--automate")
			{
				o.automate = next();
			}
			else if (a == "--size")
			{
				const auto wh = split(next(), 'x');
				if (wh.size() == 2)
				{
					o.width = std::atoi(wh[0].c_str());
					o.height = std::atoi(wh[1].c_str());
				}
			}
			else if (a == "--phone")
			{
				o.touch = true;
			}
			else if (a == "--version")
			{
				o.version = true;
			}
			else
			{
				o.help = true;
			}
		}
		return o;
	}

	struct Dirs
	{
		std::string data, config, cache;
	};

	Dirs findDirs(const Options &o)
	{
		Dirs d;
		auto env = [](const char *name)
		{
			const char *v = SDL_getenv(name);
			return std::string(v ? v : "");
		};
		if (!o.dataDir.empty())
		{
			d = {o.dataDir, o.dataDir, joinPath(o.dataDir, "cache")};
		}
		else
		{
#ifdef __ANDROID__
			const char *data = SDL_GetAndroidInternalStoragePath(), *cache = SDL_GetAndroidCachePath();
			d.data = d.config = data ? data : ".";
			d.cache = cache ? cache : d.data;
#elif defined(_WIN32)
			const std::string roaming = replaceAll(env("APPDATA"), "\\", "/"), local = replaceAll(env("LOCALAPPDATA"), "\\", "/");
			d.data = d.config = joinPath(roaming.empty() ? "." : roaming, "music-player");
			d.cache = joinPath(joinPath(local.empty() ? roaming : local, "music-player"), "cache");
#else
			auto xdg = [&](const char *name, const char *fallback)
			{
				const std::string v = env(name);
				return joinPath(startsWith(v, "/") ? v : joinPath(env("HOME"), fallback), "music-player");
			};
			d = {xdg("XDG_DATA_HOME", ".local/share"), xdg("XDG_CONFIG_HOME", ".config"), xdg("XDG_CACHE_HOME", ".cache")};
#endif
		}
		makeDirs(d.data);
		makeDirs(d.config);
		makeDirs(d.cache);
		return d;
	}

	struct HitContext
	{
		App *app = nullptr;
	};

	SDL_HitTestResult SDLCALL hitTest(SDL_Window *win, const SDL_Point *p, void *data)
	{
		const App *app = static_cast<HitContext *>(data)->app;
		if (!app)
		{
			return SDL_HITTEST_NORMAL;
		}
		const Chrome &c = app->chrome;
		const float k = SDL_GetWindowPixelDensity(win) / std::max(0.1f, SDL_GetWindowDisplayScale(win));
		const float x = float(p->x) * k, y = float(p->y) * k;
		int ww, wh;
		SDL_GetWindowSize(win, &ww, &wh);
		const float width = float(ww) * k, height = float(wh) * k;
		bool fixed = (SDL_GetWindowFlags(win) & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_FULLSCREEN)) != 0;
		SDL_Rect db;
		// a window that covers its display has no edges to drag (flags can lag behind on Wayland)
		fixed = fixed || (SDL_GetDisplayBounds(SDL_GetDisplayForWindow(win), &db) && ww >= db.w && wh >= db.h);
		if (!fixed)
		{
			// thin edges so buttons near them stay clickable, larger corners so they are easy to hit
			const bool overScrollbar = std::any_of(c.scrollbars.begin(), c.scrollbars.end(), [&](const Rect &sb) { return sb.contains(x, y); });
			const float b = 5, side = overScrollbar ? 3.f : b, corner = 14;
			const bool l = x < side, r = x >= width - side, t = y < b, bo = y >= height - b;
			const bool nearL = x < corner, nearR = x >= width - corner, nearT = y < corner, nearB = y >= height - corner;
			if ((t && nearL) || (l && nearT))
			{
				return SDL_HITTEST_RESIZE_TOPLEFT;
			}
			if ((t && nearR) || (r && nearT))
			{
				return SDL_HITTEST_RESIZE_TOPRIGHT;
			}
			if ((bo && nearL) || (l && nearB))
			{
				return SDL_HITTEST_RESIZE_BOTTOMLEFT;
			}
			if ((bo && nearR) || (r && nearB))
			{
				return SDL_HITTEST_RESIZE_BOTTOMRIGHT;
			}
			if (t || bo || l || r)
			{
				return t ? SDL_HITTEST_RESIZE_TOP : bo ? SDL_HITTEST_RESIZE_BOTTOM : l ? SDL_HITTEST_RESIZE_LEFT : SDL_HITTEST_RESIZE_RIGHT;
			}
		}
		if (y < c.titleH)
		{
			const bool widget = std::any_of(c.noDrag.begin(), c.noDrag.end(), [&](const Rect &r) { return r.contains(x, y); });
			return widget || app->dialog.kind != Dialog::Kind::None ? SDL_HITTEST_NORMAL : SDL_HITTEST_DRAGGABLE;
		}
		return SDL_HITTEST_NORMAL;
	}

	bool saveScreenshot(SDL_Renderer *r, const std::string &path)
	{
		SDL_Surface *s = SDL_RenderReadPixels(r, nullptr);
		SDL_Surface *rgba = s ? SDL_ConvertSurface(s, SDL_PIXELFORMAT_ABGR8888) : nullptr;
		SDL_DestroySurface(s);
		const bool ok = rgba && stbi_write_png(path.c_str(), rgba->w, rgba->h, 4, rgba->pixels, rgba->pitch) != 0;
		SDL_DestroySurface(rgba);
		return ok;
	}

	// mouse and keyboard played from a file, one step per frame
	class Automation
	{
		public:
			bool load(const std::string &path)
			{
				const auto file = readFile(path);
				if (!file)
				{
					return false;
				}
				for (const std::string &line : split(std::string(file->begin(), file->end()), '\n'))
				{
					if (trim(line).empty() || line[0] == '#')
					{
						continue;
					}
					const auto w = split(trim(line), ' ');
					const auto num = [&](size_t i)
					{
						return i < w.size() ? float(std::atof(w[i].c_str())) : 0.f;
					};
					const std::string rest = line.find(' ') == std::string::npos ? "" : trim(line.substr(line.find(' ') + 1));
					if (w[0] == "click" || w[0] == "dblclick" || w[0] == "rclick")
					{
						const int b = w[0] == "rclick" ? 2 : 0;
						move(num(1), num(2));
						press(b, 1);
						if (w[0] == "dblclick")
						{
							press(b, 2);
						}
					}
					else if (w[0] == "move")
					{
						move(num(1), num(2));
					}
					else if (w[0] == "drag")
					{
						move(num(1), num(2));
						m_steps.push_back([](Input &in)
						{
							in.down[0] = in.pressed[0] = true;
							in.clicks = 1;
						});
						for (int i = 1; i <= 10; ++i)
						{
							move(num(1) + (num(3) - num(1)) * float(i) / 10, num(2) + (num(4) - num(2)) * float(i) / 10);
						}
						m_steps.push_back([](Input &in)
						{
							in.down[0] = false;
							in.released[0] = true;
						});
					}
					else if (w[0] == "wheel")
					{
						m_steps.push_back([n = num(1)](Input &in) { in.wheelY = n; });
					}
					else if (w[0] == "text")
					{
						m_steps.push_back([rest](Input &in) { in.text = rest; });
					}
					else if (w[0] == "key" || w[0] == "mods")
					{
						std::string name = rest;
						SDL_Keymod mods = SDL_KMOD_NONE;
						const std::pair<const char *, SDL_Keymod> prefixes[] = {{"ctrl+", SDL_KMOD_LCTRL}, {"shift+", SDL_KMOD_LSHIFT}, {"alt+", SDL_KMOD_LALT}};
						for (const auto &[prefix, mod] : prefixes)
						{
							if (startsWith(toLower(name), prefix))
							{
								name = name.substr(std::string(prefix).size());
								mods |= mod;
							}
						}
						if (w[0] == "mods") // held until the next "mods"
						{
							m_steps.push_back([this, mods](Input &) { m_mods = mods; });
						}
						else
						{
							m_steps.push_back([this, mods, key = SDL_GetKeyFromName(name.c_str())](Input &in)
							{
								in.keys.push_back(key);
								m_once = mods;
							});
						}
					}
					else if (w[0] == "wait")
					{
						m_steps.push_back([this, ms = num(1)](Input &) { m_until = SDL_GetTicks() + Uint64(ms); });
					}
					else if (w[0] == "shot")
					{
						m_steps.push_back([this, rest](Input &) { shot = rest; });
					}
					else if (w[0] == "quit")
					{
						m_steps.push_back([this](Input &) { quit = true; });
					}
					else
					{
						std::fprintf(stderr, "unknown step: %s\n", line.c_str());
						return false;
					}
				}
				m_on = true;
				return true;
			}

			bool on() const { return m_on; }
			void step(Input &in)
			{
				shot.clear();
				m_once = SDL_KMOD_NONE;
				if (!m_steps.empty() && SDL_GetTicks() >= m_until)
				{
					const auto s = std::move(m_steps.front());
					m_steps.pop_front();
					s(in);
				}
				in.mods = m_mods | m_once;
			}
			std::string shot;
			bool quit = false;

		private:
			void move(float x, float y)
			{
				m_steps.push_back([x, y](Input &in)
				{
					in.mx = x;
					in.my = y;
					in.moved = true;
				});
			}
			void press(int b, int clicks)
			{
				m_steps.push_back([b, clicks](Input &in)
				{
					in.down[b] = in.pressed[b] = true;
					in.clicks = clicks;
				});
				m_steps.push_back([b](Input &in)
				{
					in.down[b] = false;
					in.released[b] = true;
				});
			}
			std::deque<std::function<void(Input &)>> m_steps;
			Uint64 m_until = 0;
			SDL_Keymod m_mods = SDL_KMOD_NONE, m_once = SDL_KMOD_NONE;
			bool m_on = false;
	};

	int run(const Options &opt)
	{
		SDL_SetAppMetadata(kAppName, MP_VERSION, "music-player");
		SDL_SetHint(SDL_HINT_VIDEO_WAYLAND_PREFER_LIBDECOR, "0");
		SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "1");
#ifdef __ANDROID__
		SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE, "0"); // the player runs on without a window, PlaybackService keeps the process
		SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
		SDL_SetHint(SDL_HINT_ANDROID_LOW_LATENCY_AUDIO, "0"); // larger steps save the battery
		SDL_SetHint(SDL_HINT_RENDER_DRIVER, "opengles2");
#endif
		if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS))
		{
			std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
			return 1;
		}
		const Dirs dirs = findDirs(opt);
		log::init(dirs.data);
		log::setDebug(SDL_getenv("MP_DEBUG") != nullptr);
		av_log_set_level(SDL_getenv("MP_DEBUG") ? AV_LOG_WARNING : AV_LOG_QUIET);

		Settings early;
		early.load(joinPath(dirs.config, "settings.json"));
		if (!opt.music.empty())
		{
			std::error_code ec;
			early.musicDir = pathToUtf8(std::filesystem::absolute(u8path(opt.music), ec));
			early.save();
		}
		SDL_Window *window = SDL_CreateWindow(kAppName, opt.width ? opt.width : early.windowW, opt.height ? opt.height : early.windowH, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN | (opt.touch ? 0 : SDL_WINDOW_BORDERLESS));
		if (!window)
		{
			log::error("app", std::string("cannot create window: ") + SDL_GetError());
			return 1;
		}
		if (SDL_Surface *icon = createAppIconSurface(256))
		{
			SDL_SetWindowIcon(window, icon);
			SDL_DestroySurface(icon);
		}
		if (!opt.touch)
		{
			SDL_SetWindowMinimumSize(window, 720, 480);
		}
		SDL_Renderer *renderer = SDL_CreateRenderer(window, nullptr);
		if (!renderer)
		{
			log::error("app", std::string("cannot create renderer: ") + SDL_GetError());
			return 1;
		}
		const bool vsync = SDL_SetRenderVSync(renderer, 1);
		log::info("app", std::string("Music Player ") + MP_VERSION + ", " + SDL_GetCurrentVideoDriver() + ", " + SDL_GetRendererName(renderer));

		{
			Gfx gfx;
			if (!gfx.init(renderer))
			{
				log::error("app", "cannot load fonts");
				return 1;
			}
			Ui ui(gfx);
			ui.touch = opt.touch;
#ifdef __ANDROID__
			ui.onLongPress = [] { android::haptic(); };
#endif
			Automation robot;
			if (!opt.automate.empty() && !robot.load(opt.automate))
			{
				return 2;
			}
			const Uint32 wakeEvent = SDL_RegisterEvents(1);
			MainQueue::setWakeUp([wakeEvent]
			{
				SDL_Event e{};
				e.type = wakeEvent;
				SDL_PushEvent(&e);
			});
			App app(window, renderer, dirs.data, dirs.config, dirs.cache);
			app.touch = opt.touch;
			std::string error;
			if (!app.init(&error))
			{
				log::error("app", "cannot open the library: " + error);
				SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, kAppName, ("Cannot open the library:\n" + error).c_str(), window);
				return 1;
			}
			HitContext hit{&app};
			if (!opt.touch)
			{
				SDL_SetWindowHitTest(window, hitTest, &hit);
			}
			if (early.windowMaximized && !opt.width)
			{
				SDL_MaximizeWindow(window);
			}
			SDL_ShowWindow(window);

			std::map<SDL_SystemCursor, SDL_Cursor *> cursors;
			bool dirty = true, textInput = false, backPressed = false;
			Uint64 last = SDL_GetTicksNS();
			Input in;
			in.touch = opt.touch;
			SDL_Point origin{}; // the part of a phone screen without system bars starts here
			while (!app.quitting())
			{
				SDL_Event e;
				const Uint64 sinceMs = (SDL_GetTicksNS() - last) / 1'000'000;
				const bool visible = !(SDL_GetWindowFlags(window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED | SDL_WINDOW_HIDDEN));
				// an animation draws right away and vsync paces it, otherwise sleep until something is due
				double due = dirty ? 0 : ui.nextFrame();
				if (robot.on())
				{
					due = 0.01;
				}
				else if (!visible)
				{
					due = app.player->playing() ? 20 : 60;
				}
				const int waitMs = int(std::clamp(due * 1000 - double(sinceMs), due > 0 ? 1.0 : vsync ? 0.0 : std::max(0.0, 16.0 - double(sinceMs)), 60000.0));
				if (SDL_WaitEventTimeout(&e, waitMs))
				{
					const float k = SDL_GetWindowPixelDensity(window) / std::max(0.1f, SDL_GetWindowDisplayScale(window));
					do
					{
						dirty = true;
						switch (e.type)
						{
							case SDL_EVENT_QUIT:
							case SDL_EVENT_WINDOW_CLOSE_REQUESTED: app.requestQuit(); break;
							case SDL_EVENT_MOUSE_MOTION:
								in.mx = e.motion.x * k - float(origin.x);
								in.my = e.motion.y * k - float(origin.y);
								in.moved = true;
								in.touch = opt.touch || e.motion.which == SDL_TOUCH_MOUSEID;
								break;
							case SDL_EVENT_WINDOW_MOUSE_LEAVE:
								if (!in.down[0] && !in.down[1] && !in.down[2])
								{
									in.mx = in.my = -1e6f;
								}
								break;
							case SDL_EVENT_MOUSE_BUTTON_DOWN:
							case SDL_EVENT_MOUSE_BUTTON_UP:
							{
								in.mx = e.button.x * k - float(origin.x);
								in.my = e.button.y * k - float(origin.y);
								in.touch = opt.touch || e.button.which == SDL_TOUCH_MOUSEID;
								if (e.button.button == SDL_BUTTON_X1 || e.button.button == SDL_BUTTON_X2)
								{
									if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN)
									{
										e.button.button == SDL_BUTTON_X1 ? app.back() : app.forward();
									}
									break;
								}
								const int b = e.button.button == SDL_BUTTON_LEFT ? 0 : e.button.button == SDL_BUTTON_RIGHT ? 2 : 1;
								in.down[b] = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
								(in.down[b] ? in.pressed : in.released)[b] = true;
								in.clicks = in.down[b] ? e.button.clicks : in.clicks;
							}
							break;
							case SDL_EVENT_MOUSE_WHEEL:
								in.wheelY += e.wheel.y;
								in.wheelPrecise = e.wheel.y != std::floor(e.wheel.y);
								break;
							case SDL_EVENT_TEXT_INPUT: in.text += e.text.text; break;
							case SDL_EVENT_KEY_DOWN:
								if (e.key.key == SDLK_AC_BACK)
								{
									backPressed = true;
									break;
								}
								// holding Space must not flicker between play and pause
								if (!e.key.repeat || e.key.key != SDLK_SPACE)
								{
									in.keys.push_back(e.key.key);
								}
								break;
							case SDL_EVENT_AUDIO_DEVICE_ADDED: app.player->deviceAdded(); break;
							case SDL_EVENT_DID_ENTER_BACKGROUND: app.background(); break;
							case SDL_EVENT_DID_ENTER_FOREGROUND: app.foreground(); break;
							case SDL_EVENT_RENDER_TARGETS_RESET:
							case SDL_EVENT_RENDER_DEVICE_RESET:
								gfx.dropTextures();
								app.covers.dropTextures();
								break;
							default: break;
						}
					} while (SDL_PollEvent(&e));
				}
				MainQueue::drain();
				if (backPressed)
				{
					backPressed = false;
					if (!app.backPressed(ui))
					{
#ifdef __ANDROID__
						android::toBackground();
#endif
					}
				}
				if (!visible && !robot.on())
				{
					app.tick();
					last = SDL_GetTicksNS();
					in.pressed[0] = in.pressed[1] = in.pressed[2] = in.released[0] = in.released[1] = in.released[2] = false;
					in.keys.clear();
					in.text.clear();
					continue;
				}
				const Uint64 now = SDL_GetTicksNS();
				if (!dirty && !robot.on() && double(now - last) / 1e9 < ui.nextFrame())
				{
					continue;
				}
				dirty = false;
				const float dt = float(now - last) / 1e9f;
				last = now;
				in.mods = SDL_GetModState(); // also when pressed before the window got the focus
				if (robot.on())
				{
					robot.step(in);
				}

				int pw, ph;
				SDL_GetCurrentRenderOutputSize(renderer, &pw, &ph);
				const float scale = std::max(0.1f, SDL_GetWindowDisplayScale(window));
				gfx.setScale(scale);
				SDL_Rect inner{0, 0, pw, ph}; // in pixels
				if (opt.touch)
				{
					SDL_GetWindowSafeArea(window, &inner); // window units are pixels on Android
				}
				// whole units, so that text stays sharp
				origin = {int(std::ceil(float(inner.x) / scale)), int(std::ceil(float(inner.y) / scale))};
				const SDL_Rect area{origin.x, origin.y, int(float(inner.x + inner.w) / scale) - origin.x, int(float(inner.y + inner.h) / scale) - origin.y};
				if (opt.touch)
				{
					SDL_SetRenderViewport(renderer, &area);
				}
				ui.begin(in, opt.touch ? float(area.w) : float(pw) / scale, opt.touch ? float(area.h) : float(ph) / scale, dt);
				app.frame(ui);
				ui.end();
				if (opt.touch)
				{
					// behind the system bars
					SDL_SetRenderViewport(renderer, nullptr);
					const float w = float(pw) / scale, h = float(ph) / scale, right = float(area.x + area.w), bottom = float(area.y + area.h);
					gfx.fillRect({0, 0, w, float(area.y)}, app.chrome.top);
					gfx.fillRect({0, float(area.y), float(area.x), h}, app.chrome.top);
					gfx.fillRect({right, float(area.y), w - right, h}, app.chrome.top);
					gfx.fillRect({0, bottom, w, h - bottom}, app.chrome.bottom);
				}
				app.chrome.scrollbars = ui.scrollbars();
				if (!robot.shot.empty())
				{
					if (!saveScreenshot(renderer, robot.shot))
					{
						std::fprintf(stderr, "cannot save %s\n", robot.shot.c_str());
					}
				}
				if (robot.quit)
				{
					app.requestQuit();
				}
				const double workMs = double(SDL_GetTicksNS() - now) / 1e6;
				if (workMs > 100)
				{
					log::warn("perf", "slow frame: " + std::to_string(int(workMs)) + " ms");
				}
				SDL_RenderPresent(renderer);
				if (opt.touch && in.released[0])
				{
					in.mx = in.my = -1e6f; // no finger, nothing to hover
				}
				for (int b = 0; b < 3; ++b)
				{
					// the frame after a click shows its result
					dirty = dirty || in.pressed[b] || in.released[b];
					in.pressed[b] = in.released[b] = false;
				}
				dirty = dirty || !in.keys.empty();
				in.wheelY = 0;
				in.text.clear();
				in.keys.clear();
				in.moved = false;
				if (textInput && opt.touch && !robot.on() && !SDL_TextInputActive(window))
				{
					ui.blur(); // the keyboard was closed
					dirty = true;
				}

				float mx = 0, my = 0;
				SDL_GetMouseState(&mx, &my);
				const SDL_Point p{int(mx), int(my)};
				const SDL_HitTestResult edge = hitTest(window, &p, &hit);
				if (edge < SDL_HITTEST_RESIZE_TOPLEFT) // on an edge SDL shows its own resize cursor
				{
					SDL_Cursor *&c = cursors[ui.cursor()];
					c = c ? c : SDL_CreateSystemCursor(ui.cursor());
					SDL_SetCursor(c);
				}
				if (ui.textInputActive() != textInput)
				{
					textInput = ui.textInputActive();
					textInput ? SDL_StartTextInput(window) : SDL_StopTextInput(window);
				}
			}

			app.settings.windowMaximized = (SDL_GetWindowFlags(window) & SDL_WINDOW_MAXIMIZED) != 0;
			if (!app.settings.windowMaximized && !opt.width)
			{
				SDL_GetWindowSize(window, &app.settings.windowW, &app.settings.windowH);
			}
			SDL_HideWindow(window);
			SDL_SetWindowHitTest(window, nullptr, nullptr);
			app.shutdown();
			MainQueue::setWakeUp({});
			for (auto &[id, c] : cursors)
			{
				SDL_DestroyCursor(c);
			}
		}
		// results that came too late stay in the queue unread, their receivers are gone
		SDL_DestroyRenderer(renderer);
		SDL_DestroyWindow(window);
		return 0;
	}
}

int main(int argc, char **argv)
{
	const Options opt = parseArgs(argc, argv);
	if (opt.help || opt.version)
	{
		std::fputs(opt.version ? "Music Player " MP_VERSION "\n" : kHelp, stdout);
		return 0;
	}
	// a second start brings the running player to the front, two must not share one library
	if (opt.dataDir.empty() && MediaControls::raiseRunning())
	{
		return 0;
	}
	const int rc = run(opt);
	SDL_Quit();
	return rc;
}
