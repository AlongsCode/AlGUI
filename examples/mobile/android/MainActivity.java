package org.alongscode.algui.demo;

import android.app.Activity;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.os.Build;
import android.os.Bundle;
import android.os.Looper;
import android.os.MessageQueue;
import android.os.ParcelFileDescriptor;
import android.text.Editable;
import android.text.InputType;
import android.text.Selection;
import android.text.SpannableStringBuilder;
import android.util.Log;
import android.util.TypedValue;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.Window;
import android.view.WindowInsetsController;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.FrameLayout;
import java.io.IOException;
import static java.nio.charset.StandardCharsets.UTF_8;

public final class MainActivity extends Activity {
    static { System.loadLibrary("algui_demo"); }

    private static native long create(int width, int height, float density);
    private static native boolean resize(long handle, int width, int height, float density);
    private static native void pointer(long handle, int tool, int action, int id, float x,
                                       float y, float pressure, int buttons, long time);
    private static native void cancel(long handle);
    private static native boolean back(long handle);
    private static native byte[] editor(long handle, int[] fields);
    private static native boolean edit(long handle, int focus, int sequence, int op,
            int start, int end, int anchor, int caret, byte[] text);
    private static native int step(long handle, Bitmap[] tiles, int edge);
    private static native int wakeFd(long handle);
    private static native void destroy(long handle);
    private SceneView scene;

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        // Native libraries need an application-private temporary directory.
        try {
            android.system.Os.setenv("TMPDIR", getCacheDir().getAbsolutePath(), true);
        } catch (android.system.ErrnoException error) {
            Log.w("AlGUI", "Could not set TMPDIR", error);
        }
        FrameLayout content = new FrameLayout(this);
        content.setFitsSystemWindows(true);
        scene = new SceneView();
        content.addView(scene);
        setContentView(content);
        applySystemBarAppearance(content);
        content.post(() -> applySystemBarAppearance(content));
    }

    @SuppressWarnings("deprecation")
    private void applySystemBarAppearance(View root) {
        TypedValue tv = new TypedValue();
        boolean light = !getTheme().resolveAttribute(android.R.attr.isLightTheme, tv, true)
                || tv.data != 0;
        Window window = getWindow();
        if (window == null) return;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            WindowInsetsController ctrl = window.getInsetsController();
            if (ctrl != null) {
                int mask = WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS
                        | WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS;
                ctrl.setSystemBarsAppearance(light ? mask : 0, mask);
            }
        } else {
            int flags = root.getSystemUiVisibility();
            int lightFlags = View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR
                    | View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR;
            root.setSystemUiVisibility(light ? (flags | lightFlags) : (flags & ~lightFlags));
        }
    }

    @Override public void onBackPressed() {
        if (scene == null || !back(scene.handle)) super.onBackPressed();
    }

    private final class SceneView extends View {
        private long handle;
        private static final int TILE = 96;
        private Bitmap[] tiles;
        private float density;
        private final Runnable redraw = this::invalidate;
        private final MessageQueue queue = Looper.myQueue();
        private ParcelFileDescriptor wakeFile;
        private int source = -1;
        private final MessageQueue.OnFileDescriptorEventListener ready = (fd, events) -> {
            invalidate();
            // The next scene_step drains the pipe. Disarm until then to avoid a busy loop.
            return 0;
        };

        SceneView() {
            super(MainActivity.this);
            setFocusableInTouchMode(true);
        }


        private static final int MULTILINE = 1, PASSWORD = 2, DIGITS = 4;
        private static final int COMPOSE = 0, REPLACE = 1, SELECT = 2, KEY = 3;
        private final InputMethodManager ime = getSystemService(InputMethodManager.class);
        private final int[] fields = new int[6];
        private int focus, flags, sequence;
        private Editable buffer;
        private Connection connection;
        private final Runnable showKeyboard = () -> {
            if (focus != 0 && hasWindowFocus()) ime.showSoftInput(this, 0);
        };

        private int utf16(byte[] bytes, int offset) {
            return new String(bytes, 0, Math.min(bytes.length, Math.max(0, offset)), UTF_8).length();
        }

        private int utf8(CharSequence text, int index) {
            return text.subSequence(0, Math.max(0, Math.min(text.length(), index)))
                    .toString().getBytes(UTF_8).length;
        }

        private void syncEditor() {
            byte[] bytes = editor(handle, fields);
            if (bytes == null) return;
            boolean changed = focus != fields[0];
            if (changed) {
                removeCallbacks(showKeyboard);
                focus = fields[0];
                flags = fields[1];
                sequence = 0;
                connection = null;
                buffer = null;
                if (focus == 0) {
                    ime.hideSoftInputFromWindow(getWindowToken(), 0);
                    ime.restartInput(this);
                    return;
                }
            }
            if (focus == 0) return;
            // Older frames must not roll back a batch of keystrokes still in the engine queue.
            if (changed || (fields[4] == sequence && !composing())) {
                String text = new String(bytes, UTF_8);
                if (changed) buffer = new SpannableStringBuilder(text);
                else if (!text.contentEquals(buffer)) buffer.replace(0, buffer.length(), text);
                Selection.setSelection(buffer, utf16(bytes, fields[2]), utf16(bytes, fields[3]));
                if (changed) {
                    requestFocus();
                    ime.restartInput(this);
                } else if (connection != null) connection.notifySelection();
            }
            if (changed || fields[5] != 0) {
                removeCallbacks(showKeyboard);
                post(showKeyboard);
            }
        }

        private boolean composing() {
            return buffer != null && BaseInputConnection.getComposingSpanStart(buffer) >= 0;
        }

        @Override public boolean onCheckIsTextEditor() { return focus != 0; }

        @Override public BaseInputConnection onCreateInputConnection(EditorInfo info) {
            if (focus == 0 || handle == 0) return null;
            boolean multiline = (flags & MULTILINE) != 0;
            boolean password = (flags & PASSWORD) != 0;
            if ((flags & DIGITS) != 0) {
                info.inputType = InputType.TYPE_CLASS_NUMBER |
                        (password ? InputType.TYPE_NUMBER_VARIATION_PASSWORD : 0);
            } else {
                info.inputType = InputType.TYPE_CLASS_TEXT |
                        (multiline ? InputType.TYPE_TEXT_FLAG_MULTI_LINE : 0) |
                        (password ? InputType.TYPE_TEXT_VARIATION_PASSWORD |
                                InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS : 0);
            }
            info.imeOptions = EditorInfo.IME_FLAG_NO_EXTRACT_UI | EditorInfo.IME_FLAG_NO_FULLSCREEN |
                    (password ? EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING : 0) |
                    (multiline ? EditorInfo.IME_ACTION_NONE : EditorInfo.IME_ACTION_DONE);
            info.initialSelStart = Selection.getSelectionStart(buffer);
            info.initialSelEnd = Selection.getSelectionEnd(buffer);
            // A keyboard switch can request several connections to the same served editor.
            if (connection == null) connection = new Connection();
            return connection;
        }

        @Override public boolean onKeyDown(int code, KeyEvent event) {
            if (connection != null && connection.key(event)) return true;
            return super.onKeyDown(code, event);
        }

        // Android reads surrounding text synchronously. Keep its Editable on the Looper
        // and send only edit operations to AlGUI, so filters, undo and change events work.
        private final class Connection extends BaseInputConnection {
            private final Editable local = buffer;
            private int batch;
            private int regionStart = -1, regionEnd = -1;
            private boolean previewed;

            Connection() { super(SceneView.this, true); }
            @Override public Editable getEditable() { return local; }
            private boolean active() { return connection == this && focus != 0 && handle != 0; }
            private int anchor() { return Selection.getSelectionStart(local); }
            private int caret() { return Selection.getSelectionEnd(local); }

            private void notifySelection() {
                if (active() && batch == 0)
                    ime.updateSelection(SceneView.this, anchor(), caret(),
                            getComposingSpanStart(local), getComposingSpanEnd(local));
            }

            @Override public boolean beginBatchEdit() { ++batch; return true; }
            @Override public boolean endBatchEdit() {
                if (batch > 0 && --batch == 0) notifySelection();
                return batch > 0;
            }

            private boolean send(int op, int start, int end, int a, int c, CharSequence text) {
                if (!active()) return false;
                if (!edit(handle, focus, sequence + 1, op, start, end, a, c,
                        text == null ? null : text.toString().getBytes(UTF_8))) return false;
                ++sequence;
                notifySelection();
                invalidate();
                return true;
            }

            private boolean preview() {
                int start = getComposingSpanStart(local), end = getComposingSpanEnd(local);
                CharSequence preedit = start < 0 || end <= start ? "" : local.subSequence(start, end);
                previewed = preedit.length() != 0;
                return send(COMPOSE, -1, -1, -1, utf8(preedit, caret() - start), preedit);
            }

            @Override public boolean setComposingText(CharSequence text, int position) {
                return active() && super.setComposingText(text, position) && preview();
            }

            @Override public boolean setComposingRegion(int start, int end) {
                if (!active()) return false;
                if (composing() && !finishComposingText()) return false;
                if (!super.setComposingRegion(start, end)) return false;
                regionStart = utf8(local, Math.min(start, end));
                regionEnd = utf8(local, Math.max(start, end));
                return true;
            }

            private boolean replace(CharSequence text, int position) {
                int start = regionStart, end = regionEnd;
                previewed = false;
                regionStart = regionEnd = -1;
                // The usual position (1) follows the actual insertion, including native filters.
                int to = position == 1 ? -1 : utf8(local, caret());
                if ((flags & PASSWORD) != 0) local.clear();
                return send(REPLACE, start, end, to, to, text);
            }

            @Override public boolean commitText(CharSequence text, int position) {
                if (!active()) return false;
                if (text.length() == 0 && !composing() && anchor() != caret()) {
                    regionStart = utf8(local, Math.min(anchor(), caret()));
                    regionEnd = utf8(local, Math.max(anchor(), caret()));
                }
                return super.commitText(text, position) && replace(text, position);
            }

            @Override public boolean finishComposingText() {
                if (!active()) return false;
                int start = getComposingSpanStart(local), end = getComposingSpanEnd(local);
                String text = !previewed || start < 0 ? null : local.subSequence(start, end).toString();
                if (!super.finishComposingText()) return false;
                if (text != null) return replace(text, 1);
                regionStart = regionEnd = -1;
                return true;
            }

            @Override public boolean setSelection(int start, int end) {
                if (!active() || !super.setSelection(start, end)) return false;
                if (composing()) return !previewed || preview();
                return send(SELECT, -1, -1, utf8(local, anchor()), utf8(local, caret()), null);
            }

            private boolean delete(int before, int after, boolean points) {
                if (!active() || before < 0 || after < 0) return false;
                if (composing() && !finishComposingText()) return false;
                String old = local.toString();
                int lo = Math.min(anchor(), caret()), hi = Math.max(anchor(), caret());
                boolean ok = points ? super.deleteSurroundingTextInCodePoints(before, after)
                                    : super.deleteSurroundingText(before, after);
                if (!ok) return false;
                if (lo == hi && before + after == 1)
                    return send(KEY, before == 1 ? KeyEvent.KEYCODE_DEL : KeyEvent.KEYCODE_FORWARD_DEL,
                            0, -1, -1, null);
                if (local.length() == old.length()) return true;
                int start = Math.min(anchor(), caret());
                int end = start + old.length() - local.length() + hi - lo;
                return send(REPLACE, utf8(old, start), utf8(old, end),
                        utf8(local, anchor()), utf8(local, caret()), old.substring(lo, hi));
            }

            @Override public boolean deleteSurroundingText(int before, int after) {
                return delete(before, after, false);
            }
            @Override public boolean deleteSurroundingTextInCodePoints(int before, int after) {
                return delete(before, after, true);
            }

            @Override public boolean performEditorAction(int action) {
                if (!active() || !finishComposingText()) return false;
                if ((flags & MULTILINE) != 0) return commitText("\n", 1);
                ime.hideSoftInputFromWindow(getWindowToken(), 0);
                return send(KEY, KeyEvent.KEYCODE_ENTER, 0, -1, -1, null);
            }

            @Override public boolean sendKeyEvent(KeyEvent event) {
                if (!active()) return false;
                if (event.getAction() == KeyEvent.ACTION_DOWN && key(event)) return true;
                return super.sendKeyEvent(event);
            }

            private boolean key(KeyEvent event) {
                if (!active()) return false;
                int code = event.getKeyCode();
                switch (code) {
                    case KeyEvent.KEYCODE_ENTER: return performEditorAction(EditorInfo.IME_ACTION_DONE);
                    case KeyEvent.KEYCODE_DPAD_LEFT: case KeyEvent.KEYCODE_DPAD_RIGHT:
                    case KeyEvent.KEYCODE_DPAD_UP: case KeyEvent.KEYCODE_DPAD_DOWN:
                    case KeyEvent.KEYCODE_DEL: case KeyEvent.KEYCODE_FORWARD_DEL:
                    case KeyEvent.KEYCODE_MOVE_HOME: case KeyEvent.KEYCODE_MOVE_END:
                        break;
                    default:
                        int c = event.getUnicodeChar();
                        return c >= 32 && Character.isValidCodePoint(c) &&
                                commitText(new String(Character.toChars(c)), 1);
                }
                return finishComposingText() && send(KEY, code, event.isShiftPressed() ? 1 : 0, -1, -1, null);
            }
        }

        private void watch(int fd) {
            if (source != fd) {
                ParcelFileDescriptor old = wakeFile;
                wakeFile = null;
                source = -1;
                try {
                    if (old != null) {
                        queue.removeOnFileDescriptorEventListener(old.getFileDescriptor());
                        old.close();
                    }
                    // fromFd duplicates the descriptor. The engine owns the original.
                    wakeFile = fd >= 0 ? ParcelFileDescriptor.fromFd(fd) : null;
                    source = fd;
                } catch (IOException e) {
                    Log.e("AlGUI", "Cannot update wake descriptor", e);
                    if (fd >= 0) finish();
                    return;
                }
            }
            if (wakeFile != null)
                queue.addOnFileDescriptorEventListener(wakeFile.getFileDescriptor(),
                        MessageQueue.OnFileDescriptorEventListener.EVENT_INPUT, ready);
        }

        private void prepare(int width, int height) {
            if (width <= 0 || height <= 0 || isFinishing()) return;
            density = getResources().getDisplayMetrics().density;
            if (handle == 0) {
                handle = create(width, height, density);
                if (handle == 0) {
                    Log.e("AlGUI", "Scene creation failed");
                    finish();
                    return;
                }
            } else {
                cancel(handle);
                if (!resize(handle, width, height, density)) {
                    Log.e("AlGUI", "Scene resize failed");
                    finish();
                    return;
                }
            }
            // Android uploads each changed bitmap in full. Keep independent
            // animations from forcing the labels and background through HWUI.
            int columns = (width + TILE - 1) / TILE;
            int rows = (height + TILE - 1) / TILE;
            tiles = new Bitmap[columns * rows];
            int i = 0;
            for (int y = 0; y < height; y += TILE) {
                for (int x = 0; x < width; x += TILE) {
                    Bitmap tile = Bitmap.createBitmap(Math.min(TILE, width - x),
                            Math.min(TILE, height - y), Bitmap.Config.ARGB_8888);
                    tile.setDensity(Bitmap.DENSITY_NONE);
                    tiles[i++] = tile;
                }
            }
            invalidate();
        }

        @Override protected void onSizeChanged(int w, int h, int oldW, int oldH) {
            prepare(w, h);
        }

        @Override protected void onDraw(Canvas canvas) {
            if (handle == 0 || isFinishing()) return;
            removeCallbacks(redraw);
            int waitMs = step(handle, tiles, TILE);
            if (waitMs < -1) {
                Log.i("AlGUI", "Scene stopped");
                finish();
                return;
            }
            int i = 0;
            for (int y = 0; y < getHeight(); y += TILE)
                for (int x = 0; x < getWidth(); x += TILE)
                    canvas.drawBitmap(tiles[i++], x, y, null);
            if (isShown() && hasWindowFocus()) {
                syncEditor();
                watch(wakeFd(handle));
                // Short animation deadlines are checked again by the engine at vsync.
                if (waitMs >= 0 && waitMs <= 8) postOnAnimation(redraw);
                else if (waitMs > 8) postOnAnimationDelayed(redraw, waitMs);
            }
        }

        @Override public void onWindowFocusChanged(boolean focused) {
            super.onWindowFocusChanged(focused);
            if (focused) {
                invalidate();
            } else {
                removeCallbacks(redraw);
                watch(-1);
                if (handle != 0) cancel(handle);
            }
        }

        @Override protected void onAttachedToWindow() {
            super.onAttachedToWindow();
            if (handle == 0) prepare(getWidth(), getHeight());
        }

        @Override protected void onDetachedFromWindow() {
            connection = null;
            focus = 0;
            removeCallbacks(showKeyboard);
            removeCallbacks(redraw);
            watch(-1);
            if (handle != 0) destroy(handle);
            handle = 0;
            tiles = null;
            super.onDetachedFromWindow();
        }

        private void sample(MotionEvent e, int i) {
            pointer(handle, e.getToolType(i), e.getActionMasked(), e.getPointerId(i),
                    e.getX(i) / density, e.getY(i) / density, e.getPressure(i),
                    e.getButtonState(), e.getEventTime());
        }

        @Override public boolean onTouchEvent(MotionEvent e) {
            if (handle == 0) return false;
            if (e.getActionMasked() == MotionEvent.ACTION_DOWN && connection != null)
                connection.finishComposingText();
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                case MotionEvent.ACTION_POINTER_DOWN:
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_POINTER_UP:
                    sample(e, e.getActionIndex());
                    break;
                case MotionEvent.ACTION_MOVE:
                    for (int i = 0; i < e.getPointerCount(); ++i) sample(e, i);
                    break;
                case MotionEvent.ACTION_CANCEL:
                    cancel(handle);
                    break;
                default:
                    return false;
            }
            invalidate();
            return true;
        }
    }
}
