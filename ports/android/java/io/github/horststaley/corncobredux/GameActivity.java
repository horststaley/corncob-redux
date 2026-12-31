package io.github.horststaley.corncobredux;

import android.annotation.TargetApi;
import android.app.Activity;
import android.content.SharedPreferences;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.res.Configuration;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.Insets;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.hardware.Sensor;
import android.hardware.SensorEvent;
import android.hardware.SensorEventListener;
import android.hardware.SensorManager;
import android.hardware.display.DisplayManager;
import android.hardware.input.InputManager;
import android.media.AudioAttributes;
import android.media.AudioFocusRequest;
import android.media.AudioManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.util.Log;
import android.util.TypedValue;
import android.view.AttachedSurfaceControl;
import android.view.Choreographer;
import android.view.Display;
import android.view.Gravity;
import android.view.HapticFeedbackConstants;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.RoundedCorner;
import android.view.Surface;
import android.view.SurfaceControl;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.view.inputmethod.InputMethodManager;
import android.widget.FrameLayout;
import android.widget.TextView;
import android.window.OnBackInvokedDispatcher;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.ByteBuffer;

/**
 * Corncob Redux on Android: the screen, and all that Android tells an app. What it means to the game is decided in C++, by the parts the iPhone's app has too. Everything
 * here runs on the main thread, but for what the game asks for on its own.
 */
public final class GameActivity extends Activity
  implements SurfaceHolder.Callback, Choreographer.FrameCallback, SensorEventListener, DisplayManager.DisplayListener, InputManager.InputDeviceListener,
    AudioManager.OnAudioFocusChangeListener {
  private static final String TAG = "Corncob";
  private static final int AMBER = Color.argb(242, 242, 153, 26);
  // Microseconds between a sensor's measures: 100 a second, so that there is a new one for each frame on a screen of up to 100 Hz.
  // Android's own rate for games, 50 a second, would leave some frames without.
  private static final int SENSOR_PERIOD = 10_000;

  private final Handler handler = new Handler(Looper.getMainLooper());
  private final Runnable hideNotice = this::hideNotice;
  private FrameLayout screen;
  private SurfaceView picture;
  private PadView pad;
  private TextView notice;
  private SharedPreferences settings;
  private SensorManager sensors;
  private AudioManager audio;
  private AudioFocusRequest focus;

  private static GameActivity latest;  // The game is this one's: another may begin before the one before it has ended.

  private boolean runs;  // The game was made, and hasn't ended or failed.
  private boolean begun;  // It has started, which waits for the screen's first layout.
  private boolean visible;  // Between onStart and onStop.
  private boolean surfaceReady;
  private boolean framed;  // The next refresh is asked for.
  private boolean silenced;  // Another app or a call has the sound.
  // The game asks for these on its own thread.
  private volatile boolean keyboardShown;
  private volatile long keyboardAsked = Long.MIN_VALUE / 2;  // When it was asked for, as it takes a moment to come.

  @Override protected void onCreate(Bundle saved) {
    super.onCreate(saved);
    settings = getSharedPreferences("settings", MODE_PRIVATE);
    sensors = getSystemService(SensorManager.class);
    audio = getSystemService(AudioManager.class);
    setVolumeControlStream(AudioManager.STREAM_MUSIC);
    getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    getWindow().setDecorFitsSystemWindows(false);

    screen = new FrameLayout(this);
    screen.setBackgroundColor(Color.BLACK);
    picture = new SurfaceView(this);
    pad = new PadView(this);
    notice = new TextView(this);
    notice.setTypeface(Typeface.MONOSPACE, Typeface.BOLD);
    notice.setTextColor(Color.BLACK);
    notice.setGravity(Gravity.CENTER);
    notice.setVisibility(View.GONE);
    screen.addView(picture);
    screen.addView(pad);
    screen.addView(notice, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT, Gravity.CENTER));
    setContentView(screen);

    if (latest != null) latest.end();
    latest = this;
    String problem = make();
    if (problem != null) {
      // The buttons are drawn, and take touches, by the library that may be what is missing.
      pad.setVisibility(View.GONE);
      showProblem("Corncob Redux cannot start", problem);
      return;
    }
    runs = true;
    focus = new AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
      .setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME).setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build())
      .setOnAudioFocusChangeListener(this, handler)
      .setAcceptsDelayedFocusGain(true)  // After a call that was there before the game: without this, the sound would never come.
      .build();
    picture.getHolder().addCallback(this);
    screen.setOnApplyWindowInsetsListener((view, insets) -> {
      noteKeyboard(insets.isVisible(WindowInsets.Type.ime()));
      // After the layout that these belong to.
      view.post(this::measure);
      return insets;
    });
    pad.addOnLayoutChangeListener((view, left, top, right, bottom, oldLeft, oldTop, oldRight, oldBottom) -> view.post(this::measure));
    getSystemService(DisplayManager.class).registerDisplayListener(this, handler);
    getSystemService(InputManager.class).registerInputDeviceListener(this, handler);
    countDevices();
    Game.sensors(gravitySensor() != null);
    if (Build.VERSION.SDK_INT >= 33) SinceAndroid13.tellOfBack(this);
  }

  /** Begins the making of the game, which says by itself if it fails: why that can't be begun, or null. */
  private String make() {
    File documents = getExternalFilesDir(null);
    if (documents == null) documents = getFilesDir();
    boolean debuggable = (getApplicationInfo().flags & ApplicationInfo.FLAG_DEBUGGABLE) != 0;
    // For tests and stills: any app may start this one, and so only a test build listens.
    String arguments = debuggable ? getIntent().getStringExtra("arguments") : null;
    String version = "unknown";
    long build = 0;
    try {
      PackageInfo about = getPackageManager().getPackageInfo(getPackageName(), 0);
      version = about.versionName;
      build = about.getLongVersionCode();
    } catch (PackageManager.NameNotFoundException impossible) {
      Log.w(TAG, "The app isn't installed, by its own name", impossible);
    }
    try {
      Game.create(this, new File(getFilesDir(), "saves").getPath(), documents.getPath(), arguments == null ? "" : arguments, version, Long.toString(build), Build.MODEL,
        Build.VERSION.RELEASE, Build.HARDWARE.equals("ranchu") || Build.HARDWARE.equals("goldfish"));
      return null;
    } catch (LinkageError error) {
      Log.e(TAG, "The game's library can't be loaded", error);
      return error.getMessage() == null ? "its library can't be loaded" : error.getMessage();
    }
  }

  private int pixels(float points) {
    return Math.round(points * getResources().getDisplayMetrics().density);
  }

  // Coming and going.

  @Override protected void onStart() {
    super.onStart();
    visible = true;
    if (!runs) return;
    Game.state("foreground");
    nextFrame();
  }

  @Override protected void onResume() {
    super.onResume();
    hideBars();
    if (!runs) return;
    for (Sensor each : new Sensor[] {gravitySensor(), sensors.getDefaultSensor(Sensor.TYPE_GYROSCOPE)}) {
      if (each != null) sensors.registerListener(this, each, SENSOR_PERIOD, handler);
    }
    askForSound();
    Game.state("active");
  }

  // Beside another app, whose sound may have ended the game's for good. Android 15 also refuses it to all but the app touched last.
  @Override public void onTopResumedActivityChanged(boolean top) {
    super.onTopResumedActivityChanged(top);
    if (top && runs && silenced) askForSound();
  }

  @Override protected void onPause() {
    super.onPause();
    sensors.unregisterListener(this);
    if (!runs) return;
    Game.leave();
    Game.state("inactive");
  }

  @Override protected void onStop() {
    super.onStop();
    visible = false;
    if (!runs) return;
    stopFrames();
    holdSound();
    audio.abandonAudioFocusRequest(focus);
    Game.state("background");
  }

  /** The game has ended or failed, or a newer activity has it: this one keeps neither the sensors nor the sound from other apps. */
  private void end() {
    runs = false;
    sensors.unregisterListener(this);
    if (focus != null) audio.abandonAudioFocusRequest(focus);
  }

  @Override protected void onDestroy() {
    super.onDestroy();
    stopFrames();
    handler.removeCallbacksAndMessages(null);
    getSystemService(DisplayManager.class).unregisterDisplayListener(this);
    getSystemService(InputManager.class).unregisterInputDeviceListener(this);
    end();
    if (latest != this) return;
    latest = null;
    try {
      Game.destroy();
    } catch (LinkageError never) {
      Log.w(TAG, "The game's library was never loaded", never);
    }
  }

  @Override public void onWindowFocusChanged(boolean focused) {
    super.onWindowFocusChanged(focused);
    if (focused) {
      hideBars();
      askForSize();
    } else if (runs) {
      // The system's own panels, another window beside this one, or a call: the releases of what is held may go there.
      Game.leave();
    }
  }

  private void hideBars() {
    WindowInsetsController bars = getWindow().getInsetsController();
    if (bars == null) return;
    bars.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
    bars.hide(WindowInsets.Type.systemBars());
  }

  private void askForSound() {
    silenced = audio.requestAudioFocus(focus) != AudioManager.AUDIOFOCUS_REQUEST_GRANTED;
    holdSound();
  }

  private void holdSound() {
    if (runs) Game.holdSound(!visible || silenced);
  }

  @Override public void onAudioFocusChange(int change) {
    // Android makes a game quieter by itself for a short sound of another app's.
    if (change == AudioManager.AUDIOFOCUS_LOSS_TRANSIENT_CAN_DUCK) return;
    silenced = change != AudioManager.AUDIOFOCUS_GAIN;
    holdSound();
  }

  @SuppressWarnings("deprecation")
  @Override public void onBackPressed() {
    // Before Android 13, which has the callback above.
    goBack();
  }

  private void goBack() {
    if (runs) Game.back();
    else finishAndRemoveTask();
  }

  // The screen.

  @Override public void surfaceCreated(SurfaceHolder holder) {
    if (!runs) return;
    // The game draws each frame, or each other one: on a faster screen it needs no more.
    holder.getSurface().setFrameRate(60, Surface.FRAME_RATE_COMPATIBILITY_DEFAULT);
    Game.setSurface(holder.getSurface());
    surfaceReady = true;
    nextFrame();
  }

  @Override public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
    measure();
  }

  @Override public void surfaceDestroyed(SurfaceHolder holder) {
    surfaceReady = false;
    stopFrames();
    if (runs) Game.setSurface(null);
  }

  // Android's setting for the size of things, or a folding phone's other screen, may change the pixels a point.
  @Override public void onConfigurationChanged(Configuration now) {
    super.onConfigurationChanged(now);
    pad.post(this::measure);
  }

  /** Android 12 now and then gives a new window no size, and never another: the app would stay black, as the game waits for one. So it's asked again. */
  private void askForSize() {
    if (!runs || !visible || laidOut()) return;
    Log.w(TAG, "WARNING: Android gave the app's window no size, and is asked again");
    getWindow().setAttributes(getWindow().getAttributes());
    handler.postDelayed(this::askForSize, 500);
  }

  /** Whether Android has said all that measure() tells of. */
  private boolean laidOut() {
    return pad.getWidth() != 0 && pad.getHeight() != 0 && pad.getRootWindowInsets() != null && pad.getDisplay() != null;
  }

  /** Tells the game of the screen as it now is, and starts it at the first. */
  private void measure() {
    if (!runs || !laidOut()) return;
    WindowInsets insets = pad.getRootWindowInsets();
    Display display = pad.getDisplay();
    int[] corners = new int[4];
    if (Build.VERSION.SDK_INT >= 31) {
      int[] places = {RoundedCorner.POSITION_TOP_LEFT, RoundedCorner.POSITION_TOP_RIGHT, RoundedCorner.POSITION_BOTTOM_RIGHT, RoundedCorner.POSITION_BOTTOM_LEFT};
      for (int each = 0; each < places.length; ++each) {
        RoundedCorner corner = insets.getRoundedCorner(places[each]);
        if (corner != null) corners[each] = corner.getRadius();
      }
    }
    int gestures = WindowInsets.Type.systemGestures() | WindowInsets.Type.mandatorySystemGestures();
    Display.Mode mode = display.getMode();
    float density = getResources().getDisplayMetrics().density;
    pad.setDensity(density);
    Game.setScreen(pad.getWidth(), pad.getHeight(), density, sides(insets.getInsetsIgnoringVisibility(WindowInsets.Type.displayCutout())),
      corners, sides(insets.getInsetsIgnoringVisibility(gestures)), display.getRotation(), display.getRefreshRate(), mode.getPhysicalWidth(), mode.getPhysicalHeight());
    if (begun) return;
    begun = true;
    Game.start();
    nextFrame();
  }

  private static int[] sides(Insets of) {
    return new int[] {of.left, of.top, of.right, of.bottom};
  }

  // A screen turned over, from one landscape to the other, changes nothing else that Android tells of.
  @Override public void onDisplayChanged(int which) {
    measure();
  }
  @Override public void onDisplayAdded(int which) {}
  @Override public void onDisplayRemoved(int which) {}

  private void nextFrame() {
    if (framed || !runs || !begun || !visible || !surfaceReady) return;
    framed = true;
    Choreographer.getInstance().postFrameCallback(this);
  }

  private void stopFrames() {
    framed = false;
    Choreographer.getInstance().removeFrameCallback(this);
  }

  @Override public void doFrame(long nanoseconds) {
    framed = false;
    if (runs) Game.frame(nanoseconds);
    nextFrame();
  }

  // The device's sensors, keyboards and controllers.

  private Sensor gravitySensor() {
    Sensor gravity = sensors.getDefaultSensor(Sensor.TYPE_GRAVITY);
    return gravity != null ? gravity : sensors.getDefaultSensor(Sensor.TYPE_ACCELEROMETER);
  }

  @Override public void onSensorChanged(SensorEvent event) {
    if (!runs) return;
    int sensor;
    switch (event.sensor.getType()) {
      case Sensor.TYPE_GRAVITY: sensor = Game.GRAVITY; break;
      case Sensor.TYPE_ACCELEROMETER: sensor = Game.ACCELERATION; break;
      case Sensor.TYPE_GYROSCOPE: sensor = Game.ROTATION; break;
      default: return;
    }
    // Sensors are timed by a clock that runs on while the device sleeps, and all else here by one that doesn't.
    long at = event.timestamp - (SystemClock.elapsedRealtimeNanos() - System.nanoTime());
    Game.sensed(sensor, event.values[0], event.values[1], event.values[2], at);
  }
  @Override public void onAccuracyChanged(Sensor sensor, int accuracy) {}

  /** A game controller, rather than a keyboard that has some of its buttons, as the emulator's has. */
  private static boolean isController(InputDevice device) {
    if (device == null || device.getKeyboardType() == InputDevice.KEYBOARD_TYPE_ALPHABETIC) return false;
    return device.supportsSource(InputDevice.SOURCE_GAMEPAD) || device.supportsSource(InputDevice.SOURCE_JOYSTICK);
  }

  /** A keyboard with letters, and not the one Android makes up for apps that type. */
  private static boolean isKeyboard(InputDevice device) {
    return device != null && !device.isVirtual() && device.isEnabled() && device.getKeyboardType() == InputDevice.KEYBOARD_TYPE_ALPHABETIC;
  }

  private void countDevices() {
    if (!runs) return;
    int controllers = 0;
    boolean keyboard = false;
    for (int each : InputDevice.getDeviceIds()) {
      InputDevice device = InputDevice.getDevice(each);
      if (isController(device)) ++controllers;
      keyboard |= isKeyboard(device);
    }
    Game.controllers(controllers);
    Game.keyboard(keyboard);
  }
  @Override public void onInputDeviceAdded(int which) {
    countDevices();
  }
  @Override public void onInputDeviceRemoved(int which) {
    countDevices();
  }
  @Override public void onInputDeviceChanged(int which) {
    countDevices();
  }

  @Override public boolean dispatchKeyEvent(KeyEvent event) {
    // Android's own Back comes by goBack, but a controller's B is a button: unanswered, it would be taken for Back.
    if (runs && event.getKeyCode() != KeyEvent.KEYCODE_BACK && event.getAction() != KeyEvent.ACTION_MULTIPLE) {
      boolean down = event.getAction() == KeyEvent.ACTION_DOWN;
      if (down) pad.endWord();
      if (isController(event.getDevice()) && Game.button(event.getKeyCode(), down)) return true;
      int typed = event.getUnicodeChar();
      if (typed < ' ' || typed > '~') typed = 0;
      int what = !down ? Game.KEY_UP : event.getRepeatCount() == 0 ? Game.KEY_DOWN : Game.KEY_REPEATED;
      if (Game.key(event.getKeyCode(), what, event.getMetaState(), typed)) return true;
    }
    return super.dispatchKeyEvent(event);
  }

  @Override public boolean dispatchGenericMotionEvent(MotionEvent event) {
    if (!runs || !event.isFromSource(InputDevice.SOURCE_JOYSTICK) || event.getActionMasked() != MotionEvent.ACTION_MOVE) return super.dispatchGenericMotionEvent(event);
    // A trigger is one of two axes, by its maker.
    Game.axes(event.getAxisValue(MotionEvent.AXIS_X), event.getAxisValue(MotionEvent.AXIS_Y), event.getAxisValue(MotionEvent.AXIS_Z),
      Math.max(event.getAxisValue(MotionEvent.AXIS_LTRIGGER), event.getAxisValue(MotionEvent.AXIS_BRAKE)),
      Math.max(event.getAxisValue(MotionEvent.AXIS_RTRIGGER), event.getAxisValue(MotionEvent.AXIS_GAS)), event.getAxisValue(MotionEvent.AXIS_HAT_X),
      event.getAxisValue(MotionEvent.AXIS_HAT_Y));
    return true;
  }

  private void noteKeyboard(boolean shown) {
    if (keyboardShown && !shown) {
      pad.finishWord();
      pad.setTakesText(false);
    }
    if (shown) keyboardAsked = Long.MIN_VALUE / 2;
    keyboardShown = shown;
  }

  // What the game asks for, from C++ and on its own thread, and so passed on to the main one where it is the views' or the activity's.

  void announce(String words, double seconds) {
    handler.post(() -> {
      GradientDrawable ground = new GradientDrawable();
      ground.setColor(AMBER);
      ground.setCornerRadius(pixels(12));
      notice.setBackground(ground);
      notice.setPadding(pixels(20), pixels(14), pixels(20), pixels(14));
      notice.setTextSize(TypedValue.COMPLEX_UNIT_DIP, 24);
      notice.setText(words);
      notice.setVisibility(View.VISIBLE);
      handler.removeCallbacks(hideNotice);
      handler.postDelayed(hideNotice, Math.round(seconds * 1000));
    });
  }

  private void hideNotice() {
    notice.setVisibility(View.GONE);
  }

  void showKeyboard(boolean shown) {
    keyboardAsked = shown ? SystemClock.uptimeMillis() : Long.MIN_VALUE / 2;
    handler.post(() -> {
      InputMethodManager keyboards = getSystemService(InputMethodManager.class);
      pad.setTakesText(shown);
      if (shown) {
        pad.requestFocus();
        keyboards.restartInput(pad);
        keyboards.showSoftInput(pad, 0);
      } else {
        keyboards.hideSoftInputFromWindow(pad.getWindowToken(), 0);
      }
    });
  }

  boolean isTyping() {
    return keyboardShown || SystemClock.uptimeMillis() - keyboardAsked < 1000;
  }

  /** A setting kept from run to run, or NaN. */
  double setting(String name) {
    return Double.longBitsToDouble(settings.getLong(name, Double.doubleToLongBits(Double.NaN)));
  }

  void keep(String name, double value) {
    settings.edit().putLong(name, Double.doubleToLongBits(value)).apply();
  }

  /** pad::feeling: a button's press, a slider's click, or that one may come soon. */
  void feel(int what) {
    if (what > 1) return;
    handler.post(() -> pad.performHapticFeedback(what == 0 ? HapticFeedbackConstants.VIRTUAL_KEY : HapticFeedbackConstants.CLOCK_TICK));
  }

  /** Draws the buttons anew, and tells the game when that drawing is on its way to the screen, by the number it gave, unless that is 0. */
  void redrawPad(int number) {
    handler.post(() -> {
      Runnable shown = () -> {
        if (runs) Game.padShown(number);
      };
      if (number != 0 && Build.VERSION.SDK_INT >= 33) SinceAndroid13.tellOnceTaken(pad, handler, shown);
      // Before Android 13 it only tells that the drawing was handed over, which the GPU may take its time over still; and perhaps on a thread of its own.
      else if (number != 0) pad.getViewTreeObserver().registerFrameCommitCallback(() -> handler.post(shown));
      pad.redraw();
    });
  }

  /** What names classes that Android has from 13 on, apart from the rest, so that an older one never looks for them. */
  @TargetApi(33)
  private static final class SinceAndroid13 {
    static void tellOfBack(GameActivity game) {
      game.getOnBackInvokedDispatcher().registerOnBackInvokedCallback(OnBackInvokedDispatcher.PRIORITY_DEFAULT, game::goBack);
    }

    /** Runs this once the screen has the window's next drawing: the GPU is done with it by then, and no picture given later comes before it. */
    static void tellOnceTaken(View drawn, Handler on, Runnable shown) {
      AttachedSurfaceControl window = drawn.getRootSurfaceControl();
      if (window == null) return;
      window.applyTransactionOnDraw(new SurfaceControl.Transaction().addTransactionCommittedListener(on::post, shown::run));
    }
  }

  boolean writeStill(ByteBuffer pixels, int width, int height, String file) {
    Bitmap still = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
    // Its colours as they are, whatever the picture's alpha.
    still.setHasAlpha(false);
    still.copyPixelsFromBuffer(pixels);
    try (FileOutputStream into = new FileOutputStream(file)) {
      return still.compress(Bitmap.CompressFormat.PNG, 100, into);
    } catch (IOException error) {
      Log.e(TAG, "A still can't be written", error);
      return false;
    } finally {
      still.recycle();
    }
  }

  /** The game can't start. */
  void failed(String reason) {
    handler.post(() -> {
      end();
      showProblem("Corncob Redux cannot start", reason);
    });
  }

  void stopped(String reason) {
    handler.post(() -> {
      end();
      showProblem("Corncob Redux has stopped", reason);
    });
  }

  void leave() {
    handler.post(() -> {
      end();
      finishAndRemoveTask();
    });
  }

  private void showProblem(String heading, String what) {
    TextView problem = new TextView(this);
    problem.setText(heading + ":\n" + what);
    problem.setTextColor(Color.WHITE);
    problem.setBackgroundColor(Color.BLACK);
    problem.setGravity(Gravity.CENTER);
    problem.setPadding(pixels(40), pixels(40), pixels(40), pixels(40));
    screen.addView(problem);
  }
}
