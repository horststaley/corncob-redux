package io.github.horststaley.corncobredux;

import android.annotation.SuppressLint;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Rect;
import android.graphics.Typeface;
import android.os.Build;
import android.text.InputType;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;
import java.util.ArrayList;
import java.util.List;

/** The buttons over the game's picture, every finger on the screen, and what the on-screen keyboard types. The game says what to draw, and what a finger does. */
final class PadView extends View {
  private static final Typeface LETTERS = Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD);
  private static final Typeface EVEN_LETTERS = Typeface.create(Typeface.MONOSPACE, Typeface.BOLD);

  private float density;  // Pixels a point, as the game was last told.
  private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
  private final Path path = new Path();
  private Canvas canvas;  // While the game draws on it.
  private boolean takesText;
  private String held = "";  // A word that the on-screen keyboard is still composing.

  PadView(Context context) {
    super(context);
    density = context.getResources().getDisplayMetrics().density;
    setFocusable(true);
    setFocusableInTouchMode(true);
    setDefaultFocusHighlightEnabled(false);
  }

  void setDensity(float now) {
    if (now == density) return;
    density = now;
    invalidate();
  }

  @Override protected void onDraw(Canvas onto) {
    canvas = onto;
    onto.save();
    onto.scale(density, density);
    Game.draw(this);
    onto.restore();
    canvas = null;
  }

  /** The buttons have changed, or moved. */
  void redraw() {
    invalidate();
    int[] edges = Game.exclusions();
    List<Rect> places = new ArrayList<>();
    for (int at = 0; at + 3 < edges.length; at += 4) places.add(new Rect(edges[at], edges[at + 1], edges[at + 2], edges[at + 3]));
    if (!places.equals(getSystemGestureExclusionRects())) setSystemGestureExclusionRects(places);
  }

  // What the game draws with, in points; colours are Android's.

  /** A box with round corners, filled, and with an edge within it if that has a width. */
  void box(float left, float top, float width, float height, float corner, int fill, int edge, float edgeWidth) {
    paint.setStyle(Paint.Style.FILL);
    paint.setColor(fill);
    canvas.drawRoundRect(left, top, left + width, top + height, corner, corner, paint);
    if (!(edgeWidth > 0)) return;
    float in = edgeWidth / 2;
    paint.setStyle(Paint.Style.STROKE);
    paint.setStrokeWidth(edgeWidth);
    paint.setColor(edge);
    canvas.drawRoundRect(left + in, top + in, left + width - in, top + height - in, Math.max(corner - in, 0), Math.max(corner - in, 0), paint);
  }

  /** Words in the middle of a box, made smaller where they are too wide for it, though no smaller than the least size. */
  void words(String text, float left, float top, float width, float height, float size, float least, int colour, boolean even) {
    paint.setStyle(Paint.Style.FILL);
    paint.setColor(colour);
    paint.setTypeface(even ? EVEN_LETTERS : LETTERS);
    paint.setTextAlign(Paint.Align.CENTER);
    paint.setTextSize(size);
    float wide = paint.measureText(text);
    if (wide > width) paint.setTextSize(Math.max(least, size * width / wide));
    Paint.FontMetrics letters = paint.getFontMetrics();
    canvas.drawText(text, left + width / 2, top + height / 2 - (letters.ascent + letters.descent) / 2, paint);
  }

  void beginShape() {
    path.rewind();
  }

  /** A step of a shape, by outline_step's kinds. */
  void addStep(int kind, float x1, float y1, float x2, float y2, float x3, float y3) {
    switch (kind) {
      case 0: path.moveTo(x1, y1); break;
      case 1: path.lineTo(x1, y1); break;
      case 2: path.quadTo(x1, y1, x2, y2); break;
      case 3: path.cubicTo(x1, y1, x2, y2, x3, y3); break;
      default: path.addCircle(x1, y1, x2, Path.Direction.CW); break;
    }
  }

  /** Fills the shape, or draws it as lines if they have a width. */
  void endShape(int colour, float lineWidth) {
    paint.setColor(colour);
    paint.setStyle(lineWidth > 0 ? Paint.Style.STROKE : Paint.Style.FILL);
    paint.setStrokeWidth(lineWidth);
    paint.setStrokeCap(Paint.Cap.ROUND);
    paint.setStrokeJoin(Paint.Join.ROUND);
    canvas.drawPath(path, paint);
  }

  // A finger does what the game says where it is, and there is nothing here for a click to do.
  @SuppressLint("ClickableViewAccessibility")
  @Override public boolean onTouchEvent(MotionEvent event) {
    double at = event.getEventTime() / 1000.0;
    int index = event.getActionIndex();
    switch (event.getActionMasked()) {
      case MotionEvent.ACTION_DOWN:
      case MotionEvent.ACTION_POINTER_DOWN:
        endWord();  // It may be OK that is touched.
        pass(Game.FINGER_DOWN, event, index, at);
        break;
      case MotionEvent.ACTION_MOVE:
        for (int each = 0; each < event.getPointerCount(); ++each) pass(Game.FINGER_MOVED, event, each, at);
        break;
      case MotionEvent.ACTION_UP:
      case MotionEvent.ACTION_POINTER_UP:
        // From Android 13 on, one of several fingers may be taken back, as a palm's.
        boolean taken = Build.VERSION.SDK_INT >= 33 && (event.getFlags() & MotionEvent.FLAG_CANCELED) != 0;
        pass(taken ? Game.FINGER_TAKEN : Game.FINGER_UP, event, index, at);
        break;
      case MotionEvent.ACTION_CANCEL:
        Game.touch(Game.FINGERS_TAKEN, 0, 0, 0, at);
        break;
      default:
        break;
    }
    return true;
  }

  private void pass(int what, MotionEvent event, int index, double at) {
    Game.touch(what, event.getPointerId(index), event.getX(index) / density, event.getY(index) / density, at);
  }

  /** Whether the on-screen keyboard is to type here. A word not finished by then is dropped, as it would go to another page. */
  void setTakesText(boolean takes) {
    takesText = takes;
    held = "";
  }

  /** Gives the game the word that the on-screen keyboard is still composing, as it is. */
  void finishWord() {
    String word = held;
    held = "";
    word.codePoints().forEach(Game::type);
  }

  /** The same before something else the player does, which the keyboard must be told: it would go on with the word. */
  void endWord() {
    if (held.isEmpty()) return;
    finishWord();
    getContext().getSystemService(InputMethodManager.class).restartInput(this);
  }

  @Override public boolean onCheckIsTextEditor() {
    return takesText;
  }

  @Override public InputConnection onCreateInputConnection(EditorInfo about) {
    if (!takesText) return null;
    // Letters as they are typed: no suggestions, corrections or drawn-out words, and the game stays in view.
    about.inputType = InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS;
    about.imeOptions = EditorInfo.IME_ACTION_DONE | EditorInfo.IME_FLAG_NO_EXTRACT_UI | EditorInfo.IME_FLAG_NO_FULLSCREEN;
    return new Typing();
  }

  /**
   * What the on-screen keyboard types goes to the game, and nothing is kept here for it to change. Most keyboards type letter by letter, as they are asked to.
   * One that composes words, as for Chinese, has the game given each once it is finished: the game can't say which characters it left out, so none could be taken back.
   */
  private final class Typing extends BaseInputConnection {
    Typing() {
      super(PadView.this, false);
    }

    private boolean backspace(int times) {
      for (int each = 0; each < times; ++each) {
        Game.key(KeyEvent.KEYCODE_DEL, Game.KEY_DOWN, 0, 0);
        Game.key(KeyEvent.KEYCODE_DEL, Game.KEY_UP, 0, 0);
      }
      return true;
    }

    @Override public boolean setComposingText(CharSequence text, int cursor) {
      held = text.toString();
      return true;
    }

    @Override public boolean commitText(CharSequence text, int cursor) {
      held = text.toString();
      return finishComposingText();
    }

    @Override public boolean finishComposingText() {
      finishWord();
      return true;
    }

    // The word being composed isn't counted in these.
    @Override public boolean deleteSurroundingText(int before, int after) {
      return backspace(before);
    }

    @Override public boolean deleteSurroundingTextInCodePoints(int before, int after) {
      return backspace(before);
    }

    @Override public boolean performEditorAction(int action) {
      endWord();
      Game.type('\n');
      return true;
    }
  }
}
