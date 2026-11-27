// Pegasus Frontend
// Copyright (C) 2026  Giorgio Longobardo
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.

#pragma once

#include <QObject>
#include <QPointer>
#include <QTimer>

class QQmlEngine;
class QQuickWindow;
class QQuickRenderControl;
class QOpenGLContext;
class QOffscreenSurface;
class QOpenGLFramebufferObject;
class QUrl;

class QQuickItem;

namespace model {

/// Exposes an optional secondary "presentation" display (eg. the lower
/// screen of dual-screen handhelds) to themes. The theme QML is rendered
/// offscreen and pushed as images to the Android side.
    class SecondaryScreen : public QObject {
        Q_OBJECT
        Q_PROPERTY(bool available READ available CONSTANT)
        Q_PROPERTY(bool active READ active NOTIFY activeChanged)
        Q_PROPERTY(int displayWidth READ displayWidth CONSTANT)
        Q_PROPERTY(int displayHeight READ displayHeight CONSTANT)

        Q_PROPERTY(QObject
        *
        game READ
        game WRITE
        setGame NOTIFY
        gameChanged)

        Q_PROPERTY(QString
        debugKeys READ
        debugKeys NOTIFY
        debugKeysChanged)   // TEMP

    public:
        explicit SecondaryScreen(QObject* parent = nullptr);
        ~SecondaryScreen() override;

        QString debugKeys() const { return m_debug_keys; }   // TEMP

        void setApi(QObject* api);

        bool available() const;
        bool active() const { return m_active; }
        int displayWidth() const { return m_display_width; }
        int displayHeight() const { return m_display_height; }

        Q_INVOKABLE void load(const QUrl& qml_file);
        Q_INVOKABLE void hide();

        QObject *game() const { return m_game.data(); }

        void setGame(QObject *game);

        static void postTouch(int action, float x, float y);

        signals:
                void activeChanged();

        void gameChanged();

        void debugKeysChanged();   // TEMP

    private slots:
                void pushFrame();

    private:
        QObject* m_api = nullptr;
        QQmlEngine* m_engine = nullptr;
        QQuickWindow* m_window = nullptr;
        QQuickRenderControl* m_rc = nullptr;
        QOpenGLContext* m_gl = nullptr;
        QOffscreenSurface* m_gl_surface = nullptr;
        QOpenGLFramebufferObject* m_fbo = nullptr;
        QTimer m_frame_timer;
        QPointer <QObject> m_game;

        void injectTouch(int action, float x, float y);   // Qt thread only
        bool m_dirty = true;
        int m_display_width = 0;
        int m_display_height = 0;
        bool m_active = false;

        bool eventFilter(QObject *watched, QEvent *event) override;

        QQuickItem *m_root_item = nullptr;
        QString m_debug_keys = QStringLiteral("no key events yet");   // TEMP
        int m_keys_seen = 0;   // TEMP
        int m_keys_win = 0;    // TEMP
        int m_keys_fwd = 0;    // TEMP
    };

} // namespace model