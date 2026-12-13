// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

import android.content.Context;
import android.graphics.*;
import android.location.GnssStatus;
import android.view.View;

/** Zenith in the centre. Status directions are a separate stream from GNSS timing. */
final class SkyPlot extends View {
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
    private GnssStatus sky;
    private boolean running;
    SkyPlot(Context context) {
        super(context);
        p.setStrokeCap(Paint.Cap.ROUND);
        p.setTextAlign(Paint.Align.CENTER);
    }
    void show(GnssStatus next, boolean active) {
        if (next == sky && active == running) return;
        sky = next;
        running = active;
        invalidate();
    }
    private void pen(int color, float width) {
        p.setStyle(width == 0 ? Paint.Style.FILL : Paint.Style.STROKE);
        p.setStrokeWidth(width);
        p.setColor(color);
    }
    @Override protected void onDraw(Canvas canvas) {
        float scale = Math.min(getWidth(), getHeight()) / 246f;
        canvas.translate(getWidth() / 2f, getHeight() / 2f);
        canvas.scale(scale, scale);
        pen(0xff102630, 0);
        canvas.drawCircle(0, 0, 100, p);
        pen(0xff284651, 1);
        for (int i = 1; i <= 3; ++i) canvas.drawCircle(0, 0, i * 100f / 3, p);
        for (int i = 0; i < 60; ++i) {
            pen(i % 5 == 0 ? 0xff64818b : 0xff314c56, i % 5 == 0 ? 1.6f : 1);
            canvas.drawLine(0, -100, 0, i % 5 == 0 ? -94 : -97, p);
            if (i % 15 == 0) {
                pen(0xff294953, 1);
                canvas.drawLine(0, -88, 0, -7, p);
            }
            canvas.rotate(6);
        }
        pen(0xffa3bbc3, 0);
        p.setTextSize(12);
        canvas.drawText("W", -114, 4, p);
        canvas.drawText("E", 114, 4, p);
        canvas.drawText("S", 0, 118, p);
        p.setColor(MainActivity.MINT);
        canvas.drawText("N", 0, -108, p);
        if (!running) {
            pen(0xff102630, 0);
            canvas.drawCircle(0, 0, 54, p);
            pen(MainActivity.MINT, 4);
            canvas.drawArc(-36,-36,36,36,225,90,false,p);
            canvas.drawArc(-24,-24,24,24,225,90,false,p);
            canvas.drawLine(-6, 6, -23, 41, p);
            canvas.drawLine(6, 6, 23, 41, p);
            canvas.drawLine(-12, 12, 12, 12, p);
            canvas.drawLine(-18, 22, 18, 22, p);
            canvas.drawLine(-24, 34, 24, 34, p);
            pen(0xffffd18a, 0);
            canvas.drawCircle(0, -3, 5, p);
            setContentDescription("Rail Sidecar");
            return;
        }
        int used = 0, seen = sky == null ? 0 : sky.getSatelliteCount();
        for (int i = 0; i < seen; ++i) {
            double a = Math.toRadians(sky.getAzimuthDegrees(i));
            float r = 100 * (1 - sky.getElevationDegrees(i) / 90);
            if (!(r >= 0 && r <= 100) || !Double.isFinite(a)) continue;
            float x = r * (float)Math.sin(a), y = -r * (float)Math.cos(a);
            float size = Math.min(7, 3 + sky.getCn0DbHz(i) / 12);
            boolean fix = sky.usedInFix(i);
            if (fix) used++;
            pen(0xff102630, 0);
            canvas.drawCircle(x,y,size + 1,p);
            pen(fix ? MainActivity.MINT : 0xffb7cbd0, fix ? 0 : 1.5f);
            canvas.drawCircle(x,y,size,p);
        }
        setContentDescription(seen + " satellite signals, " + used + " used for a fix");
    }
}
