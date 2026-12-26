package app.musicplayer;

import android.content.Context;
import android.content.Intent;
import android.database.Cursor;
import android.graphics.Insets;
import android.media.AudioManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.storage.StorageManager;
import android.os.storage.StorageVolume;
import android.provider.DocumentsContract;
import android.provider.OpenableColumns;
import android.provider.Settings;
import android.view.HapticFeedbackConstants;
import android.view.KeyEvent;
import android.view.SurfaceHolder;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import java.io.File;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import org.libsdl.app.SDLActivity;
import org.libsdl.app.SDLSurface;

// the window; methods called from C++ (src/platform/Android.cpp) run on the SDL thread
public class MainActivity extends SDLActivity
{
    static boolean sRunning = false; // the native code is loaded and answers

    private static final int PICK_FOLDER = 7100, OPEN_FILES = 7101, SAVE_FILE = 7102;
    private static final String STORAGE = "com.android.externalstorage.documents";

    // the safe area leaves out the bars and the notch only, not the gesture margins sdl adds
    static class Surface extends SDLSurface
    {
        Surface(Context context)
        {
            super(context);
        }

        @Override
        public void surfaceChanged(SurfaceHolder holder, int format, int width, int height)
        {
            super.surfaceChanged(holder, format, width, height);
            wake();
        }

        @Override
        public void surfaceDestroyed(SurfaceHolder holder)
        {
            super.surfaceDestroyed(holder);
            wake();
        }

        @Override
        public WindowInsets onApplyWindowInsets(View v, WindowInsets insets)
        {
            WindowInsets result = super.onApplyWindowInsets(v, insets);
            if (Build.VERSION.SDK_INT >= 30)
            {
                Insets bars = insets.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
                SDLActivity.onNativeInsetsChanged(bars.left, bars.right, bars.top, bars.bottom);
            }
            return result;
        }
    }

    @Override
    protected String[] getLibraries()
    {
        return new String[] {"main"};
    }

    @Override
    protected SDLSurface createSDLSurface(Context context)
    {
        return new Surface(context);
    }

    @Override
    protected void onCreate(Bundle state)
    {
        super.onCreate(state);
        sRunning = true;
        setVolumeControlStream(AudioManager.STREAM_MUSIC);
        Window w = getWindow();
        if (Build.VERSION.SDK_INT >= 30)
        {
            // the app draws behind the bars, from android 15 on it is so anyway
            w.setDecorFitsSystemWindows(false);
            w.setNavigationBarContrastEnforced(false);
            if (Build.VERSION.SDK_INT < 35)
            {
                w.setStatusBarColor(0);
                w.setNavigationBarColor(0);
            }
        }
    }

    // sdl takes note of being paused or resumed but sleeps on, the main loop has to look at it
    static void wake()
    {
        if (sRunning)
        {
            nativeWake();
        }
    }

    @Override
    protected void onResume()
    {
        super.onResume();
        wake();
    }

    @Override
    protected void onStop()
    {
        super.onStop();
        wake();
    }

    @Override
    public void onWindowFocusChanged(boolean focus)
    {
        super.onWindowFocusChanged(focus);
        wake();
    }

    @Override
    protected void onDestroy()
    {
        sRunning = false;
        super.onDestroy(); // waits until the native side has saved its state
        PlaybackService.shutDown();
        // sdl cannot start twice in one process, the next launch needs a new one
        System.exit(0);
    }

    // sdl would swallow the buttons of headphones while the app is open
    @Override
    public boolean dispatchKeyEvent(KeyEvent event)
    {
        return PlaybackService.mediaButton(event) || super.dispatchKeyEvent(event);
    }

    void updateMedia(byte[] title, byte[] artist, byte[] album, byte[] cover, long duration, long position, boolean loaded, boolean playing, boolean next, boolean previous)
    {
        PlaybackService.State s = new PlaybackService.State();
        s.title = text(title);
        s.artist = text(artist);
        s.album = text(album);
        s.cover = text(cover);
        s.duration = duration;
        s.position = position;
        s.loaded = loaded;
        s.playing = playing;
        s.next = next;
        s.previous = previous;
        PlaybackService.update(getApplicationContext(), s);
    }

    void toBackground()
    {
        runOnUiThread(() -> moveTaskToBack(true));
    }

    void haptic()
    {
        runOnUiThread(() -> getWindow().getDecorView().performHapticFeedback(HapticFeedbackConstants.LONG_PRESS));
    }

    void openSettings()
    {
        runOnUiThread(() -> startActivity(new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.fromParts("package", getPackageName(), null))));
    }

    byte[] storage()
    {
        return bytes(Environment.getExternalStorageDirectory().getPath());
    }

    // file name behind a content address
    byte[] displayName(byte[] uri)
    {
        try (Cursor c = getContentResolver().query(Uri.parse(text(uri)), new String[] {OpenableColumns.DISPLAY_NAME}, null, null, null))
        {
            if (c != null && c.moveToFirst() && c.getString(0) != null)
            {
                return bytes(c.getString(0));
            }
        }
        catch (Exception e)
        {
            // some providers do not tell
        }
        return new byte[0];
    }

    // kind: 0 folder, 1 playlists to open, 2 a playlist to save under this name; answered by nativePicked
    void pick(int kind, byte[] name)
    {
        final String title = text(name);
        runOnUiThread(() ->
        {
            Intent i;
            if (kind == 0)
            {
                i = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
                i.putExtra(DocumentsContract.EXTRA_INITIAL_URI, DocumentsContract.buildDocumentUri(STORAGE, "primary:Music"));
            }
            else
            {
                i = new Intent(kind == 1 ? Intent.ACTION_OPEN_DOCUMENT : Intent.ACTION_CREATE_DOCUMENT);
                i.addCategory(Intent.CATEGORY_OPENABLE);
                // apps disagree about the type of m3u8, the wrong one would grey the files out or add another suffix
                i.setType(kind == 1 ? "*/*" : "application/octet-stream");
                i.putExtra(kind == 1 ? Intent.EXTRA_ALLOW_MULTIPLE : Intent.EXTRA_TITLE, kind == 1 ? (java.io.Serializable) Boolean.TRUE : title);
            }
            try
            {
                startActivityForResult(i, PICK_FOLDER + kind);
            }
            catch (Exception e)
            {
                nativePicked(kind, new byte[0][], true);
            }
        });
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data)
    {
        if (request < PICK_FOLDER || request > SAVE_FILE)
        {
            super.onActivityResult(request, result, data);
            return;
        }
        List<byte[]> out = new ArrayList<>();
        boolean failed = false;
        if (result == RESULT_OK && data != null)
        {
            if (request == PICK_FOLDER)
            {
                String path = folderPath(data.getData());
                failed = path == null;
                if (path != null)
                {
                    out.add(bytes(path));
                }
            }
            else if (data.getClipData() != null)
            {
                for (int i = 0; i < data.getClipData().getItemCount(); ++i)
                {
                    out.add(bytes(data.getClipData().getItemAt(i).getUri().toString()));
                }
            }
            else if (data.getData() != null)
            {
                out.add(bytes(data.getData().toString()));
            }
        }
        nativePicked(request - PICK_FOLDER, out.toArray(new byte[0][]), failed);
    }

    // folder of the system picker as a plain path, null when it is not on the phone or a card
    private String folderPath(Uri tree)
    {
        if (tree == null || !STORAGE.equals(tree.getAuthority()))
        {
            return null;
        }
        String id = DocumentsContract.getTreeDocumentId(tree);
        int colon = id.indexOf(':');
        if (colon < 0)
        {
            return null;
        }
        String volume = id.substring(0, colon), rest = id.substring(colon + 1);
        File root = null;
        if (volume.equals("primary"))
        {
            root = Environment.getExternalStorageDirectory();
        }
        else if (volume.equals("home"))
        {
            root = Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOCUMENTS);
        }
        else
        {
            for (StorageVolume v : getSystemService(StorageManager.class).getStorageVolumes())
            {
                if (volume.equalsIgnoreCase(v.getUuid()))
                {
                    root = Build.VERSION.SDK_INT >= 30 ? v.getDirectory() : new File("/storage/" + v.getUuid());
                }
            }
        }
        return root == null ? null : rest.isEmpty() ? root.getPath() : new File(root, rest).getPath();
    }

    // plain bytes: jni strings use a UTF-8 of their own that breaks on emoji
    private static String text(byte[] b)
    {
        return new String(b, StandardCharsets.UTF_8);
    }

    private static byte[] bytes(String s)
    {
        return s.getBytes(StandardCharsets.UTF_8);
    }

    private static native void nativeWake();

    private static native void nativePicked(int kind, byte[][] values, boolean failed);
}
