package org.pegasus_frontend.android;

import android.app.Presentation;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Color;
import android.view.Display;
import android.view.MotionEvent;
import android.view.View;
import android.widget.ImageView;

public class DualScreen extends Presentation {
    private static final int TOUCH_DOWN = 0;
    private static final int TOUCH_MOVE = 1;
    private static final int TOUCH_UP = 2;

    private final ImageView m_view;
    private int m_bmp_w = 0;
    private int m_bmp_h = 0;
    private boolean m_tracking = false;

    private static native void nativeTouch(int action, float x, float y);

    public DualScreen(Context outerContext, Display display) {
        super(outerContext, display);
        m_view = new ImageView(getContext());
        m_view.setBackgroundColor(Color.BLACK);
        m_view.setScaleType(ImageView.ScaleType.FIT_CENTER);
        m_view.setOnTouchListener((v, ev) -> handleTouch(v, ev));
        setContentView(m_view);
    }

    public void showImage(byte[] png) {
        final Bitmap bmp = BitmapFactory.decodeByteArray(png, 0, png.length);
        if (bmp == null)
            return;
        m_bmp_w = bmp.getWidth();
        m_bmp_h = bmp.getHeight();
        m_view.setImageBitmap(bmp);
    }

    // View coordinates -> frame (image) coordinates, accounting for FIT_CENTER letterboxing
    private boolean handleTouch(View v, MotionEvent ev) {
        if (m_bmp_w <= 0 || m_bmp_h <= 0)
            return false;

        final float vw = v.getWidth();
        final float vh = v.getHeight();
        final float scale = Math.min(vw / m_bmp_w, vh / m_bmp_h);
        final float ox = (vw - m_bmp_w * scale) / 2f;
        final float oy = (vh - m_bmp_h * scale) / 2f;
        final float x = (ev.getX() - ox) / scale;
        final float y = (ev.getY() - oy) / scale;

        switch (ev.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                m_tracking = x >= 0 && y >= 0 && x < m_bmp_w && y < m_bmp_h;
                if (m_tracking)
                    sendTouch(TOUCH_DOWN, x, y);
                return true;
            case MotionEvent.ACTION_MOVE:
                if (m_tracking)
                    sendTouch(TOUCH_MOVE, x, y);
                return true;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_CANCEL:
                if (m_tracking) {
                    sendTouch(TOUCH_UP, x, y);
                    m_tracking = false;
                }
                return true;
            default:
                return true;  // ignore extra pointers for now
        }
    }

    private void sendTouch(int action, float x, float y) {
        try {
            nativeTouch(action, x, y);
        } catch (UnsatisfiedLinkError e) {
            android.util.Log.w("Pegasus/dualscreen", "nativeTouch not linked: " + e);
        }
    }
}