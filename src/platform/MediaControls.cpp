#include "platform/MediaControls.h"

#ifdef __ANDROID__
// see Android.cpp
#elif defined(__linux__)
#include "core/Log.h"
#include "core/Tasks.h"
#include "core/Util.h"
#include <dbus/dbus.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <set>
#include <thread>
#include <dlfcn.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

namespace mp
{
	namespace
	{
		constexpr const char *kName = "org.mpris.MediaPlayer2.musicplayer";
		constexpr const char *kPath = "/org/mpris/MediaPlayer2";
		constexpr const char *kRoot = "org.mpris.MediaPlayer2";
		constexpr const char *kPlayer = "org.mpris.MediaPlayer2.Player";
		constexpr const char *kProps = "org.freedesktop.DBus.Properties";
		constexpr const char *kNoTrack = "/org/mpris/MediaPlayer2/TrackList/NoTrack";

		// libdbus is opened at run time, a system without it only loses the media keys
		struct Bus
		{
#define MP_DBUS(X) \
	X(bus_get_private) \
	X(bus_request_name) \
	X(connection_close) \
	X(connection_flush) \
	X(connection_get_is_connected) \
	X(connection_get_unix_fd) \
	X(connection_pop_message) \
	X(connection_read_write) \
	X(connection_send) \
	X(connection_send_with_reply_and_block) \
	X(connection_set_exit_on_disconnect) \
	X(connection_unref) \
	X(error_free) \
	X(error_init) \
	X(error_is_set) \
	X(message_get_args) \
	X(message_get_interface) \
	X(message_get_member) \
	X(message_get_no_reply) \
	X(message_get_path) \
	X(message_get_type) \
	X(message_iter_append_basic) \
	X(message_iter_close_container) \
	X(message_iter_get_arg_type) \
	X(message_iter_get_basic) \
	X(message_iter_init) \
	X(message_iter_init_append) \
	X(message_iter_next) \
	X(message_iter_open_container) \
	X(message_iter_recurse) \
	X(message_new_error) \
	X(message_new_method_call) \
	X(message_new_method_return) \
	X(message_new_signal) \
	X(message_unref)
#define X(name) decltype(&::dbus_##name) name = nullptr;
			MP_DBUS(X)
#undef X
			bool ok = false;

			Bus()
			{
				void *lib = dlopen("libdbus-1.so.3", RTLD_NOW | RTLD_LOCAL);
				if (!lib)
				{
					return;
				}
				ok = true;
#define X(name) \
	name = reinterpret_cast<decltype(name)>(dlsym(lib, "dbus_" #name)); \
	ok = ok && name;
				MP_DBUS(X)
#undef X
			}
		};

		const Bus &bus()
		{
			static const Bus b;
			return b;
		}

		// message bodies: basic values, variants and a{sv} entries
		struct Writer
		{
			DBusMessageIter it{};

			void basic(int type, const void *v) { bus().message_iter_append_basic(&it, type, v); }
			void text(const std::string &s)
			{
				// libdbus aborts the process on invalid UTF-8
				const std::string safe = validUtf8(s) ? s : std::string("?");
				const char *p = safe.c_str();
				basic(DBUS_TYPE_STRING, &p);
			}
			void path(const char *p) { basic(DBUS_TYPE_OBJECT_PATH, &p); }

			template <typename Fn> void container(int type, const char *signature, Fn fill)
			{
				Writer inner;
				bus().message_iter_open_container(&it, type, signature, &inner.it);
				fill(inner);
				bus().message_iter_close_container(&it, &inner.it);
			}
			void variantText(const std::string &s)
			{
				container(DBUS_TYPE_VARIANT, "s", [&](Writer &w) { w.text(s); });
			}
			void variantBool(bool b)
			{
				const dbus_bool_t v = b;
				container(DBUS_TYPE_VARIANT, "b", [&](Writer &w) { w.basic(DBUS_TYPE_BOOLEAN, &v); });
			}
			void variantDouble(double v)
			{
				container(DBUS_TYPE_VARIANT, "d", [&](Writer &w) { w.basic(DBUS_TYPE_DOUBLE, &v); });
			}
			void variantInt64(dbus_int64_t v)
			{
				container(DBUS_TYPE_VARIANT, "x", [&](Writer &w) { w.basic(DBUS_TYPE_INT64, &v); });
			}
			void variantInt32(dbus_int32_t v)
			{
				container(DBUS_TYPE_VARIANT, "i", [&](Writer &w) { w.basic(DBUS_TYPE_INT32, &v); });
			}
			void variantList(const std::vector<std::string> &list)
			{
				container(DBUS_TYPE_VARIANT, "as", [&](Writer &w)
				{
					w.container(DBUS_TYPE_ARRAY, "s", [&](Writer &a)
					{
						for (const std::string &s : list)
						{
							a.text(s);
						}
					});
				});
			}
			template <typename Fn> void entry(const char *key, Fn value)
			{
				container(DBUS_TYPE_DICT_ENTRY, nullptr, [&](Writer &e)
				{
					e.text(key);
					value(e);
				});
			}
		};

		const char *kIntrospection = R"(<!DOCTYPE node PUBLIC "-//freedesktop//DTD D-BUS Object Introspection 1.0//EN" "http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd">
<node>
 <interface name="org.freedesktop.DBus.Introspectable"><method name="Introspect"><arg type="s" direction="out"/></method></interface>
 <interface name="org.freedesktop.DBus.Properties">
  <method name="Get"><arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="v" direction="out"/></method>
  <method name="GetAll"><arg type="s" direction="in"/><arg type="a{sv}" direction="out"/></method>
  <method name="Set"><arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="v" direction="in"/></method>
  <signal name="PropertiesChanged"><arg type="s"/><arg type="a{sv}"/><arg type="as"/></signal>
 </interface>
 <interface name="org.mpris.MediaPlayer2">
  <method name="Raise"/><method name="Quit"/>
  <property name="CanQuit" type="b" access="read"/><property name="CanRaise" type="b" access="read"/><property name="HasTrackList" type="b" access="read"/>
  <property name="Identity" type="s" access="read"/><property name="DesktopEntry" type="s" access="read"/>
  <property name="SupportedUriSchemes" type="as" access="read"/><property name="SupportedMimeTypes" type="as" access="read"/>
 </interface>
 <interface name="org.mpris.MediaPlayer2.Player">
  <method name="Next"/><method name="Previous"/><method name="Pause"/><method name="PlayPause"/><method name="Stop"/><method name="Play"/>
  <method name="Seek"><arg name="Offset" type="x" direction="in"/></method>
  <method name="SetPosition"><arg name="TrackId" type="o" direction="in"/><arg name="Position" type="x" direction="in"/></method>
  <method name="OpenUri"><arg name="Uri" type="s" direction="in"/></method>
  <signal name="Seeked"><arg name="Position" type="x"/></signal>
  <property name="PlaybackStatus" type="s" access="read"/><property name="LoopStatus" type="s" access="readwrite"/>
  <property name="Rate" type="d" access="readwrite"/><property name="MinimumRate" type="d" access="read"/><property name="MaximumRate" type="d" access="read"/>
  <property name="Shuffle" type="b" access="readwrite"/><property name="Metadata" type="a{sv}" access="read"/>
  <property name="Volume" type="d" access="readwrite"/>
  <property name="Position" type="x" access="read"><annotation name="org.freedesktop.DBus.Property.EmitsChangedSignal" value="false"/></property>
  <property name="CanGoNext" type="b" access="read"/><property name="CanGoPrevious" type="b" access="read"/>
  <property name="CanPlay" type="b" access="read"/><property name="CanPause" type="b" access="read"/>
  <property name="CanSeek" type="b" access="read"/><property name="CanControl" type="b" access="read"/>
 </interface>
</node>
)";

		const std::vector<std::string> kRootProps = {"CanQuit", "CanRaise", "HasTrackList", "Identity", "DesktopEntry", "SupportedUriSchemes", "SupportedMimeTypes"};
		const std::vector<std::string> kPlayerProps = {"PlaybackStatus", "LoopStatus", "Rate", "MinimumRate", "MaximumRate", "Shuffle", "Metadata", "Volume", "Position",
			"CanGoNext", "CanGoPrevious", "CanPlay", "CanPause", "CanSeek", "CanControl"};
	}

	struct MediaControls::Impl
	{
		Actions actions;
		DBusConnection *conn = nullptr;
		int wake = -1;
		std::atomic<bool> quit{false};
		std::mutex mutex;
		MediaState state; // position is from the time below
		std::chrono::steady_clock::time_point positionAt;
		std::set<std::string> dirty; // properties to announce
		double seekedTo = -1;
		std::thread thread;

		double position() const
		{
			double p = state.position;
			if (state.playing)
			{
				p += std::chrono::duration<double>(std::chrono::steady_clock::now() - positionAt).count();
			}
			return state.duration > 0 ? std::min(p, state.duration) : p;
		}

		static dbus_int64_t micros(double sec) { return dbus_int64_t(std::llround(sec * 1e6)); }
		std::string trackPath() const { return state.song ? "/org/musicplayer/track/" + std::to_string(state.song) : kNoTrack; }

		void metadata(Writer &v) const
		{
			v.container(DBUS_TYPE_VARIANT, "a{sv}", [&](Writer &w)
			{
				w.container(DBUS_TYPE_ARRAY, "{sv}", [&](Writer &m)
				{
					m.entry("mpris:trackid", [&](Writer &e)
					{
						e.container(DBUS_TYPE_VARIANT, "o", [&](Writer &p) { p.path(trackPath().c_str()); });
					});
					if (!state.song)
					{
						return;
					}
					m.entry("mpris:length", [&](Writer &e) { e.variantInt64(micros(state.duration)); });
					m.entry("xesam:title", [&](Writer &e) { e.variantText(state.title); });
					m.entry("xesam:album", [&](Writer &e) { e.variantText(state.album); });
					m.entry("xesam:artist", [&](Writer &e) { e.variantList(state.artists); });
					m.entry("xesam:albumArtist", [&](Writer &e) { e.variantList({state.albumArtist}); });
					if (state.trackNumber > 0)
					{
						m.entry("xesam:trackNumber", [&](Writer &e) { e.variantInt32(state.trackNumber); });
					}
					if (!state.coverFile.empty())
					{
						m.entry("mpris:artUrl", [&](Writer &e) { e.variantText("file://" + percentEncode(state.coverFile)); });
					}
				});
			});
		}

		// one property as a variant, false when there is none of that name
		bool property(Writer &w, const std::string &name) const
		{
			static const char *loop[] = {"None", "Playlist", "Track"};
			if (name == "CanQuit" || name == "CanRaise" || name == "CanControl")
			{
				w.variantBool(true);
			}
			else if (name == "HasTrackList")
			{
				w.variantBool(false);
			}
			else if (name == "Identity")
			{
				w.variantText("Music Player");
			}
			else if (name == "DesktopEntry")
			{
				w.variantText("music-player");
			}
			else if (name == "SupportedUriSchemes" || name == "SupportedMimeTypes")
			{
				w.variantList({});
			}
			else if (name == "PlaybackStatus")
			{
				w.variantText(!state.song ? "Stopped" : state.playing ? "Playing" : "Paused");
			}
			else if (name == "LoopStatus")
			{
				w.variantText(loop[state.repeat]);
			}
			else if (name == "Rate" || name == "MinimumRate" || name == "MaximumRate")
			{
				w.variantDouble(1.0);
			}
			else if (name == "Shuffle")
			{
				w.variantBool(state.shuffle);
			}
			else if (name == "Metadata")
			{
				metadata(w);
			}
			else if (name == "Volume")
			{
				w.variantDouble(state.volume);
			}
			else if (name == "Position")
			{
				w.variantInt64(micros(position()));
			}
			else if (name == "CanGoNext")
			{
				w.variantBool(state.canNext);
			}
			else if (name == "CanGoPrevious")
			{
				w.variantBool(state.canPrevious);
			}
			else if (name == "CanPlay" || name == "CanPause" || name == "CanSeek")
			{
				w.variantBool(state.song != 0);
			}
			else
			{
				return false;
			}
			return true;
		}

		void send(DBusMessage *m) const
		{
			if (m)
			{
				bus().connection_send(conn, m, nullptr);
				bus().message_unref(m);
			}
		}

		void announce()
		{
			std::set<std::string> names;
			double seeked;
			{
				const std::lock_guard l(mutex);
				names.swap(dirty);
				seeked = seekedTo;
				seekedTo = -1;
				if (!names.empty())
				{
					DBusMessage *m = bus().message_new_signal(kPath, kProps, "PropertiesChanged");
					Writer w;
					bus().message_iter_init_append(m, &w.it);
					w.text(kPlayer);
					w.container(DBUS_TYPE_ARRAY, "{sv}", [&](Writer &a)
					{
						for (const std::string &n : names)
						{
							a.entry(n.c_str(), [&](Writer &e) { property(e, n); });
						}
					});
					w.container(DBUS_TYPE_ARRAY, "s", [](Writer &) {});
					send(m);
				}
			}
			if (seeked >= 0)
			{
				DBusMessage *m = bus().message_new_signal(kPath, kPlayer, "Seeked");
				Writer w;
				bus().message_iter_init_append(m, &w.it);
				const dbus_int64_t us = micros(seeked);
				w.basic(DBUS_TYPE_INT64, &us);
				send(m);
			}
		}

		void set(const std::string &name, DBusMessageIter *v) const
		{
			const int type = bus().message_iter_get_arg_type(v);
			if (name == "Volume" && type == DBUS_TYPE_DOUBLE)
			{
				double d = 0;
				bus().message_iter_get_basic(v, &d);
				MainQueue::post([f = actions.volume, d] { f(d); });
			}
			else if (name == "Shuffle" && type == DBUS_TYPE_BOOLEAN)
			{
				dbus_bool_t b = 0;
				bus().message_iter_get_basic(v, &b);
				MainQueue::post([f = actions.shuffle, on = b != 0] { f(on); });
			}
			else if (name == "LoopStatus" && type == DBUS_TYPE_STRING)
			{
				const char *s = "";
				bus().message_iter_get_basic(v, &s);
				const std::string mode = s;
				MainQueue::post([f = actions.repeat, r = mode == "Track" ? 2 : mode == "Playlist" ? 1 : 0] { f(r); });
			}
		}

		void handle(DBusMessage *m)
		{
			if (bus().message_get_type(m) != DBUS_MESSAGE_TYPE_METHOD_CALL)
			{
				return;
			}
			auto str = [](const char *s)
			{
				return std::string(s ? s : "");
			};
			const std::string iface = str(bus().message_get_interface(m)), member = str(bus().message_get_member(m)), path = str(bus().message_get_path(m));
			auto fail = [&](const char *name, const std::string &text)
			{
				if (!bus().message_get_no_reply(m))
				{
					send(bus().message_new_error(m, name, text.c_str()));
				}
			};
			auto reply = [&](auto fill)
			{
				if (bus().message_get_no_reply(m))
				{
					return;
				}
				DBusMessage *r = bus().message_new_method_return(m);
				Writer w;
				bus().message_iter_init_append(r, &w.it);
				fill(w);
				send(r);
			};
			auto done = [&]
			{
				reply([](Writer &) {});
			};
			if (iface == "org.freedesktop.DBus.Peer" && member == "Ping")
			{
				done();
				return;
			}
			if (path != kPath)
			{
				fail(DBUS_ERROR_UNKNOWN_OBJECT, "no such object");
				return;
			}
			if (iface == "org.freedesktop.DBus.Introspectable")
			{
				reply([](Writer &w) { w.text(kIntrospection); });
				return;
			}
			if (iface == kProps)
			{
				DBusMessageIter it{};
				std::string target, name;
				auto readText = [&](std::string &out)
				{
					if (bus().message_iter_get_arg_type(&it) == DBUS_TYPE_STRING)
					{
						const char *s = "";
						bus().message_iter_get_basic(&it, &s);
						out = s;
						bus().message_iter_next(&it);
					}
				};
				if (bus().message_iter_init(m, &it))
				{
					readText(target);
					readText(name);
				}
				const auto &names = target == kRoot ? kRootProps : kPlayerProps;
				if (target != kRoot && target != kPlayer)
				{
					fail(DBUS_ERROR_UNKNOWN_INTERFACE, "no such interface");
				}
				else if (member == "GetAll")
				{
					const std::lock_guard l(mutex);
					reply([&](Writer &w)
					{
						w.container(DBUS_TYPE_ARRAY, "{sv}", [&](Writer &a)
						{
							for (const std::string &n : names)
							{
								a.entry(n.c_str(), [&](Writer &e) { property(e, n); });
							}
						});
					});
				}
				else if (std::find(names.begin(), names.end(), name) == names.end())
				{
					fail(DBUS_ERROR_UNKNOWN_PROPERTY, "no such property");
				}
				else if (member == "Get")
				{
					const std::lock_guard l(mutex);
					reply([&](Writer &w) { property(w, name); });
				}
				else if (member == "Set" && bus().message_iter_get_arg_type(&it) == DBUS_TYPE_VARIANT)
				{
					DBusMessageIter v{};
					bus().message_iter_recurse(&it, &v);
					set(name, &v);
					done();
				}
				else
				{
					fail(DBUS_ERROR_INVALID_ARGS, "bad arguments");
				}
				return;
			}
			if (iface == kRoot && (member == "Raise" || member == "Quit"))
			{
				MainQueue::post(member == "Raise" ? actions.raise : actions.quit);
				done();
				return;
			}
			if (iface == kPlayer)
			{
				const std::pair<const char *, std::function<void()> *> simple[] = {{"Next", &actions.next}, {"Previous", &actions.previous}, {"Pause", &actions.pause},
					{"PlayPause", &actions.toggle}, {"Stop", &actions.stop}, {"Play", &actions.play}};
				for (const auto &[name, action] : simple)
				{
					if (member == name)
					{
						MainQueue::post(*action);
						done();
						return;
					}
				}
				if (member == "Seek")
				{
					dbus_int64_t us = 0;
					if (bus().message_get_args(m, nullptr, DBUS_TYPE_INT64, &us, DBUS_TYPE_INVALID))
					{
						MainQueue::post([f = actions.seekBy, us] { f(double(us) / 1e6); });
						done();
						return;
					}
					fail(DBUS_ERROR_INVALID_ARGS, "bad arguments");
					return;
				}
				if (member == "SetPosition")
				{
					dbus_int64_t us = 0;
					const char *track = "";
					if (!bus().message_get_args(m, nullptr, DBUS_TYPE_OBJECT_PATH, &track, DBUS_TYPE_INT64, &us, DBUS_TYPE_INVALID))
					{
						fail(DBUS_ERROR_INVALID_ARGS, "bad arguments");
						return;
					}
					bool current;
					{
						const std::lock_guard l(mutex);
						current = trackPath() == track && us >= 0 && us <= micros(state.duration); // the rules of the specification
					}
					if (current)
					{
						MainQueue::post([f = actions.seekTo, us] { f(double(us) / 1e6); });
					}
					done();
					return;
				}
				if (member == "OpenUri")
				{
					fail(DBUS_ERROR_NOT_SUPPORTED, "only songs from the library can be played");
					return;
				}
			}
			fail(DBUS_ERROR_UNKNOWN_METHOD, "no such method");
		}

		void run()
		{
			int fd = -1;
			bus().connection_get_unix_fd(conn, &fd);
			while (!quit)
			{
				announce();
				bus().connection_read_write(conn, 0);
				while (DBusMessage *m = bus().connection_pop_message(conn))
				{
					handle(m);
					bus().message_unref(m);
				}
				bus().connection_flush(conn);
				if (!bus().connection_get_is_connected(conn))
				{
					log::warn("mpris", "the session bus is gone, media keys do not work any more");
					return;
				}
				pollfd fds[2] = {{fd, POLLIN, 0}, {wake, POLLIN, 0}};
				::poll(fds, 2, -1);
				if (fds[1].revents)
				{
					uint64_t n = 0;
					[[maybe_unused]] const ssize_t got = ::read(wake, &n, sizeof n);
				}
			}
		}

		void notify() const
		{
			const uint64_t one = 1;
			[[maybe_unused]] const ssize_t put = ::write(wake, &one, sizeof one);
		}
	};

	namespace
	{
		DBusConnection *connect()
		{
			if (!bus().ok)
			{
				log::info("mpris", "libdbus is not installed, media keys are off");
				return nullptr;
			}
			DBusConnection *c = bus().bus_get_private(DBUS_BUS_SESSION, nullptr);
			if (!c)
			{
				log::info("mpris", "no session bus, media keys are off");
				return nullptr;
			}
			bus().connection_set_exit_on_disconnect(c, FALSE);
			return c;
		}

		void disconnect(DBusConnection *c)
		{
			bus().connection_close(c);
			bus().connection_unref(c);
		}
	}

	MediaControls::MediaControls(Actions actions): m_impl(std::make_unique<Impl>())
	{
		m_impl->actions = std::move(actions);
		m_impl->positionAt = std::chrono::steady_clock::now();
		m_impl->conn = connect();
		if (!m_impl->conn)
		{
			return;
		}
		// a second player (other --data-dir) gets its own name
		if (bus().bus_request_name(m_impl->conn, kName, DBUS_NAME_FLAG_DO_NOT_QUEUE, nullptr) != DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER)
		{
			const std::string own = std::string(kName) + ".instance" + std::to_string(::getpid());
			bus().bus_request_name(m_impl->conn, own.c_str(), DBUS_NAME_FLAG_DO_NOT_QUEUE, nullptr);
		}
		m_impl->wake = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
		m_impl->thread = std::thread([this] { m_impl->run(); });
	}

	MediaControls::~MediaControls()
	{
		if (m_impl->thread.joinable())
		{
			m_impl->quit = true;
			m_impl->notify();
			m_impl->thread.join();
			::close(m_impl->wake);
		}
		if (m_impl->conn)
		{
			disconnect(m_impl->conn);
		}
	}

	void MediaControls::update(const MediaState &s)
	{
		if (!m_impl->thread.joinable())
		{
			return;
		}
		{
			const std::lock_guard l(m_impl->mutex);
			const MediaState &o = m_impl->state;
			auto mark = [&](bool different, std::initializer_list<const char *> names)
			{
				if (different)
				{
					m_impl->dirty.insert(names.begin(), names.end());
				}
			};
			mark(s.song != o.song, {"CanPlay", "CanPause", "CanSeek", "PlaybackStatus"});
			mark(s.song != o.song || s.title != o.title || s.album != o.album || s.artists != o.artists || s.coverFile != o.coverFile || s.duration != o.duration, {"Metadata"});
			mark(s.playing != o.playing, {"PlaybackStatus"});
			mark(s.repeat != o.repeat, {"LoopStatus"});
			mark(s.shuffle != o.shuffle, {"Shuffle"});
			mark(s.volume != o.volume, {"Volume"});
			mark(s.canNext != o.canNext, {"CanGoNext"});
			mark(s.canPrevious != o.canPrevious, {"CanGoPrevious"});
			m_impl->state = s;
			m_impl->positionAt = std::chrono::steady_clock::now();
		}
		m_impl->notify();
	}

	void MediaControls::seeked(double position)
	{
		if (!m_impl->thread.joinable())
		{
			return;
		}
		{
			const std::lock_guard l(m_impl->mutex);
			m_impl->state.position = position;
			m_impl->positionAt = std::chrono::steady_clock::now();
			m_impl->seekedTo = position;
		}
		m_impl->notify();
	}

	bool MediaControls::raiseRunning()
	{
		if (!bus().ok)
		{
			return false;
		}
		DBusConnection *c = bus().bus_get_private(DBUS_BUS_SESSION, nullptr);
		if (!c)
		{
			return false;
		}
		bus().connection_set_exit_on_disconnect(c, FALSE);
		DBusMessage *m = bus().message_new_method_call(kName, kPath, kRoot, "Raise");
		DBusMessage *r = bus().connection_send_with_reply_and_block(c, m, 1500, nullptr);
		bus().message_unref(m);
		const bool ok = r != nullptr;
		if (r)
		{
			bus().message_unref(r);
		}
		disconnect(c);
		return ok;
	}
}

#else

namespace mp
{
	struct MediaControls::Impl
	{
	};
	MediaControls::MediaControls(Actions): m_impl(std::make_unique<Impl>()) {}
	MediaControls::~MediaControls() = default;
	void MediaControls::update(const MediaState &) {}
	void MediaControls::seeked(double) {}
	bool MediaControls::raiseRunning() { return false; }
}

#endif
