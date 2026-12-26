package app.musicplayer;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.ServiceInfo;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.drawable.Icon;
import android.media.AudioAttributes;
import android.media.AudioFocusRequest;
import android.media.AudioManager;
import android.media.MediaMetadata;
import android.media.session.MediaSession;
import android.media.session.PlaybackState;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.PowerManager;
import android.os.SystemClock;
import android.util.Log;
import android.view.KeyEvent;

// keeps the process alive while music plays and shows it to the system: notification, lock screen, headphones, other apps' sound.
// the player itself is in C++, everything here runs on the main thread of the activity
public class PlaybackService extends Service
{
    static class State
    {
        String title = "", artist = "", album = "", cover = "";
        long duration, position, at = SystemClock.elapsedRealtime();
        boolean loaded, playing, next, previous;
    }

    // the same numbers as in src/platform/Android.cpp
    private static final int PLAY = 0, PAUSE = 1, TOGGLE = 2, NEXT = 3, PREVIOUS = 4, SEEK = 5, DISMISS = 6;
    private static final String TAG = "MusicPlayer", CHANNEL = "playback";
    private static final int ID = 1;
    private static final long PAUSED_FOREGROUND_MS = 10 * 60 * 1000; // resuming from the headphones stays reliable for this long

    private static final Handler MAIN = new Handler(Looper.getMainLooper());
    private static PlaybackService sService;
    private static State sState = new State();

    private MediaSession mSession;
    private AudioManager mAudio;
    private AudioFocusRequest mFocus;
    private PowerManager.WakeLock mWake;
    private boolean mForeground, mHasFocus, mResumeOnGain;
    private String mCoverPath = "";
    private Bitmap mCover;

    static void update(Context context, State s)
    {
        MAIN.post(() ->
        {
            sState = s;
            if (sService != null)
            {
                sService.apply();
            }
            else if (s.playing)
            {
                try
                {
                    context.startForegroundService(new Intent(context, PlaybackService.class));
                }
                catch (IllegalStateException e)
                {
                    Log.w(TAG, "playing without a service: " + e);
                }
            }
        });
    }

    // true when the key was one for the player
    static boolean mediaButton(KeyEvent event)
    {
        switch (event.getKeyCode())
        {
            case KeyEvent.KEYCODE_MEDIA_PLAY:
            case KeyEvent.KEYCODE_MEDIA_PAUSE:
            case KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE:
            case KeyEvent.KEYCODE_MEDIA_STOP:
            case KeyEvent.KEYCODE_MEDIA_NEXT:
            case KeyEvent.KEYCODE_MEDIA_PREVIOUS:
            case KeyEvent.KEYCODE_HEADSETHOOK:
                break;
            default:
                return false;
        }
        if (sService != null)
        {
            sService.mSession.getController().dispatchMediaButtonEvent(event);
        }
        else if (event.getAction() == KeyEvent.ACTION_DOWN && event.getRepeatCount() == 0)
        {
            send(TOGGLE, 0); // nothing has played yet
        }
        return true;
    }

    static void shutDown()
    {
        if (sService != null)
        {
            sService.end();
        }
    }

    private static void send(int action, long value)
    {
        if (MainActivity.sRunning)
        {
            nativeMedia(action, value);
        }
    }

    private static native void nativeMedia(int action, long value);

    @Override
    public IBinder onBind(Intent intent)
    {
        return null;
    }

    @Override
    public void onCreate()
    {
        super.onCreate();
        sService = this;
        NotificationChannel channel = new NotificationChannel(CHANNEL, "Playback", NotificationManager.IMPORTANCE_LOW);
        channel.setShowBadge(false);
        channel.setLockscreenVisibility(Notification.VISIBILITY_PUBLIC);
        getSystemService(NotificationManager.class).createNotificationChannel(channel);

        AudioAttributes music = new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build();
        mSession = new MediaSession(this, TAG);
        mSession.setPlaybackToLocal(music);
        mSession.setSessionActivity(openApp());
        mSession.setCallback(new MediaSession.Callback()
        {
            @Override public void onPlay() { send(PLAY, 0); }
            @Override public void onPause() { send(PAUSE, 0); }
            @Override public void onStop() { send(PAUSE, 0); }
            @Override public void onSkipToNext() { send(NEXT, 0); }
            @Override public void onSkipToPrevious() { send(PREVIOUS, 0); }
            @Override public void onSeekTo(long ms) { send(SEEK, ms); }
        }, MAIN);
        mSession.setActive(true);

        mAudio = getSystemService(AudioManager.class);
        // short sounds only lower the volume, the system does that by itself
        mFocus = new AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN).setAudioAttributes(music).setOnAudioFocusChangeListener(this::focusChanged, MAIN).build();
        mWake = getSystemService(PowerManager.class).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "MusicPlayer:playback");
        mWake.setReferenceCounted(false);
        registerReceiver(mNoisy, new IntentFilter(AudioManager.ACTION_AUDIO_BECOMING_NOISY));
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId)
    {
        String action = intent == null ? null : intent.getAction();
        if (action == null)
        {
            toForeground(); // owed to the system for every start, even when the music has stopped meanwhile
            apply();
        }
        else if (!MainActivity.sRunning)
        {
            end(); // a button left over from a process that is gone
        }
        else
        {
            int code = Integer.parseInt(action);
            if (code == DISMISS)
            {
                send(PAUSE, 0);
                end();
            }
            else
            {
                send(code, 0);
            }
        }
        return START_NOT_STICKY;
    }

    @Override
    public void onDestroy()
    {
        MAIN.removeCallbacks(mToBackground);
        unregisterReceiver(mNoisy);
        mAudio.abandonAudioFocusRequest(mFocus);
        mWake.release();
        mSession.setActive(false);
        mSession.release();
        getSystemService(NotificationManager.class).cancel(ID);
        sService = null;
        super.onDestroy();
    }

    private void end()
    {
        stopForeground(STOP_FOREGROUND_REMOVE);
        mForeground = false;
        stopSelf();
    }

    // headphones pulled out or disconnected: the music must not go on from the speaker
    private final BroadcastReceiver mNoisy = new BroadcastReceiver()
    {
        @Override
        public void onReceive(Context context, Intent intent)
        {
            mResumeOnGain = false;
            send(PAUSE, 0);
        }
    };

    private void focusChanged(int change)
    {
        if (change == AudioManager.AUDIOFOCUS_GAIN)
        {
            mHasFocus = true;
            if (mResumeOnGain)
            {
                mResumeOnGain = false;
                send(PLAY, 0);
            }
        }
        else if (change == AudioManager.AUDIOFOCUS_LOSS)
        {
            mHasFocus = mResumeOnGain = false;
            send(PAUSE, 0);
        }
        else if (change == AudioManager.AUDIOFOCUS_LOSS_TRANSIENT)
        {
            // a call or a voice message, the music returns after it
            mResumeOnGain = sState.playing || mResumeOnGain;
            mHasFocus = false;
            send(PAUSE, 0);
        }
    }

    private final Runnable mToBackground = () ->
    {
        stopForeground(STOP_FOREGROUND_DETACH); // the notification stays and can be swiped away
        mForeground = false;
    };

    private void toForeground()
    {
        MAIN.removeCallbacks(mToBackground);
        try
        {
            startForeground(ID, notification(), ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK);
            mForeground = true;
        }
        catch (IllegalStateException e)
        {
            Log.w(TAG, "not allowed in the foreground: " + e);
        }
    }

    private void apply()
    {
        State s = sState;
        if (!s.loaded)
        {
            end();
            return;
        }
        if (!s.cover.equals(mCoverPath))
        {
            mCoverPath = s.cover;
            mCover = s.cover.isEmpty() ? null : BitmapFactory.decodeFile(s.cover);
        }
        MediaMetadata.Builder m = new MediaMetadata.Builder();
        m.putString(MediaMetadata.METADATA_KEY_TITLE, s.title);
        m.putString(MediaMetadata.METADATA_KEY_ARTIST, s.artist);
        m.putString(MediaMetadata.METADATA_KEY_ALBUM, s.album);
        m.putLong(MediaMetadata.METADATA_KEY_DURATION, s.duration);
        if (mCover != null)
        {
            m.putBitmap(MediaMetadata.METADATA_KEY_ALBUM_ART, mCover);
        }
        mSession.setMetadata(m.build());
        long actions = PlaybackState.ACTION_PLAY | PlaybackState.ACTION_PAUSE | PlaybackState.ACTION_PLAY_PAUSE | PlaybackState.ACTION_STOP | PlaybackState.ACTION_SEEK_TO;
        actions |= (s.next ? PlaybackState.ACTION_SKIP_TO_NEXT : 0) | (s.previous ? PlaybackState.ACTION_SKIP_TO_PREVIOUS : 0);
        mSession.setPlaybackState(new PlaybackState.Builder().setActions(actions)
            .setState(s.playing ? PlaybackState.STATE_PLAYING : PlaybackState.STATE_PAUSED, s.position, s.playing ? 1f : 0f, s.at).build());

        if (s.playing)
        {
            mResumeOnGain = false;
            toForeground();
            mWake.acquire();
            if (!mHasFocus)
            {
                mHasFocus = mAudio.requestAudioFocus(mFocus) == AudioManager.AUDIOFOCUS_REQUEST_GRANTED;
                if (!mHasFocus)
                {
                    send(PAUSE, 0); // a call is running
                }
            }
            return;
        }
        mWake.release();
        if (mHasFocus && !mResumeOnGain)
        {
            mAudio.abandonAudioFocusRequest(mFocus);
            mHasFocus = false;
        }
        getSystemService(NotificationManager.class).notify(ID, notification());
        if (mForeground)
        {
            MAIN.removeCallbacks(mToBackground);
            MAIN.postDelayed(mToBackground, PAUSED_FOREGROUND_MS);
        }
    }

    private PendingIntent openApp()
    {
        return PendingIntent.getActivity(this, 0, new Intent(this, MainActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK), PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
    }

    private PendingIntent press(int action)
    {
        return PendingIntent.getService(this, action, new Intent(this, PlaybackService.class).setAction(String.valueOf(action)), PendingIntent.FLAG_IMMUTABLE);
    }

    private Notification.Action button(int icon, String name, int action)
    {
        return new Notification.Action.Builder(Icon.createWithResource("android", icon), name, press(action)).build();
    }

    private Notification notification()
    {
        State s = sState;
        Notification.Builder b = new Notification.Builder(this, CHANNEL);
        b.setSmallIcon(getResources().getIdentifier("notification", "drawable", getPackageName()));
        b.setContentTitle(s.title).setContentText(s.artist).setSubText(s.album).setLargeIcon(mCover);
        b.setContentIntent(openApp()).setDeleteIntent(press(DISMISS));
        b.setVisibility(Notification.VISIBILITY_PUBLIC).setShowWhen(false).setOngoing(s.playing).setColor(0xff3ddc97);
        // android 13 and later take the buttons from the session
        b.addAction(button(android.R.drawable.ic_media_previous, "Previous", PREVIOUS));
        b.addAction(s.playing ? button(android.R.drawable.ic_media_pause, "Pause", PAUSE) : button(android.R.drawable.ic_media_play, "Play", PLAY));
        b.addAction(button(android.R.drawable.ic_media_next, "Next", NEXT));
        b.setStyle(new Notification.MediaStyle().setMediaSession(mSession.getSessionToken()).setShowActionsInCompactView(0, 1, 2));
        return b.build();
    }
}
