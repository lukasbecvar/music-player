#ifdef __ANDROID__
#include "platform/Android.h"
#include "core/Tasks.h"
#include "platform/MediaControls.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_system.h>
#include <jni.h>
#include <memory>
#include <utility>

namespace mp
{
	namespace
	{
		android::Picked g_picked;
		const MediaControls::Actions *g_actions = nullptr;

		jbyteArray toJava(JNIEnv *env, const std::string &s)
		{
			jbyteArray a = env->NewByteArray(jsize(s.size()));
			env->SetByteArrayRegion(a, 0, jsize(s.size()), reinterpret_cast<const jbyte *>(s.data()));
			return a;
		}

		std::string fromJava(JNIEnv *env, jbyteArray a)
		{
			std::string s(a ? size_t(env->GetArrayLength(a)) : 0, '\0');
			if (!s.empty())
			{
				env->GetByteArrayRegion(a, 0, jsize(s.size()), reinterpret_cast<jbyte *>(s.data()));
			}
			return s;
		}

		// a method of the activity, local references are freed at the end
		class Call
		{
			public:
				Call(const char *name, const char *signature): env(static_cast<JNIEnv *>(SDL_GetAndroidJNIEnv()))
				{
					env->PushLocalFrame(16);
					activity = static_cast<jobject>(SDL_GetAndroidActivity());
					method = activity ? env->GetMethodID(env->GetObjectClass(activity), name, signature) : nullptr;
				}
				~Call()
				{
					if (env->ExceptionCheck())
					{
						env->ExceptionDescribe();
						env->ExceptionClear();
					}
					env->PopLocalFrame(nullptr);
				}
				Call(const Call &) = delete;
				Call &operator=(const Call &) = delete;
				JNIEnv *env;
				jobject activity = nullptr;
				jmethodID method = nullptr;
		};

		void callVoid(const char *name)
		{
			const Call c(name, "()V");
			if (c.method)
			{
				c.env->CallVoidMethod(c.activity, c.method);
			}
		}

		const char *musicPermission()
		{
			return SDL_GetAndroidSDKVersion() >= 33 ? "android.permission.READ_MEDIA_AUDIO" : "android.permission.READ_EXTERNAL_STORAGE";
		}
	}

	namespace android
	{
		void pick(Pick kind, const std::string &name, Picked done)
		{
			g_picked = std::move(done);
			const Call c("pick", "(I[B)V");
			if (c.method)
			{
				c.env->CallVoidMethod(c.activity, c.method, jint(kind), toJava(c.env, name));
			}
		}

		std::string displayName(const std::string &uri)
		{
			const Call c("displayName", "([B)[B");
			return c.method ? fromJava(c.env, static_cast<jbyteArray>(c.env->CallObjectMethod(c.activity, c.method, toJava(c.env, uri)))) : std::string();
		}

		std::string storage()
		{
			const Call c("storage", "()[B");
			return c.method ? fromJava(c.env, static_cast<jbyteArray>(c.env->CallObjectMethod(c.activity, c.method))) : std::string();
		}

		bool musicAccess()
		{
			const Call c("checkSelfPermission", "(Ljava/lang/String;)I");
			return c.method && c.env->CallIntMethod(c.activity, c.method, c.env->NewStringUTF(musicPermission())) == 0;
		}

		void askMusicAccess(std::function<void(bool)> done)
		{
			auto keep = std::make_unique<std::function<void(bool)>>(std::move(done));
			const auto answer = [](void *data, const char *, bool granted)
			{
				const std::unique_ptr<std::function<void(bool)>> fn(static_cast<std::function<void(bool)> *>(data));
				MainQueue::post([fn = *fn, granted] { fn(granted); });
			};
			if (SDL_RequestAndroidPermission(musicPermission(), answer, keep.get()))
			{
				keep.release();
			}
		}

		void openSettings() { callVoid("openSettings"); }
		void toBackground() { callVoid("toBackground"); }
		void haptic() { callVoid("haptic"); }
	}

	// lock screen, notification and headphones, see PlaybackService.java
	struct MediaControls::Impl
	{
		Actions actions;
		MediaState state;

		void send() const
		{
			std::string artist;
			for (const std::string &a : state.artists)
			{
				artist += (artist.empty() ? "" : ", ") + a;
			}
			const Call c("updateMedia", "([B[B[B[BJJZZZZ)V");
			if (c.method)
			{
				JNIEnv *env = c.env;
				env->CallVoidMethod(c.activity, c.method, toJava(env, state.title), toJava(env, artist), toJava(env, state.album), toJava(env, state.coverFile),
					jlong(state.duration * 1000), jlong(state.position * 1000), jboolean(state.song != 0), jboolean(state.playing), jboolean(state.canNext), jboolean(state.canPrevious));
			}
		}
	};

	MediaControls::MediaControls(Actions actions): m_impl(std::make_unique<Impl>())
	{
		m_impl->actions = std::move(actions);
		g_actions = &m_impl->actions;
	}

	MediaControls::~MediaControls()
	{
		g_actions = nullptr;
	}

	void MediaControls::update(const MediaState &s)
	{
		m_impl->state = s;
		m_impl->send();
	}

	void MediaControls::seeked(double position)
	{
		m_impl->state.position = position;
		m_impl->send();
	}

	bool MediaControls::raiseRunning() { return false; }
}

extern "C"
{
	JNIEXPORT void JNICALL Java_app_musicplayer_MainActivity_nativeWake(JNIEnv *, jclass)
	{
		mp::MainQueue::post([] {});
	}

	JNIEXPORT void JNICALL Java_app_musicplayer_MainActivity_nativePicked(JNIEnv *env, jclass, jint, jobjectArray values, jboolean failed)
	{
		std::vector<std::string> out;
		for (jsize i = 0; i < env->GetArrayLength(values); ++i)
		{
			auto item = static_cast<jbyteArray>(env->GetObjectArrayElement(values, i));
			out.push_back(mp::fromJava(env, item));
			env->DeleteLocalRef(item);
		}
		mp::MainQueue::post([out, failed]
		{
			if (const auto done = std::exchange(mp::g_picked, {}))
			{
				done(out, failed != 0);
			}
		});
	}

	JNIEXPORT void JNICALL Java_app_musicplayer_PlaybackService_nativeMedia(JNIEnv *, jclass, jint action, jlong value)
	{
		mp::MainQueue::post([action, value]
		{
			if (!mp::g_actions)
			{
				return;
			}
			const mp::MediaControls::Actions &a = *mp::g_actions;
			switch (action)
			{
				case 0: a.play(); break;
				case 1: a.pause(); break;
				case 2: a.toggle(); break;
				case 3: a.next(); break;
				case 4: a.previous(); break;
				case 5: a.seekTo(double(value) / 1000); break;
				default: break;
			}
		});
	}
}
#endif
