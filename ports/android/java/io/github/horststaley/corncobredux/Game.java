package io.github.horststaley.corncobredux;

import android.view.Surface;

/**
 * The game itself, which is C++: ports/android/src/app.cpp. Called from the main thread alone; the game runs on a thread of its own, and is only told of what happens. No
 * call waits for it but those that say so, and they for two seconds at the most in all, from one frame to the next.
 */
final class Game {
  static {
    System.loadLibrary("corncob");
  }

  private Game() {}

  /** Makes the game ready to start, or has the activity told that it failed. */
  static native void create(GameActivity activity, String saves, String documents, String arguments, String version, String build, String model, String release,
    boolean emulator);
  /** Waits for its end. */
  static native void destroy();
  static native void start();

  /** The surface to draw on, or null as it goes, when this waits until it is drawn on no more. */
  static native void setSurface(Surface surface);
  /**
   * The window, in pixels: what the camera's hole and the system's gestures take of it, each at the left, top, right and bottom; its corners' radii, from the top left
   * clockwise; the display's Surface.ROTATION_ number and refresh rate; and the display's own size, as it is mounted.
   */
  static native void setScreen(int width, int height, float density, int[] cutout, int[] corners, int[] gestures, int rotation, float refresh, int mountedWidth,
    int mountedHeight);
  /** Where the back gesture is kept off, in pixels: a left, top, right and bottom for each place. As of the last redrawPad, like the buttons. */
  static native int[] exclusions();

  /** A refresh of the display, at System.nanoTime's time, for which the game draws a frame if it can: whether it runs on. */
  static native boolean frame(long nanoseconds);
  /** Draws the buttons, by the view's own methods. */
  static native void draw(PadView view);
  /** The drawing of the buttons that was asked for by this number is on its way to the screen. */
  static native void padShown(int number);

  static final int FINGER_DOWN = 0;
  static final int FINGER_UP = 1;
  static final int FINGER_MOVED = 2;
  static final int FINGER_TAKEN = 3;
  static final int FINGERS_TAKEN = 4;
  /** A finger, in points, at a time in seconds of System.nanoTime's clock. */
  static native void touch(int what, int finger, float x, float y, double at);

  static final int KEY_UP = 0;
  static final int KEY_DOWN = 1;
  static final int KEY_REPEATED = 2;
  /** A keyboard's key, with the printable ASCII character it types, or 0: whether it is the game's. */
  static native boolean key(int code, int what, int meta, int typed);
  /** A character from the on-screen keyboard, which the game makes a capital where it wants one. */
  static native void type(int character);
  /** Android's back gesture or button. */
  static native void back();

  /** A game controller's button: whether it is one. */
  static native boolean button(int code, boolean down);
  static native void axes(float x, float y, float z, float leftTrigger, float rightTrigger, float hatX, float hatY);
  static native void controllers(int count);
  /** Whether a keyboard with letters is connected, or built in. */
  static native void keyboard(boolean any);

  static final int GRAVITY = 0;
  static final int ACCELERATION = 1;
  static final int ROTATION = 2;
  /** A sensor's measure, at a time of System.nanoTime's clock. */
  static native void sensed(int sensor, float x, float y, float z, long nanoseconds);
  static native void sensors(boolean any);

  /** The player is leaving the game, for another app, a call or the system's own panels: flight pauses, and nothing stays held. */
  static native void leave();
  static native void holdSound(boolean held);
  /** The app's state, for the session's record. In the "background" this waits until all is written. */
  static native void state(String name);
}
