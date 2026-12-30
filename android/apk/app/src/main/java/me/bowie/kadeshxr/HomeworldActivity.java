package me.bowie.kadeshxr;

import android.util.Log;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;

import android.content.Context;
import android.media.AudioAttributes;
import android.media.MediaPlayer;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.os.Bundle;

import org.libsdl.app.SDLActivity;
import org.libsdl.app.SDLSurface;

/**
 * Our activity. For now it only logs the raw Android input events (tag "HWInput")
 * before SDL sees them, to find out which Quest controller / hand inputs reach a
 * 2D panel app. Everything is passed on to SDL unchanged.
 */
public class HomeworldActivity extends SDLActivity {
    private static final String TAG = "HWInput";
    private long lastMoveLog = 0;

    // The game renders into SDL's window surface, which xr.c copies onto a virtual screen.
    // An immersive app has no panel to size the surface, so fix it at the game's 4:3 shape.
    static final int SURFACE_WIDTH = 1280, SURFACE_HEIGHT = 960;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        // Without the game data the engine can't start: show a 2D panel that says what to copy
        // where (MissingDataActivity) instead of a black immersive view. SDLActivity.onCreate
        // still runs (Android requires the super call); the SDL thread only starts once the
        // surface is ready and the activity resumed, which a finishing activity never is.
        boolean missing = !MissingDataActivity.dataPresent(this);
        if (missing) {
            Log.w("Homeworld", "game data missing in " + MissingDataActivity.dataDir(this) + ", showing MissingDataActivity");
            Intent i = new Intent(this, MissingDataActivity.class);
            i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            startActivity(i);
        }
        super.onCreate(savedInstanceState);
        if (missing) {
            finish();
            return;
        }
        // Once per launch: with a saved state this is the same launch, recreated.
        if (savedInstanceState == null && handPermission() == 0) {
            Log.i("Homeworld", "asking for " + HAND_PERMISSION);
            requestPermissions(new String[]{HAND_PERMISSION}, HAND_PERMISSION_REQUEST);
        }
    }

    // Android XR gives hand joints only with this run-time permission. Quest doesn't have the
    // system feature (it uses com.oculus.permission.HAND_TRACKING), so it is never asked there.
    private static final String HAND_FEATURE = "android.hardware.xr.input.hand_tracking";
    private static final String HAND_PERMISSION = "android.permission.HAND_TRACKING";
    private static final int HAND_PERMISSION_REQUEST = 0x4857;  // SDL's own requests use 1

    /**
     * 1 granted, 0 not granted, -1 this device doesn't use the permission. Also called from the
     * SDL thread through JNI (androidHandPermission() in android_glue.c).
     */
    public int handPermission() {
        if (!getPackageManager().hasSystemFeature(HAND_FEATURE)) return -1;
        return checkSelfPermission(HAND_PERMISSION) == PackageManager.PERMISSION_GRANTED ? 1 : 0;
    }

    // An Android XR device lists its kinds of XR input as system features.
    private static final String CONTROLLER_FEATURE = "android.hardware.xr.input.controller";

    /**
     * Whether the device lists tracked controllers: 1 yes, 0 it lists its XR input without them,
     * -1 it doesn't list any XR input (Quest). Called through JNI (androidControllerHardware()).
     */
    public int controllerHardware() {
        PackageManager pm = getPackageManager();
        if (pm.hasSystemFeature(CONTROLLER_FEATURE)) return 1;
        return pm.hasSystemFeature(HAND_FEATURE) ? 0 : -1;
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        if (requestCode == HAND_PERMISSION_REQUEST) {
            // The game polls handPermission(), so there is nothing to pass on; only log it.
            Log.i("Homeworld", HAND_PERMISSION + (handPermission() == 1 ? " granted" : " not granted"));
        }
        // SDL's native side ignores the request code: any result ends the request it is waiting
        // for. Harmless here, since the game makes no permission requests through SDL.
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
    }

    @Override
    protected SDLSurface createSDLSurface(Context context) {
        SDLSurface surface = super.createSDLSurface(context);
        surface.getHolder().setFixedSize(SURFACE_WIDTH, SURFACE_HEIGHT);
        return surface;
    }

    private static String device(InputDevice d) {
        if (d == null) return "dev=null";
        return "dev='" + d.getName() + "' id=" + d.getId() + " sources=0x" + Integer.toHexString(d.getSources());
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent e) {
        String action = e.getAction() == KeyEvent.ACTION_DOWN ? "DOWN" : e.getAction() == KeyEvent.ACTION_UP ? "UP" : "action" + e.getAction();
        Log.i(TAG, "Java key " + action + " " + KeyEvent.keyCodeToString(e.getKeyCode())
                + " scan=" + e.getScanCode() + " repeat=" + e.getRepeatCount() + " meta=0x" + Integer.toHexString(e.getMetaState())
                + " source=0x" + Integer.toHexString(e.getSource()) + " " + device(e.getDevice()));
        if (e.getKeyCode() == KeyEvent.KEYCODE_BACK) {
            // Quest's B/Y buttons arrive as BACK, which SDL doesn't pass to the game.
            // Make them Escape (game menu / cancel) until OpenXR input replaces this.
            e = new KeyEvent(e.getDownTime(), e.getEventTime(), e.getAction(), KeyEvent.KEYCODE_ESCAPE,
                    e.getRepeatCount(), e.getMetaState(), e.getDeviceId(), e.getScanCode(), e.getFlags(), e.getSource());
        }
        return super.dispatchKeyEvent(e);
    }

    private void logMotion(String kind, MotionEvent e) {
        int action = e.getActionMasked();
        boolean move = action == MotionEvent.ACTION_MOVE || action == MotionEvent.ACTION_HOVER_MOVE;
        long now = System.currentTimeMillis();
        // Throttle moves to 4 lines/s unless a button is held.
        if (move && e.getButtonState() == 0 && now - lastMoveLog < 250) return;
        if (move) lastMoveLog = now;

        StringBuilder sb = new StringBuilder();
        sb.append("Java ").append(kind).append(' ').append(MotionEvent.actionToString(e.getAction()))
          .append(" source=0x").append(Integer.toHexString(e.getSource()))
          .append(" tool=").append(e.getToolType(0))  // 1 finger, 2 stylus, 3 mouse
          .append(" buttons=0x").append(Integer.toHexString(e.getButtonState()))
          .append(" pointers=").append(e.getPointerCount())
          .append(String.format(" xy=%.0f,%.0f", e.getX(), e.getY()));
        // Any non-zero axes (thumbsticks, triggers, scroll) beyond plain x/y.
        int[] axes = {MotionEvent.AXIS_HSCROLL, MotionEvent.AXIS_VSCROLL, MotionEvent.AXIS_Z, MotionEvent.AXIS_RZ,
                MotionEvent.AXIS_RX, MotionEvent.AXIS_RY, MotionEvent.AXIS_HAT_X, MotionEvent.AXIS_HAT_Y,
                MotionEvent.AXIS_LTRIGGER, MotionEvent.AXIS_RTRIGGER, MotionEvent.AXIS_GAS, MotionEvent.AXIS_BRAKE,
                MotionEvent.AXIS_PRESSURE};
        for (int a : axes) {
            float v = e.getAxisValue(a);
            if (Math.abs(v) > 0.05f) sb.append(' ').append(MotionEvent.axisToString(a)).append('=').append(String.format("%.2f", v));
        }
        sb.append(' ').append(device(e.getDevice()));
        Log.i(TAG, sb.toString());
    }

    @Override
    public boolean dispatchTouchEvent(MotionEvent e) {
        logMotion("touch", e);
        return super.dispatchTouchEvent(e);
    }

    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent e) {
        logMotion("generic", e);
        return super.dispatchGenericMotionEvent(e);
    }

    // Hand recognition test (xrhand.c, debug.hw.handtest 2/3): plays a voice line (an .m4a made by
    // scripts/handtest/gen-assets.py) beside the game's own audio. A new line stops the previous
    // one. Called from the SDL thread through JNI.
    private static MediaPlayer handtestPlayer;

    public static synchronized void playHandtestAudio(String path) {
        if (handtestPlayer != null) {
            try {
                handtestPlayer.stop();
            } catch (IllegalStateException e) {
                // already finished
            }
            handtestPlayer.release();
            handtestPlayer = null;
        }
        if (path == null || path.isEmpty()) return;
        try {
            MediaPlayer mp = new MediaPlayer();
            mp.setAudioAttributes(new AudioAttributes.Builder()
                    .setUsage(AudioAttributes.USAGE_GAME)
                    .setContentType(AudioAttributes.CONTENT_TYPE_SPEECH)
                    .build());
            mp.setDataSource(path);
            mp.prepare();
            mp.start();
            handtestPlayer = mp;
        } catch (Exception e) {
            Log.e("HWHAND", "voice " + path + ": " + e);
        }
    }
}
