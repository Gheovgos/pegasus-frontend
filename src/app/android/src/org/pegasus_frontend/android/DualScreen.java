// Pegasus Frontend
// Copyright (C) 2026  Gheovgos
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.

package org.pegasus_frontend.android;

import android.app.Presentation;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Color;
import android.view.Display;
import android.widget.ImageView;

public class DualScreen extends Presentation {
    private final ImageView m_view;

    public DualScreen(Context outerContext, Display display) {
        super(outerContext, display);
        m_view = new ImageView(getContext());
        m_view.setBackgroundColor(Color.BLACK);
        m_view.setScaleType(ImageView.ScaleType.FIT_CENTER);
        setContentView(m_view);
    }

    public void showImage(byte[] png) {
        final Bitmap bmp = BitmapFactory.decodeByteArray(png, 0, png.length);
        if (bmp != null)
            m_view.setImageBitmap(bmp);
    }
}